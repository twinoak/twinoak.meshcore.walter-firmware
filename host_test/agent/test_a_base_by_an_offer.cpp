// A base by an offer, an empty slot that says what it is, and a first install with no reading
// (task p20-02; `tasks/phase-20/CONTRACT.md` §1, §2 and §4).
//
// What a new unit needed and could not have: a radio's base reached a Walter one way only -
// `walterctl push --as base` over a cable - an offer refused the base by name, a slot that held
// nothing said nothing of what it is, so meshmaster.dk could pick no image for it, and a first
// install by job was refused on every new radio because a radio with no application reports no
// battery and the band `no-reading` allows no flash. Three things, all of them this end's, and
// none of them writes anything to a radio that the firmware could not write before.
//
// The fixtures of `host_test/fixtures/contracts-ahead/` are **the contract's own lines** until
// meshmaster.dk's 4.68 makes the server's files (that directory's README), and the first test here
// is what holds them to it.
#include <doctest.h>

#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "agent/agent_bench.h"
#include "core/image/receive.h"
#include "fixtures/manifest_files.h"

using bench::AgentBench;
using bench::BaseFile;
using bench::Candidate;
using core::cycle::Outcome;
using core::cycle::Pass;
using core::image::Which;
namespace power = core::power;

namespace {

// A unit ready for an update: the golden image on the chip and in the store, running.
void readyUnit(AgentBench& bench, const Candidate& golden) {
  REQUIRE(bench.world.images.put(Which::kGolden, bench::Slot{0}, golden) == bench::StoreError::kNone);
  bench.world.chip->installOnChip(golden);
  bench.world.chip->radioBoots();
  bench.modemWorks();
}

// Every line of `tasks/phase-20/CONTRACT.md` that begins a JSON object, in the order it appears.
// The file is byte for byte the same in meshmaster.dk (`tasks/phase-4.68/CONTRACT.md`), so a byte
// that drifts in either end's copy fails here.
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

// The slot object of a `twinoak.fw.state` result, braces and all.
std::string oneSlot(const std::string& data) {
  const std::string slots = bench::objectOf(data, "slots");
  REQUIRE(slots.size() > 2);
  return slots.substr(1, slots.size() - 2);
}

}  // namespace

// ------------------------------------------------------------------ the contract, byte for byte

TEST_CASE("the two fixtures of this task are the contract's own lines") {
  const std::vector<std::string> lines = contractLines();
  REQUIRE(lines.size() == 5);  // §1, §2, and §3's three - the last three are task 03's
  CHECK(aheadFixture("FirmwareOfferPayloadBase") == lines[0]);
  CHECK(aheadFixture("FirmwareSlotStateEmpty") == lines[1]);
  // And the offer's payload is the candidate's with `into` at its end and nothing else moved, as
  // `FirmwareOfferPayloadScanner.json` is: a transcription error in either file is a failing test
  // here and not a wrong download on a mast.
  const std::string candidate = bench::contractFixture("FirmwareOfferPayload");
  REQUIRE(candidate.size() > 1);
  REQUIRE(candidate.back() == '}');
  CHECK(aheadFixture("FirmwareOfferPayloadBase") ==
        candidate.substr(0, candidate.size() - 1) + ",\"into\":\"base\"}");
  // The empty slot's own shape: the three words the unit picks an image by, and the base's hash.
  CHECK(bench::topKeys(aheadFixture("FirmwareSlotStateEmpty")) ==
        std::vector<std::string>{"slot", "role", "board", "band", "baseSha256"});
  CHECK(bench::member(aheadFixture("FirmwareSlotStateEmpty"), "baseSha256").size() == 64);
}

// ------------------------------------------------------------------- §1, an offer into the base

TEST_CASE("twinoak.fw.offer with into: base stores the release's provision file as the slot's base") {
  AgentBench bench;
  const Candidate golden("update-golden");
  const BaseFile base("base-small");
  readyUnit(bench, golden);
  bench::serveBaseRelease(bench.world.http.server, base);
  const bench::Record golden_before = bench.world.images.read(Which::kGolden);
  REQUIRE(golden_before.present);
  REQUIRE_FALSE(bench.world.images.read(Which::kBase).present);

  bench.server().queue(bench::ownJob(31, agent::kOfferType, bench::baseOfferPayload(base)).json());
  (void)bench.oneWake();
  const std::string result = bench.lastResult(31);
  REQUIRE_FALSE(result.empty());
  CHECK(bench::member(result, "outcome") == "ok");
  const std::string data = bench::objectOf(result, "data");
  CHECK(bench::member(data, "stored") == "true");
  // `imageId` names the image whose base it is (the contract §1): a base is listed under the
  // repeater's image, so these are the slot's own three words.
  CHECK(bench::member(data, "imageId") == "repeater.rak4630-single.868");
  CHECK(bench::member(data, "sha256") == bench::sha256Hex(base.file));
  CHECK(bench::member(data, "bytes") == std::to_string(base.file.size()));

  // The base is in the store, checked exactly as a pushed one is: the record's hash is the file's,
  // its `use` is `provision`, §4a's summary is in it, and reading the bytes back hashes to the
  // record's SHA-256.
  const bench::Record held = bench.world.images.read(Which::kBase);
  REQUIRE(held.present);
  CHECK(held.use == core::image::Use::kProvision);
  CHECK(held.size == base.file.size());
  CHECK(held.base.bootloader == base.row->bootloader);
  CHECK(held.base.softdevice_id == 140u);
  CHECK(bench.world.images.store.verify(Which::kBase, bench::Slot{0}) == bench::StoreError::kNone);
  // Byte for byte the same record a push over the cable leaves: the same store, the same two
  // doors, the same token.
  AgentBench other;
  REQUIRE(other.world.images.putBase(bench::Slot{0}, base) == bench::StoreError::kNone);
  const bench::Record pushed = other.world.images.read(Which::kBase);
  REQUIRE(pushed.present);
  CHECK(std::memcmp(held.sha256, pushed.sha256, sizeof held.sha256) == 0);
  CHECK(std::string(held.version) == std::string(pushed.version));
  CHECK(held.base.flash_bytes == pushed.base.flash_bytes);

  // Nothing of the three images moved: the base is not one of them.
  const bench::Record golden_after = bench.world.images.read(Which::kGolden);
  CHECK(golden_after.present);
  CHECK(std::memcmp(golden_after.sha256, golden_before.sha256, sizeof golden_after.sha256) == 0);
  CHECK_FALSE(bench.world.images.read(Which::kCandidate).present);
  CHECK_FALSE(bench.world.images.read(Which::kScanner).present);
  // The provision file was asked for and the image's swd file was not.
  CHECK(bench.server().requestsTo(std::string(bench::kBase) + "/files/" +
                                  bench::provisionName(base.manifest)) > 0);
  CHECK(bench.server().requestsTo(std::string(bench::kBase) + "/files/" +
                                  bench::swdName(base.manifest)) == 0);
  CHECK(bench.half().firmware.counters().offers_stored == 1);
}

TEST_CASE("twinoak.fw.offer into: base, a provision file that breaks a rule of section 4a: refused in that rule's words") {
  AgentBench bench;
  const Candidate golden("update-golden");
  // base-in-the-manifest-region.hex puts the bootloader at 0xD4000 - the end of the fixture
  // manifest's example region, and *inside* the board's application region. §4a's rule 6 is met
  // against the manifest's numbers and broken against the board's, and check 5p uses the board's
  // (host_test/core/image/test_verdict_base.cpp). It is a base the manifest describes rightly, so
  // the refusal comes over the bytes as they lie in flash and not at check 2.
  const BaseFile bad("base-in-the-manifest-region");
  REQUIRE_FALSE(bad.row->valid_for_the_board);
  readyUnit(bench, golden);
  bench::serveBaseRelease(bench.world.http.server, bad);

  bench.server().queue(bench::ownJob(32, agent::kOfferType, bench::baseOfferPayload(bad)).json());
  (void)bench.oneWake();
  const std::string result = bench.lastResult(32);
  REQUIRE_FALSE(result.empty());
  CHECK(bench::member(result, "outcome") == "failed");
  const std::string data = bench::objectOf(result, "data");
  CHECK(bench::member(data, "stored") == "false");
  // §4a's own sentence, with the address the file gave, and check 5p's number.
  CHECK(bench::member(data, "reason") ==
        "UICR.NRFFW[0] = 0x000D4000: not a page at or above the application region's end that the "
        "file fills");
  CHECK(bench::member(data, "check") ==
        std::to_string(static_cast<int>(core::image::Check::kBase)));
  // Nothing stored, and nothing left to resume into: a file that is not a base must not be
  // continued at the next wake.
  const bench::Record held = bench.world.images.read(Which::kBase);
  CHECK_FALSE(held.present);
  CHECK_FALSE(held.transfer);
  CHECK(bench.half().firmware.counters().offers_refused == 1);
}

TEST_CASE("twinoak.fw.offer into: base twice: the second fetches nothing at all") {
  AgentBench bench;
  const Candidate golden("update-golden");
  const BaseFile base("base-small");
  readyUnit(bench, golden);
  bench::serveBaseRelease(bench.world.http.server, base);
  const std::string manifest_url = std::string(bench::kBase) + "/manifest.json";
  const std::string file_url =
      std::string(bench::kBase) + "/files/" + bench::provisionName(base.manifest);

  bench.server().queue(bench::ownJob(33, agent::kOfferType, bench::baseOfferPayload(base)).json());
  (void)bench.oneWake();
  REQUIRE(bench::member(bench.lastData(33), "stored") == "true");
  const int asked_once = bench.server().requestsTo(file_url);
  const int manifests_once = bench.server().requestsTo(manifest_url);
  CHECK(asked_once > 0);
  CHECK(manifests_once > 0);

  bench.server().queue(bench::ownJob(34, agent::kOfferType, bench::baseOfferPayload(base)).json());
  (void)bench.oneWake();
  const std::string data = bench::objectOf(bench.lastResult(34), "data");
  REQUIRE_FALSE(data.empty());
  CHECK(bench::member(data, "stored") == "true");
  CHECK(bench::member(data, "imageId") == "repeater.rak4630-single.868");
  CHECK(bench::member(data, "sha256") == bench::sha256Hex(base.file));
  CHECK(bench::member(data, "bytes") == std::to_string(base.file.size()));
  // Not one range, and not the manifest either: the payload's own hash and the record's settled it.
  CHECK(bench.server().requestsTo(file_url) == asked_once);
  CHECK(bench.server().requestsTo(manifest_url) == manifests_once);
  CHECK(bench.world.images.read(Which::kBase).present);
  // One a wake: `oneWake()` boots the Walter, and the counters are the life's and not the world's.
  CHECK(bench.half().firmware.counters().offers_stored == 1);
}

TEST_CASE("twinoak.fw.offer into: base for the Walter's own product: refused before a request goes out") {
  AgentBench bench;
  const Candidate golden("update-golden");
  const BaseFile base("base-small");
  readyUnit(bench, golden);
  bench::serveBaseRelease(bench.world.http.server, base);

  bench.server().queue(
      bench::ownJob(35, agent::kOfferType, bench::baseOfferPayload(base, agent::kProductWalter)).json());
  (void)bench.oneWake();
  const std::string data = bench::objectOf(bench.lastResult(35), "data");
  REQUIRE_FALSE(data.empty());
  CHECK(bench::member(data, "stored") == "false");
  CHECK(bench::member(data, "reason") == "the base is the radio's; this unit's own firmware has no base");
  CHECK(bench.server().requestsTo(std::string(bench::kBase) + "/manifest.json") == 0);
  CHECK_FALSE(bench.world.images.read(Which::kBase).present);
}

TEST_CASE("twinoak.fw.offer into: golden is still the one word a download never fills") {
  AgentBench bench;
  const Candidate golden("update-golden");
  const Candidate repeater("store-a");
  readyUnit(bench, golden);
  bench::serveRelease(bench.world.http.server, repeater);
  bench.server().queue(bench::ownJob(36, agent::kOfferType,
                                     bench::offerPayload(repeater, agent::kProductRepeater, bench::kBase,
                                                         nullptr, "golden"))
                           .json());
  (void)bench.oneWake();
  const std::string data = bench::objectOf(bench.lastResult(36), "data");
  REQUIRE_FALSE(data.empty());
  CHECK(bench::member(data, "stored") == "false");
  CHECK(bench::member(data, "reason") ==
        "`into` names neither the candidate nor the scanner image nor the base of the slot");
  CHECK(bench.server().requestsTo(std::string(bench::kBase) + "/manifest.json") == 0);
}

// --------------------------------------------------- §2, the base and the empty slot in the state

TEST_CASE("twinoak.fw.state: a unit that holds a base and nothing else is the fixture's shape") {
  AgentBench bench;
  const BaseFile base("base-small");
  // A blank chip: nothing answers a HELLO, and the store holds no image for the slot. Before this
  // task such a slot said `{"slot":0}` and nothing else.
  bench.world.chip->radioBoots();
  bench.modemWorks();
  REQUIRE(bench.world.images.putBase(bench::Slot{0}, base) == bench::StoreError::kNone);
  REQUIRE_FALSE(bench.world.images.read(Which::kGolden).present);

  bench.server().queue(bench::ownJob(41, agent::kStateType, "{}").json());
  const Pass& pass = bench.oneWake();
  CHECK(pass.outcomeOf(core::cycle::Step::kBackend) == Outcome::kDone);
  const std::string slot = oneSlot(bench.lastData(41));
  REQUIRE_FALSE(slot.empty());
  // The fixture's shape, read from the fixture: the same keys, in the same order.
  CHECK(bench::topKeys(slot) == bench::topKeys(aheadFixture("FirmwareSlotStateEmpty")));
  CHECK(bench::member(slot, "slot") == "0");
  CHECK(bench::member(slot, "role") == "repeater");
  CHECK(bench::member(slot, "board") == "rak4630-single");
  CHECK(bench::member(slot, "band") == core::image::kDefaultBand);
  CHECK(bench::member(slot, "baseSha256") == bench::sha256Hex(base.file));
  CHECK(bench::member(slot, "baseSha256").size() == 64);
  // Lower case, as the contract asks of those 64 digits.
  CHECK(bench::member(slot, "baseSha256").find_first_of("ABCDEF") == std::string::npos);
}

TEST_CASE("twinoak.fw.state: a slot with a golden image says what it said before, with baseSha256 beside it") {
  AgentBench bench;
  const Candidate golden("update-golden");
  const BaseFile base("base-small");
  readyUnit(bench, golden);

  SUBCASE("no base held: the slot is what it always was, and the member is left out") {
    bench.server().queue(bench::ownJob(42, agent::kStateType, "{}").json());
    (void)bench.oneWake();
    const std::string slot = oneSlot(bench.lastData(42));
    CHECK(bench::topKeys(slot) ==
          std::vector<std::string>{"slot", "role", "board", "band", "running", "golden"});
    CHECK(bench::member(slot, "baseSha256").empty());
  }

  SUBCASE("a base held: the one member more, after the three words") {
    REQUIRE(bench.world.images.putBase(bench::Slot{0}, base) == bench::StoreError::kNone);
    bench.server().queue(bench::ownJob(43, agent::kStateType, "{}").json());
    (void)bench.oneWake();
    const std::string slot = oneSlot(bench.lastData(43));
    CHECK(bench::topKeys(slot) == std::vector<std::string>{"slot", "role", "board", "band",
                                                           "baseSha256", "running", "golden"});
    CHECK(bench::member(slot, "role") == "repeater");
    CHECK(bench::member(slot, "band") == std::string(golden.band));
    CHECK(bench::member(slot, "baseSha256") == bench::sha256Hex(base.file));
    CHECK(bench::member(bench::objectOf(slot, "golden"), "sha256") == bench::sha256Hex(golden.file));
  }
}

// ------------------------------------------------- §4, a first install with no battery reading

TEST_CASE("twinoak.fw.apply firstInstall on a radio with no application: no reading refuses nothing") {
  AgentBench bench;
  const Candidate candidate("update-candidate");
  // A blank chip - no application, so no POWER_GET answer and no reading at all - and no golden
  // image, which is what makes this a first install. The candidate is in the store, as the offer
  // before it left it.
  bench.world.chip->radioBoots();
  bench.modemWorks();
  REQUIRE(bench.world.images.put(Which::kCandidate, bench::Slot{0}, candidate) == bench::StoreError::kNone);
  REQUIRE_FALSE(bench.world.images.read(Which::kGolden).present);

  bench.server().queue(
      bench::ownJob(51, agent::kApplyType,
                    bench::applyPayload(bench::sha256Hex(candidate.file), agent::kProductRepeater, true))
          .json());
  const Pass& pass = bench.oneWake();
  // The band of a wake whose radio said nothing: `no-reading`, which allows no flash - and allows
  // this one.
  CHECK(pass.band == power::Band::kUnknown);
  const std::string result = bench.lastResult(51);
  REQUIRE_FALSE(result.empty());
  CHECK(bench::member(result, "outcome") == "ok");
  const std::string data = bench::objectOf(result, "data");
  CHECK(bench::member(data, "outcome") == "committed");
  CHECK(bench::member(data, "toVersion") == std::string(candidate.version));
  // The radio has its first image: the candidate is the golden image, the chip holds it, and it
  // runs.
  CHECK(std::string(bench.world.images.read(Which::kGolden).version) == std::string(candidate.version));
  CHECK(bench.world.chip->chipHolds(candidate));
  CHECK(bench.world.chip->running_version == candidate.version);
  CHECK(bench.half().firmware.counters().committed == 1);
}

TEST_CASE("twinoak.fw.apply and the battery's band: a reading that is low refuses a first install too") {
  AgentBench bench;
  const Candidate candidate("update-candidate");
  const Candidate running("update-golden");
  // A radio that answers, so that the wake has a link to claim a job over - and the band handed to
  // the exchange by hand, which is what each subcase is about.
  bench.world.chip->installOnChip(running);
  bench.world.chip->radioBoots();
  bench.modemWorks();
  REQUIRE(bench.world.images.put(Which::kCandidate, bench::Slot{0}, candidate) == bench::StoreError::kNone);
  const std::string hex = bench::sha256Hex(candidate.file);
  interfaces::BackendAnswer out;

  SUBCASE("a first install in `saving`: refused, and nothing is flashed") {
    // No golden image in the store, which is what makes this a first install.
    REQUIRE_FALSE(bench.world.images.read(Which::kGolden).present);
    bench.server().queue(
        bench::ownJob(52, agent::kApplyType, bench::applyPayload(hex, agent::kProductRepeater, true)).json());
    const interfaces::Exchanged how =
        bench.exchange(bench::knowledgeFor(power::Band::kSaving, true, 3500), 600, &out);
    CHECK(how == interfaces::Exchanged::kAsked);
    const std::string data = bench::objectOf(bench.lastResult(52), "data");
    REQUIRE_FALSE(data.empty());
    CHECK(bench::member(data, "outcome") == "refused");
    CHECK(bench::member(data, "refusal") == "battery");
    CHECK_FALSE(bench.world.images.read(Which::kGolden).present);
    CHECK(bench.half().firmware.counters().refused == 1);
  }

  SUBCASE("an update that is not a first install, with no reading: refused as it always was") {
    REQUIRE(bench.world.images.put(Which::kGolden, bench::Slot{0}, running) == bench::StoreError::kNone);
    bench.server().queue(
        bench::ownJob(53, agent::kApplyType, bench::applyPayload(hex, agent::kProductRepeater, false)).json());
    const interfaces::Exchanged how =
        bench.exchange(bench::knowledgeFor(power::Band::kUnknown, true, 0), 600, &out);
    CHECK(how == interfaces::Exchanged::kAsked);
    const std::string data = bench::objectOf(bench.lastResult(53), "data");
    REQUIRE_FALSE(data.empty());
    CHECK(bench::member(data, "outcome") == "refused");
    CHECK(bench::member(data, "refusal") == "battery");
    CHECK(std::string(bench.world.images.read(Which::kGolden).version) == std::string(running.version));
    CHECK(bench.world.images.read(Which::kCandidate).present);
    CHECK(bench.half().firmware.counters().refused == 1);
  }
}
