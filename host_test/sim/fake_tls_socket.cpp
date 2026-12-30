#include "sim/fake_tls_socket.h"

#include <cstring>

namespace sim {

// Through delayMs() and not advance(): a connect and a receive are waits, and a clock another
// clock is tied to (host_test/shim/support/FakePlatform.h, task p4-03: the agent library's
// platform clock moves with the link's) sees a wait and not a jump.
bool FakeTlsSocket::spend(std::uint32_t cost, std::uint64_t deadline) {
  const std::uint64_t now = clock_.nowMs();
  if (now >= deadline) return false;
  if (now + cost > deadline) {
    clock_.delayMs(static_cast<std::uint32_t>(deadline - now));
    return false;
  }
  if (cost != 0) clock_.delayMs(cost);
  return true;
}

// -- the socket layer (task p8-03) -------------------------------------------------------------
// The fake's half of core/net/socket_rotation.h: a connection is on an id, a close is an event on
// that id, and the event can be late. The refusals in open() happen before any of it, so a host
// that cannot be reached costs no connection and no close - which is also why every test written
// before this task behaves exactly as it did.

int FakeTlsSocket::beginConnection(std::uint64_t deadline_ms) {
  ++connections_;
  if (as_v0_1_0) {
    // v0.1.0: one socket, and the one close flag cleared before the dial.
    v010_closed_ = false;
    return kFirstSocketId;
  }
  return rotation_.begin(rotation_.nextId(), deadline_ms);
}

bool FakeTlsSocket::closedNow() const {
  return as_v0_1_0 ? v010_closed_ : rotation_.closedSeen();
}

void FakeTlsSocket::deliverClose(int id) {
  // Into the record too, as the board does from the library's event task
  // (components/modem/walter_tls.cpp, noteClose): only for the id this connection is on, and only
  // once the request has gone out, which the record itself decides.
  if (record_ != nullptr && id == socket_id_) record_->wasClosed(clock_.nowMs());
  if (as_v0_1_0) {
    v010_closed_ = true;  // one flag, whatever the id named
    return;
  }
  rotation_.onClose(id);
}

void FakeTlsSocket::theServerClosed() {
  // The script may say when it is handed over instead (task p15-02): in the 8 November stall the
  // server answered and its close arrived while the receive was hanging, so it cannot be
  // delivered the moment the response was built.
  if (close_after_ms != 0) {
    close_scripted_ = true;
    return;
  }
  // A drop in the middle of a body is the close arriving while the body is being read, not the
  // race between a Content-Length and a FIN: it is never held back, and never lost.
  if (close_event_lost && !dropped_) return;
  const int late = dropped_ ? 0 : close_event_lateness;
  if (late <= 0) {
    deliverClose(socket_id_);
    return;
  }
  if (kept_count_ >= kKeptCloses) return;
  kept_[kept_count_].id = socket_id_;
  kept_[kept_count_].due = connections_ + static_cast<std::uint32_t>(late);
  ++kept_count_;
}

void FakeTlsSocket::deliverDueCloses() {
  std::size_t kept = 0;
  for (std::size_t i = 0; i < kept_count_; ++i) {
    if (kept_[i].due <= connections_) {
      deliverClose(kept_[i].id);
      ++late_closes;
    } else {
      kept_[kept++] = kept_[i];
    }
  }
  kept_count_ = kept;
}

// -- the scripted modem (task p15-02) ----------------------------------------------------------
// What the library's event task would bring in while a receive is running: the ring with the
// length the modem announced, and the close. Both are counted from the moment the request was
// whole on the wire, which is what the record counts from too.

void FakeTlsSocket::deliverScripted() {
  if (went_out_ms_ == 0) return;
  const std::uint64_t since = clock_.nowMs() - went_out_ms_;
  if (!ring_done_ && since >= ring_after_ms) {
    ring_done_ = true;
    rotation_.onRing(socket_id_);
    if (record_ != nullptr) record_->rang(clock_.nowMs(), ring_bytes);
  }
  if (!close_done_ && close_scripted_ && since >= close_after_ms) {
    close_done_ = true;
    deliverClose(socket_id_);
  }
}

void FakeTlsSocket::hang(std::uint32_t cost) {
  // In steps, so that the ring and the close land inside the hang and not after it. Once there is
  // nothing left to deliver the rest of it is one wait: a 30-second stall is 3 000 steps
  // otherwise, and the host suite pays for every one of them.
  constexpr std::uint32_t kStepMs = 10;
  std::uint32_t spent = 0;
  while (spent < cost) {
    std::uint32_t one = cost - spent;
    const bool nothing_left = ring_done_ && (close_done_ || !close_scripted_);
    if (!nothing_left && one > kStepMs) one = kStepMs;
    clock_.delayMs(one);
    spent += one;
    deliverScripted();
  }
}

// -- the modelled modem (task p25-01) ----------------------------------------------------------
// The response in the modem's buffer piece by piece, each piece announced by a ring the library
// hands over `handed_over_ms` later, and the close behind the last of them. Times are counted
// from the moment the request was whole on the wire, as the record's are.

void FakeTlsSocket::scheduleTheResponse() {
  events_.clear();
  next_event_ = 0;
  close_pending_ = false;
  if (stall || server_.no_response) return;  // nothing ever arrives, and nothing closes
  std::uint64_t at = went_out_ms_;
  std::size_t placed = 0;
  std::size_t piece = 0;
  int ring = 0;
  while (placed < cut_at_) {
    std::size_t bytes = segment_bytes;
    std::uint32_t after = piece == 0 ? first_arrival_ms : segment_gap_ms;
    if (piece < arrivals.size()) {
      bytes = arrivals[piece].bytes;
      after = arrivals[piece].after_ms;
    }
    ++piece;
    if (bytes == 0) continue;
    const std::size_t left = cut_at_ - placed;
    if (bytes > left) bytes = left;
    // The tail on its own: nothing before it reaches into the last `tail_bytes`.
    if (tail_bytes != 0 && left > tail_bytes && bytes > left - tail_bytes) bytes = left - tail_bytes;
    at += after;
    placed += bytes;
    Event arrives;
    arrives.at_ms = at;
    arrives.what = Happens::kArrives;
    arrives.bytes = bytes;
    events_.push_back(arrives);
    if (ring++ != ring_never_handed) {
      Event handed = arrives;
      handed.at_ms = at + handed_over_ms;
      handed.what = Happens::kRingHanded;
      events_.push_back(handed);
    }
  }
  // The scripted server answers and closes; a drop in the middle of a body is a close too. The
  // library can lose that event as it can lose a ring (`close_event_lost`), but never the close
  // of a dropped connection - as everywhere else in this class.
  if (!close_event_lost || dropped_) {
    Event closes;
    closes.at_ms = at + close_gap_ms + handed_over_ms;
    closes.what = Happens::kCloseHanded;
    events_.push_back(closes);
    close_pending_ = true;
  }
  // In the order they happen: a ring is handed over after pieces that arrived before that moment.
  for (std::size_t i = 1; i < events_.size(); ++i) {
    for (std::size_t j = i; j > 0 && events_[j].at_ms < events_[j - 1].at_ms; --j) {
      const Event moved = events_[j];
      events_[j] = events_[j - 1];
      events_[j - 1] = moved;
    }
  }
}

void FakeTlsSocket::happenUntilNow() {
  while (next_event_ < events_.size() && events_[next_event_].at_ms <= clock_.nowMs()) {
    const Event event = events_[next_event_++];
    switch (event.what) {
      case Happens::kArrives:
        arrived_ += event.bytes;
        break;
      case Happens::kRingHanded:
        // As the board does from the library's event task (components/modem/walter_tls.cpp,
        // socketEvent): the length into the rotation's count, and the ring into the record.
        a_ring_handed_ = true;
        rotation_.onRing(socket_id_, static_cast<std::uint32_t>(event.bytes));
        if (record_ != nullptr) record_->rang(clock_.nowMs(), static_cast<std::uint32_t>(event.bytes));
        break;
      case Happens::kCloseHanded:
        close_pending_ = false;
        deliverClose(socket_id_);
        break;
    }
  }
}

void FakeTlsSocket::pass(std::uint32_t ms) {
  happenUntilNow();
  while (ms > 0) {
    std::uint32_t step = ms;
    if (next_event_ < events_.size()) {
      const std::uint64_t until = events_[next_event_].at_ms - clock_.nowMs();
      if (until < step) step = static_cast<std::uint32_t>(until);
    }
    if (step != 0) clock_.delayMs(step);
    ms -= step;
    happenUntilNow();
  }
}

core::net::ReadAnswer FakeTlsSocket::askTheModem(std::uint8_t* out, std::size_t want) {
  core::net::ReadAnswer answer;
  // One call into the library, through the one door and under its rule (sim/modem_library.h):
  // not asked after a call that was not answered, left unanswered or refused when the script
  // names `socketReceive`.
  ModemLibrary::Call call(library, "socketReceive");
  if (call.end() == core::uplink::CallEnd::kNotAsked) return answer;
  answer.end = core::net::AskEnd::kFailed;
  answer.held_type = failed_held_type;
  answer.held_count = failed_held_count;
  if (!call.goesOn()) {
    // WALTER_MODEM_STATE_TIMEOUT for the one the library gave up on, ..._ERROR for a refusal.
    answer.state = call.unanswered() ? core::net::kCallStateNoAnswer : 1;
    return answer;
  }
  happenUntilNow();
  const std::size_t held = bytes_gone_ ? 0 : arrived_ - read_;
  Read read;
  read.connection = connections_;
  read.at_ms = static_cast<std::uint32_t>(clock_.nowMs() - went_out_ms_);
  read.asked = want;
  read.held = held;
  read.before_a_ring = !a_ring_handed_;
  // The command's own length, with whatever arrives during it arriving.
  pass(ask_ms);
  const std::size_t held_after = bytes_gone_ ? 0 : arrived_ - read_;
  if (unanswered_beyond_announced && want > held && held_after > 0) {
    // The reading (fake_tls_socket.h): the count and the bytes disagree, the library takes the
    // `OK` for payload, and the command runs out the library's whole time-out - past whatever
    // deadline the caller had, as its blocking call does - with the bytes gone from the modem.
    const std::uint32_t whole = library != nullptr ? library->command_timeout_ms
                                                   : kLibraryCommandTimeoutMs;
    pass(whole > ask_ms ? whole - ask_ms : 0);
    bytes_gone_ = true;
    call.wasLeftUnanswered();
    read.unanswered = true;
    reads.push_back(read);
    answer.state = core::net::kCallStateNoAnswer;
    return answer;
  }
  if (held == 0) {
    // Nothing held when the command arrived: `+CME ERROR: 4`, which the board reads as *nothing
    // buffered yet*.
    reads.push_back(read);
    answer.end = core::net::AskEnd::kNothing;
    return answer;
  }
  std::size_t n = held < want ? held : want;
  if (n > piece_bytes) n = piece_bytes;
  std::memcpy(out, response_.data() + read_, n);
  read_ += n;
  bytes_out += n;
  read.got = n;
  reads.push_back(read);
  answer.end = core::net::AskEnd::kBytes;
  answer.bytes = n;
  return answer;
}

// v0.1.18's receive loop, as components/modem/walter_tls.cpp had it before task p25-01, over the
// same modelled modem: ask for 1500 or the caller's room whatever was announced, and every 50 ms
// while nothing has arrived. Kept so that the fault can be shown and not only said.
interfaces::TlsRecv FakeTlsSocket::receiveAsV0118(std::uint8_t* out, std::size_t max,
                                                  std::size_t* got, std::uint64_t deadline_ms) {
  constexpr std::uint32_t kReceivePollMs = 50;
  const std::size_t want = max > core::net::kReadAtMost ? core::net::kReadAtMost : max;
  for (;;) {
    if (clock_.nowMs() >= deadline_ms) return interfaces::TlsRecv::kTimeout;
    rotation_.clearRing();
    const std::uint64_t asked_at = clock_.nowMs();
    const core::net::ReadAnswer answer = askTheModem(out, want);
    if (answer.end == core::net::AskEnd::kNotAsked) return interfaces::TlsRecv::kError;
    const std::uint64_t came_back = clock_.nowMs();
    const std::uint32_t took_ms = static_cast<std::uint32_t>(came_back - asked_at);
    if (answer.end == core::net::AskEnd::kBytes) {
      *got = answer.bytes;
      if (record_ != nullptr) record_->gotData(came_back, answer.bytes, took_ms);
      return interfaces::TlsRecv::kData;
    }
    if (answer.end == core::net::AskEnd::kFailed) {
      if (record_ != nullptr) record_->receiveFailed(came_back, took_ms, answer.state, answer.cme);
      return closedNow() ? interfaces::TlsRecv::kClosed : interfaces::TlsRecv::kError;
    }
    if (record_ != nullptr) record_->notYet();
    if (closedNow()) return interfaces::TlsRecv::kClosed;
    std::uint64_t until = clock_.nowMs() + kReceivePollMs;
    if (until > deadline_ms) until = deadline_ms;
    while (clock_.nowMs() < until && !rotation_.ringSeen() && !closedNow()) pass(5);
  }
}

void FakeTlsSocket::endConnection() {
  if (as_v0_1_0) return;
  // The scripted server closes *after* it answers. A connection it never answered - a handshake
  // on its own (core/update/tls_check.h), a stall, a request that went nowhere - has no close on
  // its way, so nothing is owed. The board tells the two apart by whether receive() ever
  // returned a byte and calls end() or cancel() the same way
  // (components/modem/walter_tls.cpp, close()); what a debt that is never paid costs, and how
  // long it lives, is in socket_rotation.h.
  if (!answered_) {
    rotation_.cancel();
    return;
  }
  rotation_.end();
}

interfaces::TlsOpen FakeTlsSocket::open(const char* host, std::uint16_t, std::uint8_t root,
                                        std::uint64_t deadline_ms) {
  ++opens;
  last_root = root;
  last_host = host != nullptr ? host : "";
  if (open_) return interfaces::TlsOpen::kBusy;
  // A call into the library that was not answered earlier in this boot: nothing is tried, and
  // the answer is its own (components/modem/walter_tls.cpp, open()).
  if (modemUnanswered()) return interfaces::TlsOpen::kModemUnanswered;
  if (no_uplink) return interfaces::TlsOpen::kNoUplink;
  if (root >= core::net::tlsRootCount()) return interfaces::TlsOpen::kNoSuchRoot;
  // The dial, which is the call that was left unanswered on 27 December 2026. Left unanswered it
  // has cost the library's whole time-out by the time this line returns, and the rule has had
  // the modem reset by its line.
  ModemLibrary::Call dial(library, "socketDial");
  if (dial.unanswered()) return interfaces::TlsOpen::kModemUnanswered;
  if (!dial.goesOn()) {
    ++connect_failures;
    return interfaces::TlsOpen::kDialRefused;
  }
  if (!spend(connect_ms, deadline_ms)) return interfaces::TlsOpen::kTimeout;
  std::uint8_t chain_root = 0;
  if (!server_.rootOf(last_host, &chain_root)) {
    ++connect_failures;
    return dial_opaque ? interfaces::TlsOpen::kDialRefused : interfaces::TlsOpen::kConnectFailed;
  }
  // The rail: a chain that does not end at the root asked for is a failed handshake, and so is
  // a server scripted to break every handshake.
  if (refuse_tls || chain_root != root) {
    ++tls_failures;
    return dial_opaque ? interfaces::TlsOpen::kDialRefused : interfaces::TlsOpen::kTlsFailed;
  }
  socket_id_ = beginConnection(deadline_ms);
  socket_ids.push_back(socket_id_);
  // Which socket this call is on, into the record (task p15-02), and the script for this
  // connection back to its beginning.
  if (record_ != nullptr) record_->onSocket(socket_id_);
  went_out_ms_ = 0;
  not_yet_left_ = not_yet_receives;
  receive_hung_ = false;
  ring_done_ = ring_bytes == 0;
  close_scripted_ = false;
  close_done_ = false;
  // ... and the modelled modem's (task p25-01): a new socket holds nothing and has rung nothing.
  events_.clear();
  next_event_ = 0;
  arrived_ = 0;
  bytes_gone_ = false;
  a_ring_handed_ = false;
  close_pending_ = false;
  // And now the events the library had not got round to: *after* the flags were cleared, which
  // is the board's race and the harshest moment for them to land.
  deliverDueCloses();
  open_ = true;
  request_.clear();
  response_.clear();
  read_ = 0;
  cut_at_ = 0;
  answered_ = false;
  dropped_ = false;
  return interfaces::TlsOpen::kOpen;
}

bool FakeTlsSocket::send(const std::uint8_t* data, std::size_t size, std::uint64_t deadline_ms) {
  if (!open_ || data == nullptr) return false;
  // The board, when a late close had set the flag: `send` stops and the request never goes out.
  if (closedNow()) return false;
  ModemLibrary::Call call(library, "socketSend");
  if (!call.goesOn()) return false;
  if (!spend(piece_ms, deadline_ms)) return false;
  request_.append(reinterpret_cast<const char*>(data), size);
  if (!answered_ && requestComplete()) {
    // The moment the request is whole on the wire, which is what the script's own times and the
    // record's `at_ms` are both counted from (task p15-02).
    went_out_ms_ = clock_.nowMs();
    answer();
  }
  return true;
}

// The head is in and, for a body, Content-Length bytes after it.
bool FakeTlsSocket::requestComplete() const {
  const std::size_t end = request_.find("\r\n\r\n");
  if (end == std::string::npos) return false;
  const std::string head = request_.substr(0, end);
  std::size_t length = 0;
  std::size_t at = head.find("\r\nContent-Length:");
  if (at == std::string::npos) at = head.find("\r\ncontent-length:");
  if (at != std::string::npos) {
    at = head.find(':', at) + 1;
    while (at < head.size() && head[at] == ' ') ++at;
    while (at < head.size() && head[at] >= '0' && head[at] <= '9') {
      length = length * 10 + static_cast<std::size_t>(head[at] - '0');
      ++at;
    }
  }
  return request_.size() >= end + 4 + length;
}

void FakeTlsSocket::answer() {
  answered_ = true;
  const int number = requests++;
  response_ = server_.respond(request_);
  cut_at_ = response_.size();
  if (drop_after_response_bytes >= 0 && static_cast<std::size_t>(drop_after_response_bytes) < cut_at_) {
    cut_at_ = static_cast<std::size_t>(drop_after_response_bytes);
    dropped_ = true;
  }
  if (number == drop_at_request) {
    // After N bytes of the body: the body begins after the head's empty line.
    const std::string text(response_.begin(), response_.end());
    const std::size_t body_at = text.find("\r\n\r\n");
    if (body_at != std::string::npos) {
      const std::size_t cut = body_at + 4 + static_cast<std::size_t>(drop_after_body_bytes);
      if (cut < cut_at_) {
        cut_at_ = cut;
        dropped_ = true;
      }
    }
  }
  // The modelled modem (task p25-01): the response reaches it in pieces, at their own times, and
  // the close behind them - none of it is here yet.
  if (modem_reads) {
    scheduleTheResponse();
    return;
  }
  // The scripted server answers and closes (`Connection: close`), so its close is on its way the
  // moment the response is: delivered now, or at a later connection (close_event_lateness).
  theServerClosed();
}

interfaces::TlsRecv FakeTlsSocket::receive(std::uint8_t* out, std::size_t max, std::size_t* got,
                                           std::uint64_t deadline_ms) {
  if (got != nullptr) *got = 0;
  if (!open_ || out == nullptr || got == nullptr) return interfaces::TlsRecv::kError;
  // **The board's own loop over a modelled modem** (task p25-01, fake_tls_socket.h): what is
  // asked and when is core/net/announced_reads.h's, as it is on the board, and each ask is one
  // call of the library's.
  if (modem_reads) {
    happenUntilNow();
    if (as_v0_1_18) return receiveAsV0118(out, max, got, deadline_ms);
    ModemClock modem_clock(*this);
    ModemAsks asks(*this);
    return core::net::receiveAnnounced(asks, rotation_, modem_clock, record_, out, max, got,
                                       deadline_ms);
  }
  // One receive of this fake's is the board's whole loop of them, and so one call of the
  // library's here: not asked after a call that was not answered, and left unanswered when the
  // script says so - by name, or by the stall below, whose `receive_state` 2 **is** the library's
  // own time-out (task p24-01).
  ModemLibrary::Call call(library, "socketReceive");
  if (!call.goesOn()) return interfaces::TlsRecv::kError;
  // -- the scripted modem first (task p15-02) ------------------------------------------------
  // The asks the board's own receive loop makes and answers before a byte of the response is
  // handed over: the polls that say *nothing buffered yet*, and then the one command the modem
  // leaves unanswered. Nothing of this can be reached through this fake's loop - the loop is the
  // board's - so the fake says the same things to the same record (fake_tls_socket.h).
  deliverScripted();
  while (not_yet_left_ > 0) {
    --not_yet_left_;
    if (record_ != nullptr) record_->notYet();
    if (!spend(not_yet_ms, deadline_ms)) return interfaces::TlsRecv::kTimeout;
    deliverScripted();
  }
  if (receive_hangs_ms != 0 && !receive_hung_) {
    receive_hung_ = true;
    const std::uint64_t asked = clock_.nowMs();
    // Past the deadline if the script says so, which is what the library's blocking call does:
    // the wall is read before a receive and not during it (interfaces/tls_socket.h), so a 30 s
    // stall happens under a 15 s piece deadline and comes out as kError and not as a timeout.
    hang(receive_hangs_ms);
    if (receive_state == core::net::kCallStateNoAnswer) call.wasLeftUnanswered();
    if (record_ != nullptr) {
      record_->receiveFailed(clock_.nowMs(), static_cast<std::uint32_t>(clock_.nowMs() - asked),
                             receive_state, receive_cme);
    }
    // **The board's own answer from here, and not a habit of this fake's**: a receive that
    // failed with the close already handed over is the other end hanging up (kClosed), and one
    // with no close seen is this socket failing (kError). Until task p15-03 this returned kError
    // either way, which the board has never done; that task moved the decision into a rule and
    // task p15-05 took the rule's one more ask out again - the decision itself stays, here and
    // in components/modem/walter_tls.cpp, which is the point of this socket being the board's
    // peer. **No second command is sent**: whatever the script still holds of the response is
    // not handed over, exactly as the modem's bytes are gone when the command gives up.
    return closedNow() ? interfaces::TlsRecv::kClosed : interfaces::TlsRecv::kError;
  }
  if (stall || server_.no_response || !answered_) {
    // Nothing will come: the deadline.
    spend(0xFFFFFFFFu, deadline_ms);
    return interfaces::TlsRecv::kTimeout;
  }
  if (read_ >= cut_at_) {
    // Everything there was: the server closes after its response (Connection: close), and a
    // dropped connection looks exactly the same from here - *once the close has been delivered*.
    if (closedNow()) return interfaces::TlsRecv::kClosed;
    // It has not been (close_event_lateness). To the modem this is a socket with nothing
    // buffered and no close seen, and the board's receive loop waits for one or the other. A
    // request that ends on its Content-Length never gets here, which is why the first request of
    // every wake worked and the second did not.
    spend(0xFFFFFFFFu, deadline_ms);
    return interfaces::TlsRecv::kTimeout;
  }
  // What this one command costs, so that the record can say when the receive was asked as well as
  // when it came back (task p15-07): the board reads its clock either side of `socketReceive`.
  const std::uint64_t asked_at = clock_.nowMs();
  if (!spend(piece_ms, deadline_ms)) return interfaces::TlsRecv::kTimeout;
  std::size_t n = cut_at_ - read_;
  if (n > max) n = max;
  if (n > piece_bytes) n = piece_bytes;
  std::memcpy(out, response_.data() + read_, n);
  read_ += n;
  bytes_out += n;
  *got = n;
  if (record_ != nullptr) {
    record_->gotData(clock_.nowMs(), n, static_cast<std::uint32_t>(clock_.nowMs() - asked_at));
  }
  return interfaces::TlsRecv::kData;
}

void FakeTlsSocket::close() {
  if (!open_) return;  // a refused open costs no connection and settles nothing
  ++closes;
  open_ = false;
  // AT+SQNSH, when the library may still be asked; the socket is gone either way.
  { ModemLibrary::Call call(library, "socketClose"); }
  endConnection();
  // The modelled modem's close that had not been handed over when the call ended - a body framed
  // by a length ends on its last byte, before the `+SQNSH` behind it - arrives now, before the
  // next connection: owed by end() a line ago and paid here, which is the well-behaved case of
  // core/net/socket_rotation.h. (The late and the lost close have knobs and tests of their own.)
  if (modem_reads && close_pending_) {
    close_pending_ = false;
    deliverClose(socket_id_);
  }
}

}  // namespace sim
