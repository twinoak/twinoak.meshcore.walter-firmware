#include "core/net/http_over_tls.h"

#include <cstring>

#include "core/version.h"

namespace core {
namespace net {

namespace {

std::uint64_t sooner(std::uint64_t a, std::uint64_t b) { return a < b ? a : b; }

// The four ends a call can have because the connection it was put on had gone (task p26-02,
// http_over_tls.h): the request did not go out, the other end closed, the socket failed, or
// nothing came in the time a piece is given. Everything else is about the request or the answer
// and would end a second try the same way.
bool aConnectionThatHadGone(interfaces::HttpOutcome outcome) {
  return outcome == interfaces::HttpOutcome::kSendFailed ||
         outcome == interfaces::HttpOutcome::kClosed ||
         outcome == interfaces::HttpOutcome::kSocketFailed ||
         outcome == interfaces::HttpOutcome::kTimeout;
}

}  // namespace

HttpOverTls::HttpOverTls(interfaces::TlsSocket& socket, TrustLoader* trust, interfaces::Clock& clock)
    : socket_(socket), trust_(trust), clock_(clock) {}

void HttpOverTls::wipeHead() {
  volatile char* p = head_;
  for (std::size_t i = 0; i < sizeof head_; ++i) p[i] = 0;
}

interfaces::HttpConnections HttpOverTls::connections() const {
  interfaces::HttpConnections c;
  c.calls = requests_;
  c.opened = opened_;
  c.over_kept = over_kept_;
  c.found_closed = found_closed_;
  c.made_again = made_again_;
  return c;
}

bool HttpOverTls::keptIsFor(const interfaces::HttpRequest& request) const {
  return request.host != nullptr && request.port == kept_port_ && request.root == kept_root_ &&
         std::strcmp(request.host, kept_host_) == 0;
}

void HttpOverTls::rememberKept(const interfaces::HttpRequest& request) {
  const std::size_t length = request.host != nullptr ? std::strlen(request.host) : 0;
  // A host longer than a URL may carry cannot have been dialled through core/net/url.h; one that
  // somehow was is simply not kept, because it could not be compared whole afterwards.
  if (length == 0 || length > kMaxHostLength) {
    kept_ = false;
    socket_.close();
    return;
  }
  std::memcpy(kept_host_, request.host, length + 1);
  kept_port_ = request.port;
  kept_root_ = request.root;
  kept_ = true;
}

void HttpOverTls::hangUp() {
  if (!kept_) return;
  kept_ = false;
  // The other end was not asked to close and has not said it did: the close is this end's alone
  // (interfaces/tls_socket.h, hangUp). One it has closed meanwhile is settled the same way by
  // the socket layer, which knows.
  if (socket_.isOpen()) socket_.hangUp();
}

HttpOverTls::Try HttpOverTls::once(const interfaces::HttpRequest& request,
                                   interfaces::HttpWantedHeader* wanted, std::size_t wanted_count,
                                   interfaces::HttpResponse* response,
                                   interfaces::HttpBodySink& sink, std::uint64_t deadline,
                                   std::uint32_t piece_ms) {
  Try made;
  auto ends = [&made](interfaces::HttpOutcome outcome) {
    made.outcome = outcome;
    return made;
  };

  // The head first, so that a request that cannot be written costs no connection.
  parser_.begin(true, wanted, wanted_count);
  const std::size_t head_len = writeRequestHead(request, core::banner(), head_, sizeof head_);
  if (head_len == 0) return ends(interfaces::HttpOutcome::kBadRequest);
  if (request.root >= tlsRootCount()) return ends(interfaces::HttpOutcome::kTlsFailed);

  // The root this request is verified against, once per boot in practice (core/net/trust.h,
  // ensureRoot: another host's root that will not load is no reason to refuse this one).
  if (trust_ != nullptr) {
    const TrustOutcome t = trust_->ensureRoot(request.root, deadline);
    if (t == TrustOutcome::kFailed || t == TrustOutcome::kNotBegun) {
      return ends(interfaces::HttpOutcome::kTrustFailed);
    }
  }

  // **The connection: the kept one, when it can be trusted that far** (task p26-02, the header).
  if (kept_) {
    if (!socket_.isOpen()) {
      // Closed under this object - the modem went down, or something else used the socket.
      kept_ = false;
    } else if (!keptIsFor(request)) {
      // Another host, port or root: one connection at a time, so the kept one goes first.
      hangUp();
    } else if (socket_.peerClosed()) {
      // The modem has said the other end closed it while nothing was asked. Not a failure of
      // this call or of the one before: a new one is opened, and the count says how often.
      ++found_closed_;
      kept_ = false;
      socket_.close();
    } else if (const std::size_t unread = socket_.unread()) {
      // Bytes announced since the last answer ended. They belong to no call; they are written
      // down here and never read in this call's name.
      if (record_ != nullptr) record_->leftOver(LeftOver::kOnKept, unread);
      hangUp();
    } else {
      made.on_kept = true;
    }
  }

  if (made.on_kept) {
    ++over_kept_;
    if (record_ != nullptr) record_->overKept(kept_socket_);
  } else {
    ++connects_;
    const interfaces::TlsOpen opened = socket_.open(request.host, request.port, request.root, deadline);
    switch (opened) {
      case interfaces::TlsOpen::kOpen:
        break;
      case interfaces::TlsOpen::kNoUplink:
        return ends(interfaces::HttpOutcome::kNoUplink);
      case interfaces::TlsOpen::kTlsFailed:
      case interfaces::TlsOpen::kNoSuchRoot:
        return ends(interfaces::HttpOutcome::kTlsFailed);
      case interfaces::TlsOpen::kTimeout:
        return ends(interfaces::HttpOutcome::kTimeout);
      case interfaces::TlsOpen::kBusy:
      case interfaces::TlsOpen::kConnectFailed:
        return ends(interfaces::HttpOutcome::kConnectFailed);
      case interfaces::TlsOpen::kDialRefused:
        return ends(interfaces::HttpOutcome::kDialRefused);
      case interfaces::TlsOpen::kModemUnanswered:
        return ends(interfaces::HttpOutcome::kModemUnanswered);
    }
    ++opened_;
    // Which socket it took, for the record of a later call that goes over it: the socket layer
    // wrote it into this call's record when it opened (CallRecord::onSocket).
    kept_socket_ = record_ != nullptr ? static_cast<std::uint8_t>(record_->socketId()) : 0;
  }

  const bool sent = socket_.send(reinterpret_cast<const std::uint8_t*>(head_), head_len, deadline);
  // The head is on the wire (or refused): a credential in it is wiped now, before the body goes
  // and before the seconds a response takes over LTE-M, and not only at the end.
  if (request.sensitive) wipeHead();
  if (!sent) return ends(interfaces::HttpOutcome::kSendFailed);
  if (request.method == interfaces::HttpMethod::kPost && request.body_size > 0) {
    if (request.body == nullptr || !socket_.send(request.body, request.body_size, deadline)) {
      return ends(interfaces::HttpOutcome::kSendFailed);
    }
  }
  // The request is whole on the wire. Everything the modem says from here is counted from this
  // moment, which is the moment the 8 November stall begins (core/net/call_record.h).
  if (record_ != nullptr) {
    record_->wentOut(clock_.nowMs(),
                     head_len + (request.method == interfaces::HttpMethod::kPost ? request.body_size : 0));
  }

  // The response, piece by piece. The status and the framing headers are written into the
  // response **before the first body piece** reaches the sink (interfaces/http.h's promise: a sink
  // may decide from the status), through this relay; request() writes them again at the end.
  class Early final : public interfaces::HttpBodySink {
   public:
    Early(const ResponseParser& parser, interfaces::HttpResponse* response, interfaces::HttpBodySink& inner)
        : parser_(parser), response_(response), inner_(inner) {}
    bool piece(const std::uint8_t* data, std::size_t size) override {
      if (!filled_) {
        filled_ = true;
        response_->status = parser_.status();
        response_->has_content_length = parser_.hasContentLength();
        response_->content_length = parser_.contentLength();
        response_->chunked = parser_.chunked();
      }
      return inner_.piece(data, size);
    }

   private:
    const ResponseParser& parser_;
    interfaces::HttpResponse* response_;
    interfaces::HttpBodySink& inner_;
    bool filled_ = false;
  } early(parser_, response, sink);
  while (!parser_.done() && !parser_.failed()) {
    const std::uint64_t now = clock_.nowMs();
    if (now >= deadline) return ends(interfaces::HttpOutcome::kTimeout);
    std::size_t got = 0;
    const interfaces::TlsRecv r = socket_.receive(rx_, sizeof rx_, &got, sooner(deadline, now + piece_ms));
    switch (r) {
      case interfaces::TlsRecv::kData: {
        made.a_byte_came = true;
        const std::size_t taken = parser_.feed(rx_, got, early);
        // **An answer ends where its framing says, and what came behind it in the same read is
        // nobody's** (task p26-02): no request of this end's is out for it to answer. It is
        // counted for the record and the connection is not kept; nothing reads it as the next
        // call's answer, because the next call opens its own connection.
        if (parser_.done() && taken < got) made.past_the_end = got - taken;
        break;
      }
      case interfaces::TlsRecv::kClosed:
        return ends(parser_.closed() ? interfaces::HttpOutcome::kOk : interfaces::HttpOutcome::kClosed);
      case interfaces::TlsRecv::kTimeout:
        return ends(interfaces::HttpOutcome::kTimeout);
      case interfaces::TlsRecv::kError:
        // Not kClosed: the other end did not hang up, the socket did (interfaces/http.h,
        // kSocketFailed). On the board this is the modem answering an error to a receive, or not
        // answering it at all inside the library's 30 s command timeout.
        return ends(interfaces::HttpOutcome::kSocketFailed);
    }
  }
  if (parser_.failed()) {
    switch (parser_.error()) {
      case ParseError::kSinkStopped: return ends(interfaces::HttpOutcome::kSinkStopped);
      case ParseError::kTooLong: return ends(interfaces::HttpOutcome::kTooLong);
      default: return ends(interfaces::HttpOutcome::kMalformed);
    }
  }
  return ends(interfaces::HttpOutcome::kOk);
}

void HttpOverTls::request(const interfaces::HttpRequest& request, interfaces::HttpWantedHeader* wanted,
                          std::size_t wanted_count, interfaces::HttpResponse* response,
                          interfaces::HttpBodySink& sink) {
  if (response == nullptr) return;
  *response = interfaces::HttpResponse{};
  ++requests_;
  const std::uint64_t started = clock_.nowMs();
  const std::uint32_t total_ms = request.total_ms != 0 ? request.total_ms : kDefaultTotalMs;
  const std::uint32_t piece_ms = request.piece_ms != 0 ? request.piece_ms : kDefaultPieceMs;
  const std::uint64_t deadline = started + total_ms;

  bool again = false;
  for (;;) {
    // What the modem said in this one, from the beginning (task p15-02): the record belongs to
    // the request now starting whatever becomes of it, so that a call that never got its bytes
    // out is still the record a person reads beside its entry in `agent calls`.
    //
    // But one: a request made after a modem call was left unanswered asks the modem nothing (task
    // p24-01), so there is nothing the modem said in it - and the record that matters is the one
    // of the call it happened in, which is already kept. The live record is dropped rather than
    // begun, and the list's entry for this request leaves the kept one alone.
    const bool asks_nothing = socket_.modemUnanswered();
    if (record_ != nullptr && !again) {
      if (asks_nothing) {
        record_->drop();
      } else {
        record_->begin();
      }
    }

    Try made = once(request, wanted, wanted_count, response, sink, deadline, piece_ms);

    // **Made once more** (task p26-02, the header): the call was on a kept connection, it failed
    // the way a connection that had gone fails, and no byte of an answer had come - so nothing
    // of it reached the sink or the caller's headers. Inside the same deadline, on a new
    // connection, and never a third time: the second try is not on a kept connection.
    if (made.on_kept && !made.a_byte_came && aConnectionThatHadGone(made.outcome) &&
        !socket_.modemUnanswered() && clock_.nowMs() < deadline) {
      kept_ = false;
      socket_.close();
      ++made_again_;
      again = true;
      if (record_ != nullptr) {
        // The record is the second try's from here, and says in one line that there was a first.
        record_->begin();
        record_->madeAgain(static_cast<std::uint32_t>(clock_.nowMs() - started), made.outcome);
      }
      continue;
    }

    // Every way out: a sensitive head is gone whether it was sent, refused or half-written.
    if (request.sensitive) wipeHead();
    interfaces::HttpOutcome outcome = made.outcome;
    // A request that failed in a boot where the modem left a call unanswered failed for that
    // reason, whichever step it was at: the dial itself, a send, a receive, or an open that was
    // never tried because an earlier call had already ended the asking (task p24-01).
    if (outcome != interfaces::HttpOutcome::kOk && socket_.modemUnanswered()) {
      outcome = interfaces::HttpOutcome::kModemUnanswered;
    }
    response->outcome = outcome;
    response->status = parser_.status();
    response->has_content_length = parser_.hasContentLength();
    response->content_length = parser_.contentLength();
    response->chunked = parser_.chunked();
    response->connection_close = parser_.connectionClose();
    response->body_bytes = parser_.bodyBytes();
    response->elapsed_ms = static_cast<std::uint32_t>(clock_.nowMs() - started);
    response->kept_connection = made.on_kept;
    response->made_again = again;

    // **Is the connection kept for the next call?** (task p26-02, the header.) Only one whose
    // call came back whole, that can carry another, and that holds nothing nobody asked for.
    bool keep = outcome == interfaces::HttpOutcome::kOk && socket_.isOpen() && parser_.mayBeKept() &&
                parser_.status() < 400 && made.past_the_end == 0;
    const bool records = record_ != nullptr && !asks_nothing;
    if (made.past_the_end != 0 && records) record_->leftOver(LeftOver::kPastTheEnd, made.past_the_end);
    if (keep) {
      // What the modem announced for this answer and no read took: nobody's, and shown.
      if (const std::size_t unread = socket_.unread()) {
        if (records) record_->leftOver(LeftOver::kAnnouncedAtEnd, unread);
        keep = false;
      }
    }
    if (keep && socket_.peerClosed()) keep = false;

    // Before the close this end asks for: `+SQNSH` for our own AT+SQNSH is not the other end
    // hanging up, and the record is the receiving side of the call and not of the close.
    //
    // What the answer said of itself goes in first (task p15-07): the status, the framing, the
    // bytes and the server's `Connection: close`, which are what a call that *worked* is read by
    // when it is laid beside one that did not. A call nothing answered has a status of 0 and the
    // record says nothing about an answer.
    if (records) {
      record_->answerWas(*response);
      record_->ended(outcome);
    }
    if (keep) {
      rememberKept(request);
    } else {
      // As every call ended before task p26-02: an answer that said `Connection: close`, a body
      // that ran to the close, a failure of any kind. The other end's close is on its way or has
      // come, which is what close() - and not hangUp() - tells the socket layer.
      kept_ = false;
      socket_.close();
    }
    return;
  }
}

}  // namespace net
}  // namespace core
