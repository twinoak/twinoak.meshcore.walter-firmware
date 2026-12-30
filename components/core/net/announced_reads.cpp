#include "core/net/announced_reads.h"

namespace core {
namespace net {

interfaces::TlsRecv receiveAnnounced(ModemReads& modem, SocketRotation& rotation,
                                     interfaces::Clock& clock, CallRecord* record,
                                     std::uint8_t* out, std::size_t max, std::size_t* got,
                                     std::uint64_t deadline_ms) {
  if (got != nullptr) *got = 0;
  if (out == nullptr || got == nullptr || max == 0) return interfaces::TlsRecv::kError;
  // Since when this connection has been silent, as far as this call knows: since it was entered,
  // and after that since the last ask came back. A caller comes straight back after every piece
  // (core/net/http_over_tls.cpp), so that is since the last byte or the request going out.
  std::uint64_t quiet_since = clock.nowMs();
  for (;;) {
    const std::uint64_t now = clock.nowMs();
    if (now >= deadline_ms) return interfaces::TlsRecv::kTimeout;
    // The close before the count: the library hands a connection's rings over before its close,
    // so a close seen here means every ring that was handed over is already in the count below.
    const bool closed = rotation.closedSeen();
    const std::uint32_t unread = rotation.announced();
    std::size_t want = readFor(unread, max);
    // Nothing announced. Ask all the same in two cases, both for a ring that was dropped: the
    // other end has closed, and the connection has been silent for kUnannouncedAskMs.
    const bool unannounced = want == 0;
    if (unannounced && (closed || now - quiet_since >= kUnannouncedAskMs)) {
      want = readFor(static_cast<std::uint32_t>(kReadAtMost), max);
    }
    if (want == 0) {
      // Wait for a ring or the close, inside the deadline and no longer than the silence lasts.
      std::uint64_t until = quiet_since + kUnannouncedAskMs;
      if (until > deadline_ms) until = deadline_ms;
      while (clock.nowMs() < until && rotation.announced() == 0 && !rotation.closedSeen()) {
        clock.delayMs(kReadWaitStepMs);
      }
      continue;
    }

    // How long the command took, for the record: the library blocks until the modem answers or
    // its own command time-out ends it (task p15-02, core/net/call_record.h).
    const std::uint64_t asked_at = clock.nowMs();
    const ReadAnswer answer = modem.ask(out, want);
    // An earlier call of this boot was not answered: this one was not made, and there is nothing
    // the modem said about it to write down.
    if (answer.end == AskEnd::kNotAsked) return interfaces::TlsRecv::kError;
    const std::uint64_t came_back = clock.nowMs();
    const std::uint32_t took_ms = static_cast<std::uint32_t>(came_back - asked_at);
    quiet_since = came_back;

    if (answer.end == AskEnd::kBytes && answer.bytes > 0) {
      // The library copies what the modem said; never more than was asked.
      const std::size_t n = answer.bytes > want ? want : answer.bytes;
      // The count moves by what came - fewer than asked leaves the rest announced, and bytes
      // whose ring was dropped take it no lower than nothing.
      rotation.wasRead(static_cast<std::uint32_t>(n));
      *got = n;
      if (record != nullptr) record->gotData(came_back, n, took_ms);
      return interfaces::TlsRecv::kData;
    }
    if (answer.end == AskEnd::kFailed) {
      if (record != nullptr) {
        // What the modem said and what the library made of it (task p15-02), and since task
        // p25-01 what this read had asked against what was announced, with what the library's
        // response held when it gave up: the three figures the reading in the header is held to.
        record->receiveFailed(came_back, took_ms, answer.state, answer.cme);
        record->receiveAsked(want, unread, answer.held_type, answer.held_count);
      }
      // The close seen: the other end hung up, and a failing call costs one command time-out
      // (task p15-05: nothing is asked again, the bytes are gone when the command gives up). No
      // close: this socket failing, which is told apart on purpose (interfaces/http.h,
      // kSocketFailed).
      return rotation.closedSeen() ? interfaces::TlsRecv::kClosed : interfaces::TlsRecv::kError;
    }
    // The modem holds nothing. Counted, as every *nothing buffered yet* has been; and whatever
    // was thought announced and unread was not there, so it comes off - only that much, so that a
    // ring handed over while the command was out stays counted.
    if (record != nullptr) record->notYet();
    rotation.wasRead(unread);
    // After the close, with everything read: the end. (A close that arrived while this command
    // was out is met at the top of the loop, and asked once more as the rule says.)
    if (closed) return interfaces::TlsRecv::kClosed;
  }
}

}  // namespace net
}  // namespace core
