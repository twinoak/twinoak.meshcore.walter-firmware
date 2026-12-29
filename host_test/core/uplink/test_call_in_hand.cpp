// The modem call in hand and its ceiling (task p24-02, core/uplink/call_in_hand.h).
//
// The second task ends a wake whose modem call has outlasted *the library's time-out for each
// command the call can send, and fifteen seconds*, and the boot after turns one byte back into
// the call's name. Both come out of one table, and what holds the table to the code is here:
//
//   * **every name the door is handed is in it** - read out of components/modem's own sources,
//     so a call added there without a row fails this test and not a unit on a mast;
//   * the numbers do not move, because five boots of them are kept in retained memory;
//   * the ceilings are the arithmetic the header gives.
#include <doctest.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>

#include "core/uplink/call_in_hand.h"

using core::uplink::callCeilingMs;
using core::uplink::callName;
using core::uplink::callNumber;
using core::uplink::callTable;
using core::uplink::CallRow;

namespace {

// Every string literal that is the first argument of the door's `ask(` or `askWithout(` in a
// file: the door's own names for the calls it makes (components/modem/include/modem/walter_door.h).
void namesIn(const std::filesystem::path& file, std::set<std::string>* out) {
  std::ifstream in(file);
  REQUIRE_MESSAGE(in.good(), "cannot read " << file.string());
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  for (const char* door : {"ask(", "askWithout("}) {
    const std::size_t length = std::strlen(door);
    for (std::size_t at = text.find(door); at != std::string::npos;
         at = text.find(door, at + 1)) {
      // `ask(` is also the end of other words: the door's are called on an object.
      if (at == 0 || (text[at - 1] != '.' && text[at - 1] != '>')) continue;
      std::size_t open = at + length;
      while (open < text.size() && (text[open] == ' ' || text[open] == '\n' || text[open] == '\r')) {
        ++open;
      }
      if (open >= text.size() || text[open] != '"') continue;
      const std::size_t close = text.find('"', open + 1);
      REQUIRE(close != std::string::npos);
      out->insert(text.substr(open + 1, close - open - 1));
    }
  }
}

}  // namespace

TEST_CASE("the call table: every name the door is handed has a row, and every row is a name the door uses") {
  std::set<std::string> used;
  const std::filesystem::path modem = std::filesystem::path(TWINOAK_REPO_ROOT) / "components/modem";
  std::size_t files = 0;
  for (const auto& entry : std::filesystem::directory_iterator(modem)) {
    if (!entry.is_regular_file() || entry.path().extension() != ".cpp") continue;
    ++files;
    namesIn(entry.path(), &used);
  }
  CHECK(files >= 2);
  // The door is used a great deal: a reading that found three names found the wrong thing.
  CHECK(used.size() >= 25);
  for (const std::string& name : used) {
    CAPTURE(name);
    CHECK(callNumber(name.c_str()) != core::uplink::kCallUnnamed);
  }
  std::size_t count = 0;
  const CallRow* rows = callTable(&count);
  CHECK(count == used.size());
  for (std::size_t i = 0; i < count; ++i) {
    CAPTURE(rows[i].name);
    CHECK(used.count(rows[i].name) == 1);
  }
}

TEST_CASE("the call table: a number is a place, the places do not move, and a name comes back from its number") {
  std::size_t count = 0;
  const CallRow* rows = callTable(&count);
  REQUIRE(count >= 31);
  for (std::size_t i = 0; i < count; ++i) {
    CAPTURE(rows[i].name);
    const std::uint8_t number = callNumber(rows[i].name);
    CHECK(number == i + 1);
    CHECK(std::string(callName(number)) == rows[i].name);
    // No name twice: the first of two would be the only one ever told.
    for (std::size_t j = 0; j < i; ++j) CHECK(std::string(rows[j].name) != rows[i].name);
    // A journal entry keeps the name in 24 bytes with its 0.
    CHECK(std::strlen(rows[i].name) < 24);
  }
  // Pinned: these are in retained memory for five boots, and in nobody's head.
  CHECK(callNumber("begin") == 1);
  CHECK(callNumber("setOpState") == 4);
  CHECK(callNumber("getNetworkRegState") == 15);
  CHECK(callNumber("socketDial") == 28);
  CHECK(callNumber("socketClose") == 31);
  // What is not a call.
  CHECK(std::string(callName(core::uplink::kCallNone)) == "");
  CHECK(callNumber("notACallOfTheLibrary") == core::uplink::kCallUnnamed);
  CHECK(callNumber(nullptr) == core::uplink::kCallUnnamed);
  CHECK(std::string(callName(core::uplink::kCallUnnamed)) == "a call this firmware has no name for");
  CHECK(std::string(callName(200)) == "a call this firmware has no name for");
}

TEST_CASE("the call table: a ceiling is the library's time-out for each command the call can send, and fifteen seconds") {
  CHECK(core::uplink::kLibraryCommandMs == 30000);
  CHECK(core::uplink::kLibraryCommandAttempts == 1);
  CHECK(core::uplink::kCallMarginMs == 15000);
  std::size_t count = 0;
  const CallRow* rows = callTable(&count);
  std::uint32_t longest = 0;
  for (std::size_t i = 0; i < count; ++i) {
    CAPTURE(rows[i].name);
    const std::uint32_t ceiling = callCeilingMs(static_cast<std::uint8_t>(i + 1));
    CHECK(ceiling == rows[i].commands * 30000u + 15000u);
    if (ceiling > longest) longest = ceiling;
  }
  // As read in the library at 1.5.0.
  CHECK(callCeilingMs(callNumber("begin")) == 105000);
  CHECK(callCeilingMs(callNumber("reset")) == 45000);
  CHECK(callCeilingMs(callNumber("setOpState")) == 45000);
  CHECK(callCeilingMs(callNumber("getNetworkRegState")) == 45000);
  CHECK(callCeilingMs(callNumber("setNetworkEventHandler")) == 15000);
  // A call with no row is given the longest there is: never ended sooner than a named one.
  CHECK(callCeilingMs(core::uplink::kCallUnnamed) == longest);
  CHECK(longest == 105000);
  // And every ceiling is far inside the bound on a wake, so a call is ended by its own.
  CHECK(longest < 5u * 60 * 1000);
}
