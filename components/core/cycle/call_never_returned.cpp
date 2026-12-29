#include "core/cycle/call_never_returned.h"

#include <cstdio>

#include "core/uplink/call_in_hand.h"

namespace core {
namespace cycle {

namespace {

void put32(std::uint8_t* at, std::uint32_t value) {
  at[0] = static_cast<std::uint8_t>(value);
  at[1] = static_cast<std::uint8_t>(value >> 8);
  at[2] = static_cast<std::uint8_t>(value >> 16);
  at[3] = static_cast<std::uint8_t>(value >> 24);
}

std::uint32_t get32(const std::uint8_t* at) {
  return static_cast<std::uint32_t>(at[0]) | (static_cast<std::uint32_t>(at[1]) << 8) |
         (static_cast<std::uint32_t>(at[2]) << 16) | (static_cast<std::uint32_t>(at[3]) << 24);
}

std::size_t wrote(int n, std::size_t cap) {
  if (n <= 0) return 0;
  return static_cast<std::size_t>(n) < cap ? static_cast<std::size_t>(n) : cap - 1;
}

// A name out of the table is the library's identifier; the phrase for a number with no row is
// not one, and reads without the quotes an identifier gets.
bool isIdentifier(const char* name) {
  if (name == nullptr || name[0] == 0) return false;
  if (name[0] >= '0' && name[0] <= '9') return false;
  for (const char* p = name; *p != 0; ++p) {
    const char c = *p;
    const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    if (!letter) return false;
  }
  return true;
}

std::size_t clause(const char* name, unsigned ceiling_s, char* out, std::size_t cap) {
  if (out == nullptr || cap == 0) return 0;
  out[0] = 0;
  if (isIdentifier(name)) {
    return wrote(std::snprintf(out, cap, "`%s` did not return in %u s", name, ceiling_s), cap);
  }
  return wrote(std::snprintf(out, cap, "a call with no name here (number %s) did not return in %u s",
                             name != nullptr && name[0] != 0 ? name : "?", ceiling_s),
               cap);
}

}  // namespace

void encodeNeverReturned(std::uint8_t number, bool again, std::uint32_t wakes,
                         std::uint32_t at_epoch, std::uint8_t out[kNeverReturnedPayloadBytes]) {
  for (std::size_t i = 0; i < kNeverReturnedPayloadBytes; ++i) out[i] = 0;
  out[0] = number;
  out[1] = again ? kNeverReturnedAgain : 0;
  const std::uint32_t ceiling_s = uplink::callCeilingMs(number) / 1000u;
  out[2] = static_cast<std::uint8_t>(ceiling_s);
  out[3] = static_cast<std::uint8_t>(ceiling_s >> 8);
  put32(out + 4, wakes);
  put32(out + 8, at_epoch);
  const char* name = uplink::callName(number);
  if (!isIdentifier(name)) return;  // no row: the number is what the line says
  for (std::size_t i = 0; i + 1 < kNeverReturnedCallBytes && name[i] != 0; ++i) {
    out[16 + i] = static_cast<std::uint8_t>(name[i]);
  }
}

bool decodeNeverReturned(const update::Entry& entry, NeverReturnedPayload* out) {
  if (out == nullptr || entry.kind != update::kind::kCallNeverReturned) return false;
  if (entry.size != kNeverReturnedPayloadBytes) return false;
  const std::uint8_t* p = entry.payload;
  *out = NeverReturnedPayload{};
  out->number = p[0];
  out->again = (p[1] & kNeverReturnedAgain) != 0;
  out->ceiling_s = static_cast<std::uint16_t>(p[2] | (p[3] << 8));
  out->wakes = get32(p + 4);
  out->at_epoch = get32(p + 8);
  for (std::size_t i = 0; i + 1 < kNeverReturnedCallBytes; ++i) {
    const char c = static_cast<char>(p[16 + i]);
    const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    if (c == 0) break;
    out->call[i] = letter ? c : '?';
  }
  return true;
}

std::size_t describeNeverReturned(std::uint8_t number, char* out, std::size_t cap) {
  const char* name = uplink::callName(number);
  const unsigned ceiling_s = static_cast<unsigned>(uplink::callCeilingMs(number) / 1000u);
  if (isIdentifier(name)) return clause(name, ceiling_s, out, cap);
  char digits[12];
  std::snprintf(digits, sizeof digits, "%u", static_cast<unsigned>(number));
  return clause(digits, ceiling_s, out, cap);
}

void describeNeverReturned(const NeverReturnedPayload& p, char* first, std::size_t first_cap,
                           char* second, std::size_t second_cap) {
  if (first != nullptr && first_cap != 0) {
    char what[80];
    if (p.call[0] != 0) {
      (void)clause(p.call, p.ceiling_s, what, sizeof what);
    } else {
      char digits[12];
      std::snprintf(digits, sizeof digits, "%u", static_cast<unsigned>(p.number));
      (void)clause(digits, p.ceiling_s, what, sizeof what);
    }
    std::snprintf(first, first_cap, "the wake before wake %lu was ended in a modem call: %s",
                  static_cast<unsigned long>(p.wakes), what);
  }
  if (second != nullptr && second_cap != 0) {
    std::snprintf(second, second_cap, "ended by the second task, by a restart; %s",
                  p.again ? "the second in a row, so the modem is not started in this boot"
                          : "counted as a failure of the uplink");
  }
}

}  // namespace cycle
}  // namespace core
