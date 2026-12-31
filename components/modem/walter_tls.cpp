#include "modem/walter_tls.h"

#include "esp_log.h"

#include "WalterModem.h"

#include "core/net/announced_reads.h"
#include "core/net/trust.h"

namespace modem {

namespace {

// The record of a failed receive names three types of the library's response in words
// (core/net/call_record.h, task p25-01), by the numbers they have at walter-modem 1.5.0. A library
// that reorders `WalterModemRspDataType` is to fail here and not in a reading off a mast.
static_assert(static_cast<int>(WALTER_MODEM_RSP_DATA_TYPE_NO_DATA) == core::net::kCallHeldNothing,
              "core/net/call_record.h names the library's response types by number");
static_assert(static_cast<int>(WALTER_MODEM_RSP_DATA_TYPE_CME_ERROR) == core::net::kCallHeldCmeError,
              "core/net/call_record.h names the library's response types by number");
static_assert(static_cast<int>(WALTER_MODEM_RSP_DATA_TYPE_SOCKET) == core::net::kCallHeldReceive,
              "core/net/call_record.h names the library's response types by number");
static_assert(core::net::kReadAtMost == kSocketReceiveMax,
              "a read asks for no more than one socketReceive returns");

// What the library's event task tells us about a socket: a ring (bytes arrived) and a close. It
// is handed the socket object, so the flags live in that object's rotation
// (core/net/socket_rotation.h) - per id, and a close for the id not in use changes nothing about
// the one in use. That is task p8-03's whole business: before it there was one flag for socket
// 1, cleared by every open, and the previous connection's close landed on the next connection.
void socketEvent(WMSocketEventType event, const WMSocketEventData* data, void* args) {
  WalterTlsSocket* self = static_cast<WalterTlsSocket*>(args);
  if (self == nullptr || data == nullptr) return;
  if (event == WALTER_MODEM_SOCKET_EVENT_RING) {
    // `data_len` is the `<n>` of `+SQNSRING: <id>,<n>`, which the ring mode this firmware asks
    // for always carries (WALTER_MODEM_SOCKET_RING_MODE_DATA_AMOUNT, open() below; the parser is
    // WalterModem.cpp's `+SQNSRING: ` case). This is the only place in this firmware that reads
    // it. **It is what the next read asks for** (task p25-01, core/net/announced_reads.h): the
    // rotation adds it to what this id has announced and nobody has read...
    self->rotation().onRing(data->conn_id, data->data_len);
    // ... and it goes into the record of this call (task p15-02), the one figure the 8 November
    // stall is read against (docs/bench.md §13).
    self->noteRing(data->conn_id, data->data_len);
  }
  if (event == WALTER_MODEM_SOCKET_EVENT_DISCONNECTED) {
    self->rotation().onClose(data->conn_id);
    self->noteClose(data->conn_id);
  }
}

}  // namespace

// ------------------------------------------------------------------------------------ the socket

// The two the event task brings. Both run on the library's event task, not on the one making the
// request, which is what core/net/call_record.h's lock-free append is for. An event for an id
// this connection is not on says nothing about this call: the rotation counts it and the record
// ignores it, exactly as task p8-03 decided for the flags.
void WalterTlsSocket::noteRing(int id, std::uint16_t announced) {
  if (record_ == nullptr || id != rotation_.currentId()) return;
  record_->rang(clock_.nowMs(), announced);
}

void WalterTlsSocket::noteClose(int id) {
  if (record_ == nullptr || id != rotation_.currentId()) return;
  record_->wasClosed(clock_.nowMs());
}

bool WalterTlsSocket::configure(int id) {
  // The socket's parameters, every time: a previous life of the modem may have left others.
  WalterModemRsp rsp = {};
  return answered(door().ask("socketConfig", &rsp, [id](WalterModemRsp* r) {
    return WalterModem::socketConfig(id, kSocketPdpContext, kSocketPacketBytes,
                                     kSocketExchangeTimeoutS, kSocketConnectTimeoutS,
                                     kSocketSendDelayMs, r);
  }));
}

void WalterTlsSocket::askForASecondSocket(std::uint64_t deadline_ms) {
  asked_for_a_second_ = true;
  // The deprecated overload with no id is the only public way to `_socketReserve()`, which is
  // the only thing that gives an entry of the library's set an id other than 1 (walter_tls.h).
  // Deprecated and warned about since 1.5.0; there is no supported call that does this, and
  // without it consecutive connections could only share socket 1.
  //
  // The overload also logs `DEPRECATION: Use socketConfig(socket_id, pdp_ctx_id, mtu,
  // exchange_timeout, conn_timeout, send_delay_ms, rsp, cb, args) instead` at warning level
  // (WalterSocket.cpp), which is what the first unit's console printed on the first connection of
  // a boot and what the review of phase 8 asked about: it reads as a mistake and is not one -
  // every socketConfig this firmware makes **is** the current signature, and this one call is a
  // reserve and not a config. Every other deprecated call of the library is one this firmware
  // does not make, so the tag can go, for the right reason and in the place that has it.
  esp_log_level_set("DEPRECATION", ESP_LOG_NONE);
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
  WalterModemRsp rsp = {};
  const bool reserved = answered(door().ask("socketConfig", &rsp, [](WalterModemRsp* r) {
    return WalterModem::socketConfig(r, nullptr, nullptr, kSocketPdpContext, kSocketPacketBytes,
                                     kSocketExchangeTimeoutS, kSocketConnectTimeoutS,
                                     kSocketSendDelayMs);
  }));
#pragma GCC diagnostic pop
  if (!reserved) return;
  // Which id it was. `rsp->data.profileId` is zeroed by `_queueModemCMD` before the command even
  // goes out, so it is found by asking: an id no entry carries is a local false, and the first
  // one accepted is the entry just reserved.
  for (int id = kSecondSocketHighest; id >= kSecondSocketLowest; --id) {
    if (!before(deadline_ms)) return;
    if (configure(id)) {
      rotation_.useIds(kSocketId, id);
      return;
    }
  }
}

interfaces::TlsOpen WalterTlsSocket::open(const char* host, std::uint16_t port, std::uint8_t root,
                                          std::uint64_t deadline_ms) {
  if (open_) return interfaces::TlsOpen::kBusy;
  if (host == nullptr || host[0] == 0) return interfaces::TlsOpen::kConnectFailed;
  // A call into the library that was not answered earlier in this boot: nothing is tried, and the
  // reason is its own and not *the uplink is not up* (task p24-01, core/uplink/modem_calls.h).
  if (modemUnanswered()) return interfaces::TlsOpen::kModemUnanswered;
  if (uplink_.state() != interfaces::UplinkState::kUp) return interfaces::TlsOpen::kNoUplink;
  if (root >= core::net::tlsRootCount()) return interfaces::TlsOpen::kNoSuchRoot;
  if (!before(deadline_ms)) return interfaces::TlsOpen::kTimeout;
  if (!handler_set_) {
    WalterTlsSocket* const self = this;
    (void)door().askWithout("setSocketEventHandler", NoResponse::kNeverUnanswered, [self] {
      WalterModem::setSocketEventHandler(socketEvent, self);
      return true;
    });
    handler_set_ = true;
  }
  if (!asked_for_a_second_) askForASecondSocket(deadline_ms);
  if (modemUnanswered()) return interfaces::TlsOpen::kModemUnanswered;
  if (!before(deadline_ms)) return interfaces::TlsOpen::kTimeout;

  // The id this connection takes, and its parameters. A configure that fails on the second id is
  // a modem whose socket set has been reset under us (its ids are all 1 again), so the second is
  // given up and the first - which every entry carries - is used instead; the next modem start
  // asks again.
  //
  // `orUnanswered()` is what every failure below answers through: the step's own word where the
  // modem answered and said no, and kModemUnanswered where the call was one the library timed out.
  int id = rotation_.nextId();
  if (!configure(id)) {
    if (id == kSocketId) return orUnanswered(interfaces::TlsOpen::kConnectFailed);
    if (modemUnanswered()) return interfaces::TlsOpen::kModemUnanswered;
    asked_for_a_second_ = false;
    rotation_.useIds(kSocketId, 0);
    id = kSocketId;
    if (!configure(id)) return orUnanswered(interfaces::TlsOpen::kConnectFailed);
  }
  if (!before(deadline_ms)) return interfaces::TlsOpen::kTimeout;
  // The rule: wait out a close this id still owes, then start with its flags clear.
  if (rotation_.begin(id, deadline_ms) != id) return interfaces::TlsOpen::kConnectFailed;
  // Which socket this call is on, into its record (task p15-02): the one figure of the stall that
  // `lte`'s rotation block could only be counted forward through by hand.
  if (record_ != nullptr) record_->onSocket(id);
  if (!before(deadline_ms)) return interfaces::TlsOpen::kTimeout;
  // Rings that say how much arrived, bytes as bytes, no listening, bytes sent as bytes.
  WalterModemRsp rsp = {};
  if (!answered(door().ask("socketConfigExtended", &rsp, [id](WalterModemRsp* r) {
        return WalterModem::socketConfigExtended(id, WALTER_MODEM_SOCKET_RING_MODE_DATA_AMOUNT,
                                                 WALTER_MODEM_SOCKET_RECV_MODE_TEXT, 0,
                                                 WALTER_MODEM_SOCKET_LISTEN_MODE_DISABLED,
                                                 WALTER_MODEM_SOCKET_SEND_MODE_TEXT, r);
      }))) {
    rotation_.cancel();
    return orUnanswered(interfaces::TlsOpen::kConnectFailed);
  }
  if (!before(deadline_ms)) return interfaces::TlsOpen::kTimeout;
  // TLS on, with the profile that validates the chain against this root (core/net/trust.h:
  // tlsProfileOf). The profile itself was configured by WalterTlsStore::configureProfile.
  const int profile = core::net::tlsProfileOf(root);
  if (!answered(door().ask("socketConfigSecure", &rsp, [id, profile](WalterModemRsp* r) {
        return WalterModem::socketConfigSecure(id, true, profile, r);
      }))) {
    rotation_.cancel();
    return orUnanswered(interfaces::TlsOpen::kConnectFailed);
  }
  if (!before(deadline_ms)) return interfaces::TlsOpen::kTimeout;
  // The dial: DNS, TCP and the TLS handshake, in command mode. One ERROR for all three failures
  // (walter_tls.h), hence kDialRefused - **and a dial the modem did not answer at all is not one
  // of them** (task p24-01): the modem's own bound on a dial is kSocketConnectTimeoutS, ten
  // seconds under the library's command time-out, so a dial that finds nothing is answered `ERROR`
  // by the modem and is refused; one the library had to give up on is the call of 27 December
  // 2026, and the door has had the modem reset by its line before this line is reached.
  const core::uplink::CallEnd dialled =
      door().ask("socketDial", &rsp, [id, port, host](WalterModemRsp* r) {
        return WalterModem::socketDial(id, WALTER_MODEM_SOCKET_PROTO_TCP, port, host, 0,
                                       WALTER_MODEM_ACCEPT_ANY_REMOTE_DISABLED, r);
      });
  if (!answered(dialled)) {
    // Nothing answered, so nothing will close: cancel(). A `+SQNSH` the modem may yet send for
    // a half-opened connection sets this id's flag and the next begin() on it clears it again.
    rotation_.cancel();
    return orUnanswered(interfaces::TlsOpen::kDialRefused);
  }
  received_ = false;
  open_ = true;
  return interfaces::TlsOpen::kOpen;
}

bool WalterTlsSocket::send(const std::uint8_t* data, std::size_t size, std::uint64_t deadline_ms) {
  if (!open_ || data == nullptr) return false;
  const int id = rotation_.currentId();
  while (size > 0) {
    if (!before(deadline_ms) || rotation_.closedSeen()) return false;
    const std::size_t n = size > kSocketReceiveMax ? kSocketReceiveMax : size;
    // The library takes a non-const pointer and does not write through it (it hands the bytes to
    // uart_write_bytes after the modem's prompt).
    WalterModemRsp rsp = {};
    std::uint8_t* const bytes = const_cast<std::uint8_t*>(data);
    if (!answered(door().ask("socketSend", &rsp, [id, bytes, n](WalterModemRsp* r) {
          return WalterModem::socketSend(id, bytes, static_cast<std::uint16_t>(n),
                                         WALTER_MODEM_RAI_NO_INFO, r);
        }))) {
      return false;
    }
    data += n;
    size -= n;
  }
  return true;
}

interfaces::TlsRecv WalterTlsSocket::receive(std::uint8_t* out, std::size_t max, std::size_t* got,
                                             std::uint64_t deadline_ms) {
  if (got != nullptr) *got = 0;
  if (!open_ || out == nullptr || got == nullptr || max == 0) return interfaces::TlsRecv::kError;
  // **What is asked, and when, is core/net/announced_reads.h's** (task p25-01): a read for the
  // bytes the modem has announced and nobody has read, none before a ring, and the two asks that
  // remain for a ring the library dropped. This is the one thing that rule needs of the library:
  // one `AT+SQNSRECV=<id>,<want>` through the door, and what came of it.
  class Reads final : public core::net::ModemReads {
   public:
    Reads(WalterDoor& door, int id) : door_(door), id_(id) {}
    core::net::ReadAnswer ask(std::uint8_t* into, std::size_t want) override {
      core::net::ReadAnswer answer;
      WalterModemRsp rsp = {};
      const int id = id_;
      const core::uplink::CallEnd end =
          door_.ask("socketReceive", &rsp, [id, into, want](WalterModemRsp* r) {
            return WalterModem::socketReceive(id, into, want, r);
          });
      if (end == core::uplink::CallEnd::kNotAsked) return answer;
      if (end == core::uplink::CallEnd::kAnswered) {
        // Bytes, or `+SQNSRECV: <id>,0`: one of the two ways the modem says *nothing held*.
        const bool bytes = rsp.type == WALTER_MODEM_RSP_DATA_TYPE_SOCKET &&
                           rsp.data.socketResponse.bytesReceived > 0;
        answer.end = bytes ? core::net::AskEnd::kBytes : core::net::AskEnd::kNothing;
        answer.bytes = bytes ? rsp.data.socketResponse.bytesReceived : 0;
        return answer;
      }
      // The other way it says so - what the GM02SP on the first board answered every time
      // (23 October 2026, the library's own trace) to an `AT+SQNSRECV` sent with nothing
      // buffered: `+CME ERROR: 4`, *operation not supported*. Read as an error it made the loop
      // hang up before any server could answer, so that one code is *nothing held*.
      if (rsp.type == WALTER_MODEM_RSP_DATA_TYPE_CME_ERROR &&
          rsp.data.cmeError == WALTER_MODEM_CME_OPERATION_NOT_SUPPORTED) {
        answer.end = core::net::AskEnd::kNothing;
        return answer;
      }
      // Anything else is a failure, the library giving up on the command included, and the
      // record is given what the modem said and what the library made of it: its own state for
      // the command (WALTER_MODEM_STATE_TIMEOUT when nothing came back at all), the `+CME ERROR`
      // number when there was one, and **the response as the library left it** - its type, and
      // the count of a `+SQNSRECV: <id>,<n>` it had parsed when it gave up (task p25-01).
      answer.end = core::net::AskEnd::kFailed;
      answer.state = static_cast<std::uint8_t>(rsp.result);
      answer.cme = rsp.type == WALTER_MODEM_RSP_DATA_TYPE_CME_ERROR
                       ? static_cast<int>(rsp.data.cmeError)
                       : -1;
      answer.held_type = static_cast<std::uint8_t>(rsp.type);
      answer.held_count = rsp.type == WALTER_MODEM_RSP_DATA_TYPE_SOCKET
                              ? static_cast<int>(rsp.data.socketResponse.bytesReceived)
                              : -1;
      return answer;
    }

   private:
    WalterDoor& door_;
    int id_;
  } reads(door(), rotation_.currentId());
  const interfaces::TlsRecv end = core::net::receiveAnnounced(reads, rotation_, clock_, record_,
                                                              out, max, got, deadline_ms);
  if (end == interfaces::TlsRecv::kData) received_ = true;
  return end;
}

void WalterTlsSocket::sayClose() {
  // AT+SQNSH. A socket the other end already closed answers ERROR, which is fine: it is closed.
  // And where a call of this boot was not answered nothing is sent at all: the modem was reset
  // by its line, which closed every socket it had.
  //
  // Nor to a modem that is not up (task p26-02): a connection may now be open when the modem is
  // taken down, its sockets went with it, and a command sent to a modem that is off is a command
  // the library would have to give up on.
  if (uplink_.state() == interfaces::UplinkState::kDown) return;
  const int id = rotation_.currentId();
  WalterModemRsp rsp = {};
  (void)door().ask("socketClose", &rsp,
                   [id](WalterModemRsp* r) { return WalterModem::socketClose(id, r); });
}

void WalterTlsSocket::hangUp() {
  if (!open_) return;
  open_ = false;
  sayClose();
  // **Nothing is owed for it** (task p26-02, walter_tls.h): the other end was not asked to close
  // and has not said it would, so no `+SQNSH` is on its way and a debt here would be one nobody
  // pays. Two cases are the rule's own all the same: the other end did close meanwhile and the
  // close was seen, and a debt of an earlier connection on this id has now had a whole
  // connection to be paid in - end() settles both as it always has (core/net/socket_rotation.h).
  if (rotation_.closedSeen() || rotation_.owes(rotation_.currentId())) {
    rotation_.end();
  } else {
    rotation_.cancel();
  }
}

void WalterTlsSocket::close() {
  if (!open_) return;
  open_ = false;
  sayClose();
  // What this id owes is settled after the close command, not before it: the server's `+SQNSH`
  // may well have been dispatched while that command was in flight, and then nothing is owed.
  //
  // And it is owed only when the other end answered. The transport calls close() - and not
  // hangUp() - for a connection whose answer said `Connection: close`, whose body ran to the
  // close or whose call failed (task p26-02), and the server's FIN follows the last byte of
  // such an answer, so a connection that gave us bytes has a close on its way; a handshake with
  // no request behind it (core/update/tls_check.h) is closed by this end alone and has none, so
  // owing one for it would be a debt nobody can pay.
  // A debt that is never paid now costs one wait and one write-off and no more
  // (core/net/socket_rotation.h, *A debt lives for one connection*), but not making it in the
  // first place is still better than bounding it.
  if (received_) {
    rotation_.end();
  } else {
    rotation_.cancel();
  }
}

// ------------------------------------------------------------------------------------- the store

bool WalterTlsStore::writeRoot(std::uint8_t slot, const char* pem, std::uint64_t deadline_ms) {
  if (pem == nullptr || pem[0] == 0 || !uplink_.started()) return false;
  if (clock_.nowMs() >= deadline_ms) return false;
  // AT+SQNSNVW="certificate",<slot>,<size> and the PEM as the data (tlsWriteCredential). The
  // library hands its own command no response structure, so whether a false was the modem's or
  // the library's time-out is read by the clock (modem/walter_door.h).
  return answered(
      uplink_.door().askWithout("tlsWriteCredential", NoResponse::kByTheClock, [slot, pem] {
        return WalterModem::tlsWriteCredential(false, slot, pem);
      }));
}

bool WalterTlsStore::configureProfile(std::uint8_t profile, std::uint8_t slot, std::uint64_t deadline_ms) {
  if (!uplink_.started()) return false;
  if (clock_.nowMs() >= deadline_ms) return false;
  // AT+SQNSPCFG=<profile>,<TLS 1.2>,"",<validate the chain AND the host name>,<slot>,,,"","",0,1,0
  // (WalterModem.cpp, tlsConfigProfile). The library's default for the validation argument is
  // "validate nothing"; it is never left to the default here, and this is the only call.
  WalterModemRsp rsp = {};
  return answered(uplink_.door().ask("tlsConfigProfile", &rsp, [profile, slot](WalterModemRsp* r) {
    return WalterModem::tlsConfigProfile(profile, WALTER_MODEM_TLS_VALIDATION_URL_AND_CA,
                                         WALTER_MODEM_TLS_VERSION_12, slot, 0xff, 0xff, r);
  }));
}

}  // namespace modem
