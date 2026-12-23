// The radio's base by a person's command on meshmaster.dk (task p20-03; `tasks/phase-20/
// CONTRACT.md` §3; spec/SYSTEM.md S-5a, amended 2026-12-22).
//
// S-5a has said since 20 October that a radio which has never had our base gets it from a
// person's command and from nothing else, and that the command is typed on this unit's console.
// It gains a second way here - one job, `twinoak.fw.provision` - and the whole of what makes that
// safe is that the five conditions below are **this unit's own**, asked of what it finds:
//
//   golden    this unit holds no golden image for the slot (and the debug port is not opened at
//             all where it does: a radio in service is never touched by this job)
//   answers   nothing answered a HELLO in this wake (the same: no port)
//   closed    the access port read open at attach - a closed radio is the cable's
//   held      the chip does not hold this base already
//   radio     the name a person typed is this chip's device id
//
// Nothing the server says decides anything. The payload's `radio` is only a name, and the door
// compares it with FICR itself; the sequence is the console's own object, with the console's own
// checks in front of it.
#include <doctest.h>

#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "agent/agent_bench.h"
#include "core/image/base.h"
#include "core/nrf52/provision_grant.h"
#include "core/provision/provision.h"
#include "fixtures/manifest_files.h"

using bench::AgentBench;
using bench::BaseFile;
using bench::Candidate;
using core::image::Which;
namespace prov = core::provision;

namespace {

// The simulated chip's DEVICEID as S-5a writes it, and one that is not it.
constexpr const char* kDeviceId = "0BADF00DDEADBEEF";
constexpr const char* kDeviceIdLower = "0badf00ddeadbeef";
constexpr const char* kOtherDeviceId = "0BADF00DDEADBEEE";

// Every line of `tasks/phase-20/CONTRACT.md` that begins a JSON object. The same reader
// test_a_base_by_an_offer.cpp has; the file is byte for byte the same in meshmaster.dk
// (`tasks/phase-4.68/CONTRACT.md`), so a byte that drifts in either end's copy fails here.
std::vector<std::string> contractLines() {
  const std::string path = std::string(TWINOAK_REPO_ROOT) + "/tasks/phase-20/CONTRACT.md";
  std::ifstream in(path, std::ios::binary);
  REQUIRE_MESSAGE(in.good(), "cannot read " << path);
  std::vector<std::string> lines;
  std::string line;
  while (std::getline(in, line)) {
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
    if (line.rfind("{\"", 0) == 0) lines.push_back(line);
  }
  return lines;
}

std::string aheadFixture(const char* name) {
  const std::string path =
      std::string(TWINOAK_REPO_ROOT) + "/host_test/fixtures/contracts-ahead/" + name + ".json";
  std::ifstream in(path, std::ios::binary);
  REQUIRE_MESSAGE(in.good(), "cannot read " << path);
  std::ostringstream out;
  out << in.rdbuf();
  std::string text = out.str();
  while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
  return text;
}

// A payload of §3's shape: the slot, the base, and - for a provision - the radio a person named.
std::string provisionPayload(const std::string& base_sha, const char* radio = nullptr, int slot = 0) {
  std::string out = "{\"slot\":" + std::to_string(slot) + ",\"baseSha256\":\"" + base_sha + "\"";
  if (radio != nullptr) out += std::string(",\"radio\":\"") + radio + "\"";
  return out + "}";
}

// A unit whose radio has never had our base: the base in the store, the chip as RAK ships it, no
// golden image, nothing answering on the link. `improved` and `locked` are the chip's two axes.
struct FactoryUnit {
  AgentBench bench;
  BaseFile base{"base-small"};

  explicit FactoryUnit(bool improved = true, bool locked = false, std::uint32_t variant = 0) {
    REQUIRE(bench.world.images.putBase(bench::Slot{0}, base) == bench::StoreError::kNone);
    bench.world.chip->factory(improved, locked, /*allow=*/true, variant);
    bench.modemWorks();
  }

  std::string sha() const { return bench::sha256Hex(base.file); }
  sim::Nrf52Chip& chip() { return bench.world.chip->chip; }

  // One wake with this job queued, and the result the server took.
  std::string runJob(long long id, const std::string& payload) {
    bench.server().queue(bench::ownJob(id, agent::kProvisionType, payload).json());
    (void)bench.oneWake();
    const std::string result = bench.lastResult(id);
    REQUIRE_FALSE(result.empty());
    return result;
  }
  std::string runData(long long id, const std::string& payload) {
    return bench::objectOf(runJob(id, payload), "data");
  }

  void checkNothingWritten() {
    CHECK(chip().counters().writes == 0);
    CHECK(chip().counters().erases == 0);
    CHECK(chip().counters().uicr_writes == 0);
    CHECK(chip().counters().erase_alls == 0);
    CHECK(chip().counters().tripwire == 0);
  }
};

// The base's words, as the file in the store gives them, held against the chip
// (host_test/core/provision/provision_bench.h's own checkChipHoldsBase, over this bench's chip).
void checkChipHoldsBase(AgentBench& bench) {
  core::image::StoredImage file;
  REQUIRE(bench.world.images.store.open(Which::kBase, bench::Slot{0}, &file) == bench::StoreError::kNone);
  core::image::BaseReader reader;
  const core::flasher::BoardProfile& profile = bench.world.chip->profile;
  const core::image::BaseResult judged = reader.read(file, profile.app.begin, profile.app.end);
  REQUIRE(judged.ok());
  core::image::BaseWords words;
  words.begin(file, judged.runs);
  std::uint64_t address = 0;
  std::uint32_t word = 0;
  unsigned compared = 0;
  unsigned wrong = 0;
  while (words.take(&address, &word)) {
    const std::uint32_t at = static_cast<std::uint32_t>(address);
    const std::uint32_t have = at >= core::image::kUicrFirst ? bench.world.chip->chip.uicrWord(at)
                                                             : bench.world.chip->chip.flashWord(at);
    if (have != word) ++wrong;
    ++compared;
  }
  CHECK(!words.failed());
  CHECK(compared > 0);
  CHECK(wrong == 0);
}

}  // namespace

// ----------------------------------------------------------------- the contract, byte for byte

TEST_CASE("the three fixtures of this task are the contract's own lines") {
  const std::vector<std::string> lines = contractLines();
  REQUIRE(lines.size() == 5);  // §1 and §2 are task 02's; these are §3's three
  CHECK(aheadFixture("FirmwareProvisionPayload") == lines[2]);
  CHECK(aheadFixture("FirmwareProvisionPayloadCheck") == lines[3]);
  CHECK(aheadFixture("FirmwareProvisionResult") == lines[4]);
  // A check is the provision's payload **with `radio` left out** and nothing else moved: that is
  // the whole of the difference between reading a radio and erasing one.
  const std::string full = aheadFixture("FirmwareProvisionPayload");
  const std::string check = aheadFixture("FirmwareProvisionPayloadCheck");
  REQUIRE(full.size() > 1);
  REQUIRE(check.size() > 1);
  CHECK(bench::topKeys(check) == std::vector<std::string>{"slot", "baseSha256"});
  CHECK(bench::topKeys(full) == std::vector<std::string>{"slot", "baseSha256", "radio"});
  CHECK(full.rfind(check.substr(0, check.size() - 1), 0) == 0);
  CHECK(bench::member(full, "radio") == kDeviceId);
  // The result's shape, member for member and in order: a parser written against the fixture
  // meets every field of every outcome, which is what the fixture's own `reason` says.
  CHECK(bench::topKeys(aheadFixture("FirmwareProvisionResult")) ==
        std::vector<std::string>{"outcome", "slot", "deviceId", "variant", "port", "answers",
                                 "golden", "baseSha256", "holdsBase", "refusal", "reason", "step",
                                 "erased", "ms"});
  // And what this firmware writes is that shape: the fixture's own values through the writer.
  agent::ProvisionResult result;
  result.outcome = agent::ProvisionOutcome::kProvisioned;
  std::strcpy(result.device_id, kDeviceId);
  std::strcpy(result.variant, "AAF0");
  result.port = "open";
  std::strcpy(result.base_sha256, bench::member(aheadFixture("FirmwareProvisionResult"), "baseSha256").c_str());
  std::strcpy(result.reason, "every field of the shape, so a parser meets each");
  result.step = 7;
  result.erased = true;
  result.ms = 41250;
  char out[512] = {};
  const std::size_t n = agent::writeProvisionResult(result, out, sizeof out);
  REQUIRE(n != 0);
  CHECK(std::string(out, n) == aheadFixture("FirmwareProvisionResult"));
}

// ------------------------------------------------- the grant a job can make, and the one caller

TEST_CASE("the job's grant is a device id and can be nothing else: `locked` and `locked:<key16>` are not expressible") {
  // The maker takes no text at all - two words of FICR.DEVICEID - so there is no argument that
  // could say `locked`. What a *typed* line can say, this cannot: the two closed-port kinds of
  // S-5a's grammar are words, and `grantFromJobCommand` has nowhere to put a word.
  const core::nrf52::ProvisionGrant made = core::nrf52::grantFromJobCommand(0x0BADF00Du, 0xDEADBEEFu);
  CHECK(made.kind() == core::nrf52::GrantKind::kDeviceId);
  CHECK(made.deviceId(1) == 0x0BADF00Du);
  CHECK(made.deviceId(0) == 0xDEADBEEFu);
  // The reader of the sixteen digits, which is the only road from the payload to those two words,
  // refuses every other form of S-5a's grammar - so no payload spells a closed radio either.
  std::uint32_t high = 0, low = 0;
  CHECK(core::nrf52::deviceIdFromText(kDeviceId, &high, &low));
  CHECK(high == 0x0BADF00Du);
  CHECK(low == 0xDEADBEEFu);
  CHECK(core::nrf52::deviceIdFromText(kDeviceIdLower, &high, &low));  // read without regard to case
  CHECK(high == 0x0BADF00Du);
  CHECK_FALSE(core::nrf52::deviceIdFromText("locked", &high, &low));
  CHECK_FALSE(core::nrf52::deviceIdFromText("locked:7F3A9C02E1B44D9A", &high, &low));
  CHECK_FALSE(core::nrf52::deviceIdFromText("0BADF00DDEADBEE", &high, &low));   // fifteen
  CHECK_FALSE(core::nrf52::deviceIdFromText("0BADF00DDEADBEEFF", &high, &low)); // seventeen
  CHECK_FALSE(core::nrf52::deviceIdFromText("", &high, &low));
  // And the typed maker still makes all three, which is what holds the console's own command
  // where it was.
  CHECK(core::nrf52::grantFromTypedCommand("locked").kind() == core::nrf52::GrantKind::kLocked);
  CHECK(core::nrf52::grantFromTypedCommand("locked:7F3A9C02E1B44D9A").kind() ==
        core::nrf52::GrantKind::kLockedWithKey);
}

// ------------------------------------------------------------------ every status has a word

TEST_CASE("every prov::Status maps to one refusal word or to `failed`") {
  using agent::ProvisionRefusal;
  using agent::name;
  using agent::refusalFor;
  using agent::refusedRatherThanFailed;
  // The whole enumeration, by value: a status added to core/provision/ without a row in the
  // table fails to compile (the switch has no default), and one added here without a word fails
  // this test.
  for (unsigned i = 0; i <= static_cast<unsigned>(prov::Status::kLookFailed); ++i) {
    const prov::Status status = static_cast<prov::Status>(i);
    const ProvisionRefusal word = refusalFor(status);
    const bool refused = refusedRatherThanFailed(status);
    // Either it is a refusal with a word of the contract's, or it is a `failed` with none.
    const bool has_word = word != ProvisionRefusal::kNone;
    const bool consistent = status == prov::Status::kOk ? !has_word : (has_word == refused);
    CHECK_MESSAGE(consistent, "prov::Status " << i << " (" << prov::describe(status)
                                              << ") is neither a refusal with a word nor a failure");
    if (has_word) CHECK(std::strlen(name(word)) > 0);
  }
  // The rows the contract names one by one, so that a table rewritten in a hurry says so.
  CHECK(std::string(name(refusalFor(prov::Status::kNoBase))) == "no-base");
  CHECK(std::string(name(refusalFor(prov::Status::kBaseRefused))) == "base-refused");
  CHECK(std::string(name(refusalFor(prov::Status::kBaseUnreadable))) == "base-refused");
  CHECK(std::string(name(refusalFor(prov::Status::kUpdateRunning))) == "busy");
  CHECK(std::string(name(refusalFor(prov::Status::kSupervisorBusy))) == "busy");
  CHECK(std::string(name(refusalFor(prov::Status::kSlotBusy))) == "busy");
  CHECK(std::string(name(refusalFor(prov::Status::kKillAsserted))) == "busy");
  CHECK(std::string(name(refusalFor(prov::Status::kBatteryLow))) == "battery");
  CHECK(std::string(name(refusalFor(prov::Status::kBatteryFalling))) == "battery");
  CHECK(std::string(name(refusalFor(prov::Status::kSwd))) == "swd");
  CHECK(std::string(name(refusalFor(prov::Status::kPins))) == "swd");
  CHECK(std::string(name(refusalFor(prov::Status::kNotNrf52840))) == "not-nrf52840");
  CHECK(std::string(name(refusalFor(prov::Status::kVariantUnknown))) == "variant");
  CHECK(std::string(name(refusalFor(prov::Status::kWrongDevice))) == "radio");
  CHECK(std::string(name(refusalFor(prov::Status::kGrantMismatch))) == "closed");
  // ... and the ones that are a `failed`: the step did not end and the chip may be changed.
  CHECK_FALSE(refusedRatherThanFailed(prov::Status::kVariantUnknownErased));
  CHECK_FALSE(refusedRatherThanFailed(prov::Status::kEraseFailed));
  CHECK_FALSE(refusedRatherThanFailed(prov::Status::kWriteFailed));
  CHECK_FALSE(refusedRatherThanFailed(prov::Status::kVerifyMismatch));
  CHECK_FALSE(refusedRatherThanFailed(prov::Status::kLookFailed));
  // Every outcome and every refusal has a word, and `kNone` has none - a reader of the contract
  // meets exactly these.
  CHECK(std::string(name(agent::ProvisionOutcome::kChecked)) == "checked");
  CHECK(std::string(name(agent::ProvisionOutcome::kProvisioned)) == "provisioned");
  CHECK(std::string(name(agent::ProvisionOutcome::kHeld)) == "held");
  CHECK(std::string(name(agent::ProvisionOutcome::kRefused)) == "refused");
  CHECK(std::string(name(agent::ProvisionOutcome::kFailed)) == "failed");
  CHECK(std::string(name(ProvisionRefusal::kGolden)) == "golden");
  CHECK(std::string(name(ProvisionRefusal::kAnswers)) == "answers");
  CHECK(std::string(name(ProvisionRefusal::kClosed)) == "closed");
  CHECK(std::string(name(ProvisionRefusal::kHeld)) == "held");
  CHECK(std::string(name(ProvisionRefusal::kRadio)) == "radio");
  CHECK(std::string(name(ProvisionRefusal::kOtherBase)) == "other-base");
  CHECK(std::string(name(ProvisionRefusal::kNone)).empty());
}

// --------------------------------------------------------------------------------- the check

TEST_CASE("a check on a factory radio answers `checked` with the device id, the variant, port open and an empty refusal, and writes nothing") {
  FactoryUnit u;
  const std::string result = u.runJob(41, provisionPayload(u.sha()));
  CHECK(bench::member(result, "outcome") == "ok");
  const std::string data = bench::objectOf(result, "data");
  CHECK(bench::member(data, "outcome") == "checked");
  CHECK(bench::member(data, "slot") == "0");
  CHECK(bench::member(data, "deviceId") == kDeviceId);
  CHECK(bench::member(data, "variant") == "AAF0");
  CHECK(bench::member(data, "port") == "open");
  CHECK(bench::member(data, "answers") == "false");
  CHECK(bench::member(data, "golden") == "false");
  CHECK(bench::member(data, "baseSha256") == u.sha());
  CHECK(bench::member(data, "holdsBase") == "false");
  CHECK(bench::member(data, "refusal").empty());
  CHECK(bench::member(data, "reason") == "a provision would run on this radio now");
  CHECK(bench::member(data, "step") == "2");
  CHECK(bench::member(data, "erased") == "false");
  // **Nothing was written**: the chip's own counters, and the tripwire that fires on any of the
  // four forbidden operations whatever asked for it.
  u.checkNothingWritten();
  // The read-back pass did run, though - `holdsBase` is an answer and not a guess - so the debug
  // port was spoken to.
  CHECK(u.bench.walter->target.counters().transfers > 0);
  CHECK(u.bench.half().firmware.counters().provisions == 1);
  CHECK(u.bench.half().firmware.counters().provisioned == 0);
  // What this job costs the main task's stack, which is 3584 bytes on the board (rail R22): the
  // two shapes it keeps as locals, one `prov::Result` between the check and the run.
  MESSAGE("the job's locals: prov::Result " << sizeof(prov::Result) << " bytes (one, not two) + "
          << sizeof(agent::ProvisionResult) << " bytes of result shape");
}

// ------------------------------------------------------------------- the five conditions

TEST_CASE("golden: a slot this unit has installed is not touched at all, and the debug port is not opened") {
  AgentBench bench;
  const Candidate golden("update-golden");
  const BaseFile base("base-small");
  REQUIRE(bench.world.images.putBase(bench::Slot{0}, base) == bench::StoreError::kNone);
  REQUIRE(bench.world.images.put(Which::kGolden, bench::Slot{0}, golden) == bench::StoreError::kNone);
  bench.world.chip->installOnChip(golden);
  bench.world.chip->radioBoots();
  bench.modemWorks();

  bench.server().queue(bench::ownJob(42, agent::kProvisionType,
                                     provisionPayload(bench::sha256Hex(base.file), kDeviceId))
                           .json());
  (void)bench.oneWake();
  const std::string result = bench.lastResult(42);
  REQUIRE_FALSE(result.empty());
  CHECK(bench::member(result, "outcome") == "failed");
  const std::string data = bench::objectOf(result, "data");
  CHECK(bench::member(data, "outcome") == "refused");
  CHECK(bench::member(data, "refusal") == "golden");
  CHECK(bench::member(data, "golden") == "true");
  // **The debug port was never opened.** The radio is in service: not read, not named, not reset.
  CHECK(bench::member(data, "port") == "unread");
  CHECK(bench::member(data, "deviceId").empty());
  CHECK(bench::member(data, "variant").empty());
  CHECK(bench::member(data, "step") == "0");
  CHECK(bench.walter->target.counters().transfers == 0);
  CHECK(bench.world.chip->chip.counters().writes == 0);
  CHECK(bench.world.chip->chip.counters().erase_alls == 0);
}

TEST_CASE("answers: a radio that answers a HELLO is not touched at all, and the debug port is not opened") {
  AgentBench bench;
  const Candidate running("update-golden");
  const BaseFile base("base-small");
  REQUIRE(bench.world.images.putBase(bench::Slot{0}, base) == bench::StoreError::kNone);
  // An application on the chip and **nothing in the store**: `golden` holds, `answers` does not.
  // A radio with an identity that this unit has never installed - a radio swapped in by hand -
  // is exactly the case this condition exists for.
  bench.world.chip->installOnChip(running);
  bench.world.chip->radioBoots();
  bench.modemWorks();
  REQUIRE_FALSE(bench.world.images.read(Which::kGolden).present);

  bench.server().queue(bench::ownJob(43, agent::kProvisionType,
                                     provisionPayload(bench::sha256Hex(base.file), kDeviceId))
                           .json());
  (void)bench.oneWake();
  const std::string data = bench::objectOf(bench.lastResult(43), "data");
  CHECK(bench::member(data, "outcome") == "refused");
  CHECK(bench::member(data, "refusal") == "answers");
  CHECK(bench::member(data, "answers") == "true");
  CHECK(bench::member(data, "golden") == "false");
  CHECK(bench::member(data, "port") == "unread");
  CHECK(bench::member(data, "step") == "0");
  CHECK(bench.walter->target.counters().transfers == 0);
}

TEST_CASE("closed: a radio whose access port is closed is the cable's, and a job never carries `locked`") {
  FactoryUnit u(/*improved=*/true, /*locked=*/true);
  const std::string data = u.runData(44, provisionPayload(u.sha(), kDeviceId));
  CHECK(bench::member(data, "outcome") == "refused");
  CHECK(bench::member(data, "refusal") == "closed");
  CHECK(bench::member(data, "port") == "closed");
  // The chip was attached to - that is how the port's state is known - and nothing was read of
  // FICR, because FICR is behind the port that is closed.
  CHECK(bench::member(data, "deviceId").empty());
  CHECK(bench::member(data, "step") == "2");
  u.checkNothingWritten();
}

TEST_CASE("held: a chip that holds this base already is left exactly as it is") {
  FactoryUnit u;
  // First, the base onto the radio.
  const std::string first = u.runData(45, provisionPayload(u.sha(), kDeviceId));
  REQUIRE(bench::member(first, "outcome") == "provisioned");
  const unsigned erases = u.chip().counters().erase_alls;
  const unsigned writes = u.chip().counters().writes;
  REQUIRE(erases == 1);

  // Then the same job again: `held`, and not one byte more written. A job run twice erases once.
  const std::string again = u.runData(46, provisionPayload(u.sha(), kDeviceId));
  CHECK(bench::member(again, "outcome") == "held");
  CHECK(bench::member(again, "holdsBase") == "true");
  CHECK(bench::member(again, "refusal").empty());
  CHECK(bench::member(again, "deviceId") == kDeviceId);
  CHECK(bench::member(again, "erased") == "false");
  CHECK(u.chip().counters().erase_alls == erases);
  CHECK(u.chip().counters().writes == writes);
  CHECK(u.chip().counters().tripwire == 0);
  // `held` is an `ok` to the server: nothing is wrong with this unit or this radio.
  CHECK(bench::member(u.bench.lastResult(46), "outcome") == "ok");
  // And a check on the same chip says the word a provision would be refused with now.
  const std::string checked = u.runData(47, provisionPayload(u.sha()));
  CHECK(bench::member(checked, "outcome") == "checked");
  CHECK(bench::member(checked, "refusal") == "held");
  CHECK(bench::member(checked, "holdsBase") == "true");
}

TEST_CASE("radio: a name that is not this chip's device id is refused with nothing written") {
  FactoryUnit u;
  const std::string data = u.runData(48, provisionPayload(u.sha(), kOtherDeviceId));
  CHECK(bench::member(data, "outcome") == "refused");
  CHECK(bench::member(data, "refusal") == "radio");
  CHECK(bench::member(data, "deviceId") == kDeviceId);
  CHECK(bench::member(data, "reason").find("not this chip") != std::string::npos);
  CHECK(bench::member(data, "step") == "2");
  u.checkNothingWritten();
  // A name that is not sixteen hex digits at all - including the two words a typed line may use.
  for (const char* named : {"locked", "locked:7F3A9C02E1B44D9A", "0BADF00DDEADBEE", "nonsense"}) {
    FactoryUnit v;
    const std::string refused = v.runData(49, provisionPayload(v.sha(), named));
    CHECK(bench::member(refused, "outcome") == "refused");
    CHECK(bench::member(refused, "refusal") == "radio");
    v.checkNothingWritten();
  }
}

// --------------------------------------------------------------- the store's own three words

TEST_CASE("no-base and other-base: a job about a base this unit does not hold, refused before a port is opened") {
  SUBCASE("no base at all") {
    AgentBench bench;
    bench.world.chip->factory();
    bench.modemWorks();
    bench.server().queue(
        bench::ownJob(50, agent::kProvisionType,
                      provisionPayload(std::string(64, 'a'), kDeviceId))
            .json());
    (void)bench.oneWake();
    const std::string data = bench::objectOf(bench.lastResult(50), "data");
    CHECK(bench::member(data, "outcome") == "refused");
    CHECK(bench::member(data, "refusal") == "no-base");
    CHECK(bench::member(data, "baseSha256").empty());
    CHECK(bench::member(data, "port") == "unread");
    CHECK(bench.walter->target.counters().transfers == 0);
  }
  SUBCASE("another file than the job names") {
    FactoryUnit u;
    const std::string data = u.runData(51, provisionPayload(std::string(64, 'b'), kDeviceId));
    CHECK(bench::member(data, "outcome") == "refused");
    CHECK(bench::member(data, "refusal") == "other-base");
    // The base the unit *does* hold is named all the same, so the server can offer the right one.
    CHECK(bench::member(data, "baseSha256") == u.sha());
    CHECK(u.bench.walter->target.counters().transfers == 0);
  }
  SUBCASE("a baseSha256 that is not 64 hex digits") {
    FactoryUnit u;
    const std::string data = u.runData(52, provisionPayload("not-a-hash", kDeviceId));
    CHECK(bench::member(data, "outcome") == "refused");
    CHECK(bench::member(data, "refusal") == "other-base");
  }
}

// ----------------------------------------------------------------------------- a provision

TEST_CASE("a provision with the right device id ends `provisioned` with step 7 and the chip holding the base") {
  FactoryUnit u;
  const std::string result = u.runJob(53, provisionPayload(u.sha(), kDeviceId));
  CHECK(bench::member(result, "outcome") == "ok");
  const std::string data = bench::objectOf(result, "data");
  CHECK(bench::member(data, "outcome") == "provisioned");
  CHECK(bench::member(data, "deviceId") == kDeviceId);
  CHECK(bench::member(data, "variant") == "AAF0");
  CHECK(bench::member(data, "port") == "open");
  CHECK(bench::member(data, "holdsBase") == "true");
  CHECK(bench::member(data, "refusal").empty());
  CHECK(bench::member(data, "step") == "7");
  CHECK(bench::member(data, "erased") == "true");
  CHECK(bench::member(data, "baseSha256") == u.sha());
  CHECK(std::stoul(bench::member(data, "ms")) > 0);
  // The chip, word for word: the base as the store holds it.
  checkChipHoldsBase(u.bench);
  CHECK(u.chip().counters().erase_alls == 1);
  CHECK(u.chip().counters().tripwire == 0);
  CHECK(u.bench.half().firmware.counters().provisioned == 1);
  // The name read without regard to case, as S-5a says of the typed line.
  FactoryUnit lower;
  const std::string same = lower.runData(54, provisionPayload(lower.sha(), kDeviceIdLower));
  CHECK(bench::member(same, "outcome") == "provisioned");
}

TEST_CASE("a failure after the erase ends `failed` with erased: true and the step") {
  FactoryUnit u;
  // One word of the base that will not take its write: the verify of step 6 finds it, and the
  // radio is left erased - which is what `failed` means and why the cable finishes it.
  u.chip().stuck_addr = u.bench.world.chip->profile.bootloader_start + 8;
  u.chip().stuck_mask = 0x00000001;
  const std::string result = u.runJob(55, provisionPayload(u.sha(), kDeviceId));
  CHECK(bench::member(result, "outcome") == "failed");
  const std::string data = bench::objectOf(result, "data");
  CHECK(bench::member(data, "outcome") == "failed");
  CHECK(bench::member(data, "erased") == "true");
  // Step 5 (write) ended; step 6 (verify) did not.
  CHECK(bench::member(data, "step") == "5");
  CHECK(bench::member(data, "refusal").empty());
  CHECK(bench::member(data, "reason").find("differs") != std::string::npos);
  CHECK(u.chip().counters().erase_alls == 1);
}

// ------------------------------------------------------------------------------ the battery

TEST_CASE("the battery: no reading refuses nothing, a reading that is low or falling refuses") {
  // **No reading at all refuses nothing**, which is the only case a factory radio can be in: the
  // gauge is on the radio's I2C and is read over the link (spec/SYSTEM.md section 2), and a radio
  // running RUI3 answers no POWER_GET - so the provisions above all ran with no figure at all.
  // That is the same exception `rak update --first-install` has always had, and the sequence's
  // step 1 makes it (core/provision/provision.cpp, checkBattery).
  {
    FactoryUnit u;
    const std::string data = u.runData(59, provisionPayload(u.sha(), kDeviceId));
    CHECK(bench::member(data, "outcome") == "provisioned");
    CHECK(bench::member(data, "refusal").empty());
  }
  // **A reading that is low or falling refuses**, and the job's word for it is `battery`. The
  // sequence is the same object the job runs - the console's - and the one thing the job adds is
  // the word, so this drives the sequence with a source of the test's own and holds the mapping
  // against it. It is also the only way to get here: a radio that could report a reading answers
  // a HELLO, and `answers` refuses before any of this.
  {
    FactoryUnit u;
    for (bool falling : {false, true}) {
      bench::FakeBattery gauge;
      gauge.millivolts = falling ? 4000 : static_cast<std::uint16_t>(core::update::kBatteryMinMv - 1);
      gauge.trend_known = falling;
      gauge.mv_per_hour = falling ? core::update::kBatteryFallingMvPerHour : 0;
      prov::Provision own{u.bench.walter->board,  u.bench.walter->slots,
                          u.bench.walter->clock,  u.bench.walter->link,
                          &u.bench.world.images.store, &gauge,
                          &u.bench.walter->update, u.bench.walter->supervisor.get()};
      const prov::Result r = own.run(bench::Slot{0}, core::nrf52::grantFromJobCommand(0x0BADF00Du, 0xDEADBEEFu));
      CHECK(r.status == (falling ? prov::Status::kBatteryFalling : prov::Status::kBatteryLow));
      CHECK(std::string(agent::name(agent::refusalFor(r.status))) == "battery");
      CHECK(agent::refusedRatherThanFailed(r.status));
      CHECK_FALSE(r.attached);
    }
    u.checkNothingWritten();
  }
}

// ------------------------------------------------------------------ the unit's own record

TEST_CASE("a provision by job leaves the unit's own journal line: that a job asked, its id, the device id and how it ended") {
  FactoryUnit u;
  REQUIRE(bench::member(u.runData(56, provisionPayload(u.sha(), kDeviceId)), "outcome") ==
          "provisioned");
  // The newest agent entry of the journal, decoded: the product says it is about the radio's
  // base, the outcome byte carries a ProvisionOutcome, and `hash16`'s first eight bytes are the
  // chip's DEVICEID as the sixteen digits are written.
  core::update::Cursor c;
  core::update::Entry e;
  bool more = u.bench.walter->journal.first(&c, &e);
  agent::JobEntry entry;
  bool found = false;
  while (more && !found) {
    if (agent::decode(e, &entry) && entry.product == agent::kProductForBase) found = true;
    more = u.bench.walter->journal.previous(&c, &e);
  }
  REQUIRE(found);
  CHECK(entry.job_id == 56);
  CHECK(entry.state == agent::JobEntryState::kEnded);
  CHECK(static_cast<agent::ProvisionOutcome>(entry.outcome) == agent::ProvisionOutcome::kProvisioned);
  CHECK(entry.slot == 0);
  const std::uint8_t expected[8] = {0x0B, 0xAD, 0xF0, 0x0D, 0xDE, 0xAD, 0xBE, 0xEF};
  for (std::size_t i = 0; i < 8; ++i) CHECK(entry.hash16[i] == expected[i]);
  // And the radio's own last update is not this: `twinoak.fw.state` reads the radio's product.
  agent::JobEntry last;
  CHECK_FALSE(u.bench.half().firmware.lastEnded(&last, agent::kProductForRadio));
}

// ------------------------------------------------- afterwards: the slot awaits its first install

TEST_CASE("after a provision by job the slot awaits its first install, and the first install by job ends it") {
  FactoryUnit u;
  // The whole array is honestly the window: this chip gets its base and then its application.
  u.bench.world.chip->wholeArray();
  const Candidate first("update-candidate");
  REQUIRE(u.bench.world.images.put(Which::kCandidate, bench::Slot{0}, first) == bench::StoreError::kNone);
  REQUIRE(bench::member(u.runData(57, provisionPayload(u.sha(), kDeviceId)), "outcome") ==
          "provisioned");
  // Exactly as after the console's own command: the mark is written before step 4 and the
  // supervisor leaves the silent radio alone from then on. (`health()` is the *last*
  // classification this life made, and this life classified the radio before the job ran: the
  // mark is the fact, and the next boot is where it becomes the classification.)
  CHECK(u.bench.walter->supervisor->awaitingFirstInstall());
  // The next wake classifies the silence as *awaiting its first install* and not as a fault - the
  // one classification that is neither healthy nor a link known down - and `status` says it.
  const core::cycle::Pass& next = u.bench.oneWake();
  CHECK(next.radio == core::supervisor::Health::kAwaitingFirstInstall);
  CHECK(next.silence == core::supervisor::Silence::kAwaitingFirstInstall);
  CHECK(u.bench.walter->supervisor->awaitingFirstInstall());
  CHECK(u.bench.walter->runLine("status").find("awaiting its first install") != std::string::npos);

  // ... and task 02's first install is what ends it: a radio with no application has no gauge, so
  // the band `no-reading` does not refuse it.
  u.bench.server().queue(
      bench::ownJob(58, agent::kApplyType,
                    bench::applyPayload(bench::sha256Hex(first.file), agent::kProductRepeater, true))
          .json());
  (void)u.bench.oneWake();
  const std::string data = bench::objectOf(u.bench.lastResult(58), "data");
  CHECK(bench::member(data, "outcome") == "committed");
  CHECK(u.bench.world.chip->chipHolds(first));
  // The first install's own `done` entry is what clears the mark, and the supervisor reads the
  // journal for it at the next begin(): from that boot on the slot is an ordinary slot again.
  u.bench.boot();
  CHECK_FALSE(u.bench.walter->supervisor->awaitingFirstInstall());
  CHECK(u.bench.walter->supervisor->health() != core::supervisor::Health::kAwaitingFirstInstall);
}

// --------------------------------- the first install in the provision's own wake (task p21-01)

TEST_CASE("a wake whose provision ended `provisioned` claims again, and the first install runs in it") {
  // Until task p21-01 the provision ended the wake's claiming - *the radio is away* - and the first
  // install the server queued seconds later waited for the next wake: on 23 December 2026 that was
  // an hour, and a hand on the reset button is what the two units of that day actually got. A radio
  // that has just been given its base is waiting for exactly what the next claim would bring.
  FactoryUnit u;
  u.bench.world.chip->wholeArray();
  const Candidate first("update-candidate");
  REQUIRE(u.bench.world.images.put(Which::kCandidate, bench::Slot{0}, first) == bench::StoreError::kNone);

  // **Two claims' worth and not one**: the scripted server hands one queued batch per claim, which
  // is how meshmaster.dk queues the first install after the provision's result comes in.
  u.bench.server().queue(bench::ownJob(60, agent::kProvisionType,
                                       provisionPayload(u.sha(), kDeviceId)).json());
  u.bench.server().queue(
      bench::ownJob(61, agent::kApplyType,
                    bench::applyPayload(bench::sha256Hex(first.file), agent::kProductRepeater, true))
          .json());

  const core::cycle::Pass& pass = u.bench.oneWake();

  // Both jobs, in the one wake, in that order.
  CHECK(bench::member(bench::objectOf(u.bench.lastResult(60), "data"), "outcome") == "provisioned");
  CHECK(bench::member(bench::objectOf(u.bench.lastResult(61), "data"), "outcome") == "committed");
  CHECK(u.bench.world.chip->chipHolds(first));
  // **Two claims and not one**: the provision did not end the asking, which is the whole of the
  // change. (What ends it is the *apply* at the end of the wake, by the rule it has had since task
  // p18-02 - the radio it just flashed is not back by the supervisor's word in this life - so
  // `claimsEnded()` is `the radio is away` all the same, one job later than it used to be.)
  CHECK(u.bench.server().claims >= 2);
  CHECK(pass.ending == core::cycle::Ending::kSlept);

  // **And no bound was passed**: the wake's own five minutes were raised by the provision to ten
  // more and by the apply to `core::update::kWholeRunMs` from where it then stood, which is inside
  // the seventy minutes a wake may ever be raised to (`core::cycle::kRaisedBoundMax`). The
  // arithmetic is in tasks/phase-21/reports/01.md; this is the figure the bench reached.
  CHECK(pass.bound_ms <= core::cycle::kRaisedBoundMax);
  CHECK(u.bench.v().restart.asked == 0);
  MESSAGE("the base and the first install in one wake: " << pass.awake_s << " s awake of a bound of "
                                                         << pass.bound_ms / 1000u << " s");
}

TEST_CASE("a provision that failed after the erase still ends the wake's claiming") {
  // Every other outcome is *the radio is away* as task p18-02 meant it: a chip left erased or half
  // written is not helped by anything a claim could hand this wake, and the next boot is where it
  // is looked at again.
  FactoryUnit u;
  // One word of the base that will not take its write: step 6's verify finds it and the radio is
  // left erased, which is `failed` and the cable's to finish.
  u.chip().stuck_addr = u.bench.world.chip->profile.bootloader_start + 8;
  u.chip().stuck_mask = 0x00000001;
  u.bench.server().queue(bench::ownJob(62, agent::kProvisionType,
                                       provisionPayload(u.sha(), kDeviceId)).json());
  u.bench.server().queue(bench::ownJob(63, agent::kStateType, "{}").json());
  (void)u.bench.oneWake();
  const std::string data = bench::objectOf(u.bench.lastResult(62), "data");
  INFO(data);
  CHECK(bench::member(data, "outcome") == "failed");
  CHECK(u.bench.half().backend.claimsEnded() == interfaces::Claims::kTheRadioIsAway);
  CHECK(u.bench.lastResult(63).empty());  // the second claim was never made
}

// ------------------------------------------------------------------- the type is advertised

TEST_CASE("twinoak.fw.provision is advertised in every heartbeat, with and without a key, and claimed whole") {
  // The type is the extension's, and the extension's types need no key: a unit whose radio has
  // never had a base has no companion key at all, and it is exactly that unit the job is for.
  AgentBench with_key;
  with_key.modemWorks();
  (void)with_key.oneWake();
  const std::string advertised = with_key.server().heartbeats.back();
  CHECK(advertised.find("twinoak.fw.provision") != std::string::npos);

  // Without a key: the radio silent, no identity, and the same type in the list.
  FactoryUnit u;
  (void)u.bench.oneWake();
  const std::string no_key = u.bench.server().heartbeats.back();
  CHECK(no_key.find("twinoak.fw.provision") != std::string::npos);
  CHECK(no_key.find("companionPublicKey") == std::string::npos);

  // And the whole word reaches the server: `type()` answers all seven, and the type the heartbeat
  // carries is the type the server routes by.
  const agent::FirmwareJobs& jobs = u.bench.half().firmware;
  REQUIRE(jobs.typeCount() == agent::kFirmwareJobTypes);
  bool named = false;
  for (int i = 0; i < jobs.typeCount(); ++i) {
    if (std::strcmp(jobs.type(i), agent::kProvisionType) == 0) named = true;
  }
  CHECK(named);
  // The claim carries only the first sixteen characters, and `twinoak.fw.provi` is no other
  // type's: the static_assert in the header holds it, and this is the same question asked of the
  // values rather than of the compiler.
  for (int i = 0; i < agent::kFirmwareJobTypes; ++i) {
    for (int j = i + 1; j < agent::kFirmwareJobTypes; ++j) {
      const bool same = std::strncmp(agent::kFirmwareJobTypeList[i], agent::kFirmwareJobTypeList[j],
                                     mm::kMaxJobTypeLen) == 0;
      CHECK_FALSE(same);
    }
  }
}
