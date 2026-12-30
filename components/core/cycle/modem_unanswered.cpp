#include "core/cycle/modem_unanswered.h"

#include <cstdio>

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

}  // namespace

void encodeUnanswered(const uplink::Unanswered& what, bool woke_from_sleep, std::uint32_t wakes,
                      std::uint32_t at_epoch, std::uint8_t out[kUnansweredPayloadBytes]) {
  for (std::size_t i = 0; i < kUnansweredPayloadBytes; ++i) out[i] = 0;
  out[0] = static_cast<std::uint8_t>((what.line_pulsed ? kUnansweredLinePulsed : 0) |
                                     (woke_from_sleep ? kUnansweredWokeFromSleep : 0) |
                                     (what.on_purpose ? kUnansweredOnPurpose : 0));
  const std::uint32_t at_s = what.at_ms / 1000u;
  const std::uint16_t capped = at_s > 0xFFFFu ? static_cast<std::uint16_t>(0xFFFFu)
                                              : static_cast<std::uint16_t>(at_s);
  out[2] = static_cast<std::uint8_t>(capped);
  out[3] = static_cast<std::uint8_t>(capped >> 8);
  put32(out + 4, what.took_ms);
  put32(out + 8, wakes);
  put32(out + 12, at_epoch);
  const char* name = what.call != nullptr ? what.call : "";
  for (std::size_t i = 0; i + 1 < kUnansweredCallBytes && name[i] != 0; ++i) {
    out[16 + i] = static_cast<std::uint8_t>(name[i]);
  }
}

bool decodeUnanswered(const update::Entry& entry, UnansweredPayload* out) {
  if (out == nullptr || entry.kind != update::kind::kModemUnanswered) return false;
  if (entry.size != kUnansweredPayloadBytes) return false;
  const std::uint8_t* p = entry.payload;
  *out = UnansweredPayload{};
  out->line_pulsed = (p[0] & kUnansweredLinePulsed) != 0;
  out->woke_from_sleep = (p[0] & kUnansweredWokeFromSleep) != 0;
  out->on_purpose = (p[0] & kUnansweredOnPurpose) != 0;
  out->at_s = static_cast<std::uint16_t>(p[2] | (p[3] << 8));
  out->took_ms = get32(p + 4);
  out->wakes = get32(p + 8);
  out->at_epoch = get32(p + 12);
  for (std::size_t i = 0; i + 1 < kUnansweredCallBytes; ++i) {
    const char c = static_cast<char>(p[16 + i]);
    // A name is the library's identifier; anything else in flash is not one and is not printed.
    const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    if (c == 0) break;
    out->call[i] = letter ? c : '?';
  }
  return true;
}

std::size_t describeNow(const uplink::Unanswered& what, char* out, std::size_t cap) {
  if (out == nullptr || cap == 0) return 0;
  out[0] = 0;
  if (!what.happened) return 0;
  const int n = std::snprintf(
      out, cap, "the modem did not answer `%s` (out for %lu ms, back %lu s into this boot)",
      what.call, static_cast<unsigned long>(what.took_ms),
      static_cast<unsigned long>(what.at_ms / 1000u));
  if (n <= 0) return 0;
  return static_cast<std::size_t>(n) < cap ? static_cast<std::size_t>(n) : cap - 1;
}

void describeUnanswered(const UnansweredPayload& p, char* first, std::size_t first_cap,
                        char* second, std::size_t second_cap) {
  if (first != nullptr && first_cap != 0) {
    // A call the bench left unanswered says so, in the same sentence: it is how such a wake is
    // told from a real one for ever after.
    std::snprintf(first, first_cap, "wake %lu: the modem did not answer `%s`%s",
                  static_cast<unsigned long>(p.wakes), p.call[0] != 0 ? p.call : "?",
                  p.on_purpose ? " - on purpose, by `stall unanswered`" : "");
  }
  if (second != nullptr && second_cap != 0) {
    std::snprintf(second, second_cap,
                  "out for %lu ms, back %u s into the boot; %s; not asked again that boot",
                  static_cast<unsigned long>(p.took_ms), static_cast<unsigned>(p.at_s),
                  p.line_pulsed ? "the modem was reset by its line"
                                : "its reset line would not take the pulse");
  }
}

}  // namespace cycle
}  // namespace core
