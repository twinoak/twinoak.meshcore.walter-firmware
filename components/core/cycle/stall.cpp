#include "core/cycle/stall.h"

namespace core {
namespace cycle {

const char* name(StallKind kind) {
  switch (kind) {
    case StallKind::kNone: return "off";
    case StallKind::kModem: return "modem";
    case StallKind::kMain: return "main";
    case StallKind::kAll: return "all";
  }
  return "off";
}

const char* line(StallKind kind) {
  switch (kind) {
    case StallKind::kNone: return "";
    case StallKind::kModem: return "stall modem";
    case StallKind::kMain: return "stall main";
    case StallKind::kAll: return "stall all";
  }
  return "";
}

const char* does(StallKind kind) {
  switch (kind) {
    case StallKind::kNone: return "nothing: no stall is armed";
    case StallKind::kModem: return "its first modem call does not return";
    case StallKind::kMain: return "its main task blocks at step 5, outside any modem call";
    case StallKind::kAll: return "its main task blocks at step 5 and the second task is stood down";
  }
  return "nothing: no stall is armed";
}

const char* endedBy(StallKind kind) {
  switch (kind) {
    case StallKind::kNone: return "nothing";
    case StallKind::kModem: return "the second task, at that call's ceiling";
    case StallKind::kMain: return "the second task, at the wake's bound";
    case StallKind::kAll: return "the chip's watchdog, a minute after the wake's bound";
  }
  return "nothing";
}

Stall::Stall(WakeProgress& progress, WakeGuard& guard, const WakeReason& reason,
             interfaces::Sleeper& port, interfaces::Clock& clock)
    : progress_(progress), guard_(guard), reason_(reason), port_(port), clock_(clock) {}

StallKind Stall::armed() const {
  const std::uint8_t kind = progress_.stallArmed();
  return kind <= static_cast<std::uint8_t>(StallKind::kAll) ? static_cast<StallKind>(kind)
                                                             : StallKind::kNone;
}

bool Stall::armAtTheConsole(StallKind kind) {
  return progress_.armStall(static_cast<std::uint8_t>(kind));
}

bool Stall::wouldStallNow() const {
  // The boot's own finding first: a boot that found a host is a person's for as long as it
  // lasts, whatever the cable does afterwards (main/main.cpp runs no wake of its own in one).
  if (!reason_.begun() || reason_.info().usb_host) return false;
  if (guard_.staying()) return false;
  return !port_.usbHost();
}

void Stall::atStep(std::uint8_t step) {
  if (step != kStallStep) return;
  const StallKind kind = armed();
  if (kind != StallKind::kMain && kind != StallKind::kAll) return;
  if (!wouldStallNow()) return;
  // Taken off and written down, in one write, before anything stalls.
  progress_.stalledBy(line(kind));
  if (kind == StallKind::kAll) guard_.standTheSecondAskerDown();
  block();
}

void Stall::aCallBegins() {
  if (armed() != StallKind::kModem) return;
  if (!wouldStallNow()) return;
  progress_.stalledBy(line(StallKind::kModem));
  block();
}

void Stall::block() {
  for (;;) clock_.delayMs(1000);
}

}  // namespace cycle
}  // namespace core
