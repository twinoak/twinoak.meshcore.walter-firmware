#include "core/uplink/call_in_hand.h"

namespace core {
namespace uplink {

namespace {

bool same(const char* a, const char* b) {
  while (*a != 0 && *a == *b) {
    ++a;
    ++b;
  }
  return *a == *b;
}

// Every name the door is handed (components/modem/walter_uplink.cpp, walter_tls.cpp), with the
// commands that call can send - read in the library at 1.5.0; the header says where and how.
// **New names at the end**: a call's number is its place here.
constexpr CallRow kCalls[] = {
    {"begin", 3},                    //  1  reset() and its +SYSSTART, AT+CMEE, AT+CEREG
    {"reset", 1},                    //  2  the wait for +SYSSTART, as one command
    {"checkComm", 1},                //  3  AT
    {"setOpState", 1},               //  4  AT+CFUN=
    {"getRAT", 1},                   //  5  AT+SQNMODEACTIVE?, or none when it is known
    {"setRAT", 1},                   //  6  AT+SQNMODEACTIVE=
    {"getSIMState", 1},              //  7  AT+CPIN?
    {"unlockSIM", 1},                //  8  AT+CPIN=, or getSIMState's one
    {"getSIMCardID", 1},             //  9  AT+SQNCCID
    {"getSIMCardIMSI", 1},           // 10  AT+CIMI
    {"getIdentity", 1},              // 11  AT+CGSN=2
    {"definePDPContext", 1},         // 12  AT+CGDCONT=
    {"configPSM", 1},                // 13  AT+CPSMS=
    {"setNetworkSelectionMode", 1},  // 14  AT+COPS=
    {"getNetworkRegState", 1},       // 15  AT+CEREG?, with no time-out of the caller's own
    {"getPDPAddress", 1},            // 16  AT+CGPADDR=
    {"getClock", 1},                 // 17  AT+CCLK?
    {"getRSSI", 1},                  // 18  AT+CSQ
    {"getSignalQuality", 1},         // 19  AT+CESQ
    {"getCellInformation", 1},       // 20  AT+SQNMONI=
    {"setNetworkEventHandler", 0},   // 21  stores a pointer
    {"setSocketEventHandler", 0},    // 22  stores a pointer
    {"tlsWriteCredential", 1},       // 23  AT+SQNSNVW= and the certificate after it
    {"tlsConfigProfile", 1},         // 24  AT+SQNSPCFG=
    {"socketConfig", 1},             // 25  AT+SQNSCFG=
    {"socketConfigExtended", 1},     // 26  AT+SQNSCFGEXT=
    {"socketConfigSecure", 1},       // 27  AT+SQNSSCFG=
    {"socketDial", 1},               // 28  AT+SQNSD=
    {"socketSend", 1},               // 29  AT+SQNSSENDEXT= and the bytes after it
    {"socketReceive", 1},            // 30  AT+SQNSRECV=
    {"socketClose", 1},              // 31  AT+SQNSH=
};
constexpr std::size_t kCallCount = sizeof kCalls / sizeof kCalls[0];
static_assert(kCallCount < kCallUnnamed, "a call's number is one byte, and 255 is taken");

constexpr std::uint8_t mostCommands() {
  std::uint8_t most = 0;
  for (std::size_t i = 0; i < kCallCount; ++i) {
    if (kCalls[i].commands > most) most = kCalls[i].commands;
  }
  return most;
}

constexpr std::uint32_t ceilingOf(std::uint8_t commands) {
  return commands * kLibraryCommandMs * kLibraryCommandAttempts + kCallMarginMs;
}

}  // namespace

const CallRow* callTable(std::size_t* count) {
  if (count != nullptr) *count = kCallCount;
  return kCalls;
}

std::uint8_t callNumber(const char* name) {
  if (name == nullptr) return kCallUnnamed;
  for (std::size_t i = 0; i < kCallCount; ++i) {
    if (same(kCalls[i].name, name)) return static_cast<std::uint8_t>(i + 1);
  }
  return kCallUnnamed;
}

const char* callName(std::uint8_t number) {
  if (number == kCallNone) return "";
  if (number <= kCallCount) return kCalls[number - 1].name;
  return "a call this firmware has no name for";
}

std::uint32_t callCeilingMs(std::uint8_t number) {
  if (number != kCallNone && number <= kCallCount) return ceilingOf(kCalls[number - 1].commands);
  return ceilingOf(mostCommands());
}

}  // namespace uplink
}  // namespace core
