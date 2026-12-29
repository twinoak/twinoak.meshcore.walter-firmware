// The modem library's side of the one door, on the host (task p24-01).
//
// On a board every call into `walter-modem` goes through components/modem's door, which asks
// core/uplink/modem_calls.h before the call and tells it afterwards how the call ended. The host
// tests' modem (sim/fake_modem.h) and its sockets (sim/fake_tls_socket.h) go through **the same
// two methods of the same class**, here - so *after a call that was not answered, no call reaches
// the library* is a thing a test can hold, about the code the board runs.
//
// The script is the one the task asks for: **leave one chosen call unanswered**, by the door's
// own name for it (the library's function: `socketDial`, `getSIMState`, ...). A call left
// unanswered costs the library's whole command time-out and overruns whatever deadline the caller
// had, exactly as the library's blocking call does. `refused` is the other case - the modem
// answered, and the answer was an error - which must **not** end the asking.
//
// `reached` is every call that got as far as the library, in order, and
// `reached_after_unanswered` counts those that did so after one was left unanswered: the rule is
// that this stays 0, and it is counted here rather than asked of the rule so that the rule is not
// the witness of itself. A test with no rule on its bench (`calls == nullptr`, which is every
// bench written before this task) sees it rise, which is what v0.1.17 did.
#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "core/uplink/modem_calls.h"
#include "fakes/fake_clock.h"

namespace sim {

// The library's own time-out for a command, as sdkconfig.defaults leaves it
// (CONFIG_WALTER_MODEM_CMD_TIMEOUT_MS).
constexpr std::uint32_t kLibraryCommandTimeoutMs = 30000;

class ModemLibrary {
 public:
  explicit ModemLibrary(fakes::FakeClock& clock) : clock_(clock) {}

  // -- the script ----------------------------------------------------------------------------
  // The rule of this boot. A bench that walks more than one boot hands over each boot's own
  // (`booted()`); nullptr is a bench with no rule at all.
  core::uplink::ModemCalls* calls = nullptr;
  // The call the modem leaves unanswered, and how many of them it answers first.
  const char* unanswered = nullptr;
  int unanswered_after = 0;
  // The take-down itself is left unanswered: it is `setOpState`, as bringing the radio up is,
  // and a test has to be able to choose the one on the way into the sleep.
  bool take_down_unanswered = false;
  // The call the modem answers with an error.
  const char* refused = nullptr;
  std::uint32_t command_timeout_ms = kLibraryCommandTimeoutMs;

  // -- what happened -------------------------------------------------------------------------
  std::vector<std::string> reached;   // every call that reached the library, in order
  int left_unanswered = 0;            // calls the modem left unanswered, over the world's life
  int reached_after_unanswered = 0;   // calls that reached the library in a boot after one of those
  int not_asked = 0;                  // calls the rule kept from the library

  // A boot: the library's state is RAM. `rule` is this boot's (nullptr for none).
  void booted(core::uplink::ModemCalls* rule) {
    calls = rule;
    unanswered_in_this_boot_ = false;
  }

  bool has(const char* name) const {
    for (const std::string& r : reached) {
      if (r == name) return true;
    }
    return false;
  }
  int count(const char* name) const {
    int n = 0;
    for (const std::string& r : reached) n += r == name ? 1 : 0;
    return n;
  }

  // One call, for as long as the object lives: the constructor is the door's `begin` (and the
  // whole of a call that is left unanswered), the destructor its `end`.
  class Call {
   public:
    // `library` nullptr is a socket or a modem with no library behind it: the call goes on and
    // nothing is counted. `take_down` marks the one `setOpState` on the way into a sleep.
    Call(ModemLibrary* library, const char* name, bool take_down = false) : lib_(library) {
      if (lib_ == nullptr) {
        in_hand_ = true;
        return;
      }
      if (lib_->calls != nullptr && !lib_->calls->begin(name)) {
        ++lib_->not_asked;
        end_ = core::uplink::CallEnd::kNotAsked;
        return;
      }
      lib_->reached.push_back(name);
      if (lib_->unanswered_in_this_boot_) ++lib_->reached_after_unanswered;
      bool leave = take_down && lib_->take_down_unanswered;
      if (!take_down && lib_->unanswered != nullptr && std::strcmp(name, lib_->unanswered) == 0) {
        leave = lib_->unanswered_after-- <= 0;
      }
      if (leave) {
        leaveUnanswered();
        return;
      }
      if (lib_->refused != nullptr && std::strcmp(name, lib_->refused) == 0) {
        end_ = core::uplink::CallEnd::kRefused;
        if (lib_->calls != nullptr) (void)lib_->calls->end(false, false);
        return;
      }
      in_hand_ = true;
    }
    ~Call() {
      // Answered, as far as the rule is concerned: whether the answer was the hoped-for one is the
      // caller's business and changes nothing here.
      if (in_hand_ && lib_ != nullptr && lib_->calls != nullptr) {
        (void)lib_->calls->end(true, false);
      }
    }
    Call(const Call&) = delete;
    Call& operator=(const Call&) = delete;

    // Whether the modem is going to answer this call: false when it was not asked, was left
    // unanswered (the time-out has been spent already) or was refused.
    bool goesOn() const { return in_hand_; }
    core::uplink::CallEnd end() const { return end_; }
    bool unanswered() const {
      return end_ == core::uplink::CallEnd::kNotAnswered ||
             end_ == core::uplink::CallEnd::kNotAsked;
    }

    // The call was begun and the modem then said nothing after all: a script of the socket's own
    // (`receive_hangs_ms`) that has spent the time itself.
    void wasLeftUnanswered() {
      if (!in_hand_ || lib_ == nullptr) return;
      in_hand_ = false;
      note();
    }

   private:
    void leaveUnanswered() {
      // The library's whole time-out, whatever deadline the caller had: its blocking call cannot
      // be cut short (components/modem/include/modem/walter_uplink.h, *the deadlines, honestly*).
      lib_->clock_.delayMs(lib_->command_timeout_ms);
      note();
    }
    void note() {
      ++lib_->left_unanswered;
      lib_->unanswered_in_this_boot_ = true;
      end_ = core::uplink::CallEnd::kNotAnswered;
      if (lib_->calls != nullptr) (void)lib_->calls->end(false, true);
    }

    ModemLibrary* lib_;
    bool in_hand_ = false;
    core::uplink::CallEnd end_ = core::uplink::CallEnd::kAnswered;
  };

 private:
  fakes::FakeClock& clock_;
  bool unanswered_in_this_boot_ = false;
};

}  // namespace sim
