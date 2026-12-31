#include "core/cycle/modem_put_down.h"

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

void encodePutDown(const PutDownPayload& payload, std::uint8_t out[kPutDownPayloadBytes]) {
  for (std::size_t i = 0; i < kPutDownPayloadBytes; ++i) out[i] = 0;
  out[0] = static_cast<std::uint8_t>(payload.how);
  out[1] = payload.call;
  out[2] = static_cast<std::uint8_t>(payload.took_s);
  out[3] = static_cast<std::uint8_t>(payload.took_s >> 8);
  put32(out + 4, payload.wakes);
  put32(out + 8, payload.owed_s);
  put32(out + 12, payload.slept_s);
}

bool decodePutDown(const update::Entry& entry, PutDownPayload* out) {
  if (out == nullptr || entry.kind != update::kind::kModemPutDown) return false;
  if (entry.size != kPutDownPayloadBytes) return false;
  const std::uint8_t* p = entry.payload;
  if (p[0] == 0 || p[0] > static_cast<std::uint8_t>(PutDownHow::kLost)) return false;
  *out = PutDownPayload{};
  out->how = static_cast<PutDownHow>(p[0]);
  out->call = p[1];
  out->took_s = static_cast<std::uint16_t>(p[2] | (p[3] << 8));
  out->wakes = get32(p + 4);
  out->owed_s = get32(p + 8);
  out->slept_s = get32(p + 12);
  return true;
}

void describePutDown(const PutDownPayload& p, char* first, std::size_t first_cap, char* second,
                     std::size_t second_cap) {
  const unsigned long wakes = static_cast<unsigned long>(p.wakes);
  const unsigned long slept = static_cast<unsigned long>(p.slept_s);
  const unsigned long owed = static_cast<unsigned long>(p.owed_s);
  const unsigned took = static_cast<unsigned>(p.took_s);
  if (p.how == PutDownHow::kLost) {
    if (first != nullptr && first_cap != 0) {
      std::snprintf(first, first_cap,
                    "wake %lu: the boot before it was to put the modem down by a call and did not "
                    "reach its sleep",
                    wakes);
    }
    if (second != nullptr && second_cap != 0) {
      std::snprintf(second, second_cap,
                    "one such boot for one wake: this wake takes no restart for its modem");
    }
    return;
  }
  if (first != nullptr && first_cap != 0) {
    std::snprintf(first, first_cap,
                  "wake %lu: its modem had been reset by its line; one boot more to put it down "
                  "by a call",
                  wakes);
  }
  if (second == nullptr || second_cap == 0) return;
  if (p.how == PutDownHow::kAsked) {
    std::snprintf(second, second_cap,
                  "the library started and the take-down asked, in %u s; then asleep for the "
                  "%lu s left of %lu",
                  took, slept, owed);
  } else {
    std::snprintf(second, second_cap,
                  "`%s` was not answered: the line once more, and no second restart; %u s, then "
                  "asleep for the %lu s left of %lu",
                  uplink::callName(p.call), took, slept, owed);
  }
}

// -- left awake, and remembered (task p26-03) ------------------------------------------------------

void encodeLeftAwake(const LeftAwakePayload& payload, std::uint8_t out[kLeftAwakePayloadBytes]) {
  for (std::size_t i = 0; i < kLeftAwakePayloadBytes; ++i) out[i] = 0;
  out[0] = static_cast<std::uint8_t>(payload.what);
  out[1] = static_cast<std::uint8_t>(payload.way);
  out[2] = payload.call;
  put32(out + 4, payload.wakes);
}

bool decodeLeftAwake(const update::Entry& entry, LeftAwakePayload* out) {
  if (out == nullptr || entry.kind != update::kind::kModemLeftAwake) return false;
  if (entry.size != kLeftAwakePayloadBytes) return false;
  const std::uint8_t* p = entry.payload;
  *out = LeftAwakePayload{};
  out->what = static_cast<LeftAwake>(p[0]);
  out->way = static_cast<uplink::WayDown>(p[1]);
  out->call = p[2];
  out->wakes = get32(p + 4);
  return true;
}

void describeLeftAwake(const LeftAwakePayload& p, char* first, std::size_t first_cap,
                       char* second, std::size_t second_cap) {
  const unsigned long wakes = static_cast<unsigned long>(p.wakes);
  const bool has_first = first != nullptr && first_cap != 0;
  const bool has_second = second != nullptr && second_cap != 0;
  if (p.what == LeftAwake::kDown) {
    if (has_first) {
      std::snprintf(first, first_cap,
                    "wake %lu: the modem that was left awake by its reset line is down: the "
                    "take-down was answered",
                    wakes);
    }
    if (!has_second) return;
    if (p.way == uplink::WayDown::kStartAndAsk) {
      std::snprintf(second, second_cap,
                    "its library was started for that alone: nothing else of this boot used "
                    "the modem; nothing is remembered of it now");
    } else {
      std::snprintf(second, second_cap,
                    "asked as every wake that used the modem asks; nothing is remembered of it "
                    "now");
    }
    return;
  }
  if (has_first) {
    std::snprintf(first, first_cap,
                  "wake %lu: the modem is awake through this sleep: reset by its line and not "
                  "put down by a call",
                  wakes);
  }
  if (!has_second) return;
  if (p.way == uplink::WayDown::kByLine) {
    std::snprintf(second, second_cap,
                  "it must not be asked in this boot; remembered: the next sleep starts its "
                  "library and asks, whatever kept the wake from the modem");
  } else {
    std::snprintf(second, second_cap,
                  "`%s` was not answered and there is no restart to take; remembered: the next "
                  "sleep starts its library and asks, whatever kept the wake from the modem",
                  uplink::callName(p.call));
  }
}

}  // namespace cycle
}  // namespace core
