// The agent loop, end to end, on a host (task p1.5-17).
//
// `AgentLoop` is driven here exactly as `main.cpp` drives it - `onLinkUp()` when the link comes
// up and `loop()` from the Arduino loop - against the three fakes of `test/support`. The order
// inside one pass is EXIT-NODES §5's and `docs/ops/agent.md` §4's, in those words: the
// heartbeat, then **the offline buffer**, then the claim, then the observation batch; and what a
// failure costs is `agent/ServerPolicy.h`'s, which test/test_server_policy holds code by code and
// this holds as the loop's own behaviour - the wait, the counters, and the one drastic thing a
// board does to itself after twelve unanswered calls over ninety minutes.
//
// Nothing sleeps and nothing restarts: the clock is the test's (support/FakePlatform.h) and
// `rebootForHealth` records its reason and throws, because the method may not return and a test
// that saw the guard fire must not fall through into the rest of the loop.
//
// Since task p1.6-21 the wake cases also hold **the budget over every call a wake makes**: the
// fake server charges every call the same milliseconds on that clock and records the bytes of
// every body it was handed, so "the uplink's seconds" and "the bytes posted" are arithmetic and
// not an estimate - and the last two cases of the file read the library's own text for the rule
// that cannot be reached from outside: that no call to the server is made anywhere but through
// the wake's ledger.
//
// Since task p1.6-22 a sleep is part of it too: the cases under *What a sleep keeps* hand the
// loop a store (support/FakeRetained.h), and a deep sleep is **the loop and the runner destroyed**
// and built again from `state()` and the image the store holds - which is what a sleep is to the
// library, whose RAM goes with it.

#include <gtest/gtest.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include <agent/AgentLoop.h>
#include <agent/Credentials.h>
#include <agent/Envelopes.h>
#include <agent/Iso8601.h>
#include <agent/JobRunner.h>
#include <agent/KeptImage.h>
#include <agent/Observations.h>
#include <agent/ServerPolicy.h>

#include <support/FakeMesh.h>
#include <support/FakePlatform.h>
#include <support/FakeRetained.h>
#include <support/FakeUplink.h>
#include <support/Fixtures.h>
#include <support/Jobs.h>

#ifndef PROJECT_DIR
#error "PROJECT_DIR must be defined; platformio.ini's [env:native] does it"
#endif

namespace {

namespace fs = std::filesystem;

std::string readFile(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

constexpr uint32_t kNow = 1790000000;
constexpr uint32_t kLease = kNow + 1800;

const std::string& repeater() { return fake::repeaterKey(); }
const std::string& self() { return fake::selfKey(); }

// The pump the board hands the runner (`main.cpp`'s `pumpDuringAJob`): a plain function pointer,
// so the loop it serves is a file static here as it is there.
mm::AgentLoop* g_loop = nullptr;
void pumpDuringAJob() {
  if (g_loop != nullptr) g_loop->heartbeatIfOverdue();
}

// Two invented types, to see the extension's types in the heartbeat (agent/IJobExtension.h).
class FakeExtension : public mm::IJobExtension {
 public:
  int typeCount() const override { return 2; }
  const char* type(int i) const override { return i == 0 ? "walter.sleep" : "walter.firmware"; }
  bool run(const mm::ClaimedJob&, mm::JobContext&, mm::ResultWriter& out) override {
    out.outcome(mm::Outcome::Ok);
    return true;
  }
};

// One heard advert, for the observation batch.
mm::HeardAdvert advert(uint8_t n, uint32_t heardAtMs) {
  mm::HeardAdvert a;
  for (size_t i = 0; i < mm::kPublicKeyLen; i++) a.publicKey[i] = static_cast<uint8_t>(n + i);
  a.heardAtMillis = heardAtMs;
  a.pathBytes[0] = 0xa1;
  a.pathByteLen = 1;
  a.pathHashSize = 1;
  a.hops = 1;
  a.snrQ4 = 25;
  a.rssi = -97;
  a.advType = 2;  // ADV_TYPE_REPEATER
  std::snprintf(a.name, sizeof a.name, "Repeater %u", static_cast<unsigned>(n));
  return a;
}

// How many items a batch body carries, counted the way the fake server counts them.
int itemsIn(const std::string& batch) {
  int n = 0;
  size_t at = 0;
  while ((at = batch.find("\"publicKey\":", at)) != std::string::npos) {
    n++;
    at += 12;
  }
  return n;
}

// A kept image of **version 1**, written here byte for byte as the library wrote one before task
// p1.13-55 - the header with `reserved` 0 and no block for a pending batch, then the results,
// then the adverts - so that what the reader is held to is the format as it was shipped and not
// today's writer with a field turned off. The fixture of the acceptance criterion.
std::vector<uint8_t> versionOneImage(long long jobId, const std::string& body, const std::vector<mm::HeardAdvert>& adverts,
                                     uint32_t heardAtEpoch) {
  const auto put16 = [](std::vector<uint8_t>& out, size_t at, uint16_t v) {
    out[at] = static_cast<uint8_t>(v);
    out[at + 1] = static_cast<uint8_t>(v >> 8);
  };
  const auto put32 = [](std::vector<uint8_t>& out, size_t at, uint32_t v) {
    for (size_t i = 0; i < 4; i++) out[at + i] = static_cast<uint8_t>(v >> (8 * i));
  };
  std::vector<uint8_t> img(32, 0);
  img[0] = 0x4B;  // "KEPT"
  img[1] = 0x45;
  img[2] = 0x50;
  img[3] = 0x54;
  put16(img, 8, 1);                                        // version 1
  put16(img, 10, 1);                                       // one result
  put16(img, 12, static_cast<uint16_t>(adverts.size()));   // the adverts
  put16(img, 14, 0);                                       // `reserved`, which version 1 wrote 0

  img.resize(img.size() + 12);
  put32(img, img.size() - 12, static_cast<uint32_t>(jobId));
  put32(img, img.size() - 8, static_cast<uint32_t>(jobId >> 32));
  put32(img, img.size() - 4, static_cast<uint32_t>(body.size()));
  img.insert(img.end(), body.begin(), body.end());

  for (const mm::HeardAdvert& a : adverts) {
    const size_t at = img.size();
    img.resize(at + 108, 0);
    std::memcpy(&img[at], a.publicKey, mm::kPublicKeyLen);
    put32(img, at + 32, heardAtEpoch);
    std::memcpy(&img[at + 36], a.pathBytes, mm::kMaxObservationPathBytes);
    img[at + 60] = a.pathByteLen;
    img[at + 61] = a.pathHashSize;
    img[at + 62] = a.hops;
    img[at + 63] = static_cast<uint8_t>(a.snrQ4);
    put16(img, at + 64, static_cast<uint16_t>(a.rssi));
    img[at + 66] = a.advType;
    img[at + 67] = a.hasPosition ? 1 : 0;
    put32(img, at + 68, static_cast<uint32_t>(a.latE6));
    put32(img, at + 72, static_cast<uint32_t>(a.lonE6));
    std::memcpy(&img[at + 76], a.name, mm::kMaxObservationNameLen);
  }

  put32(img, 16, static_cast<uint32_t>(img.size()));
  put32(img, 4, mm::crc32Of(img.data() + 8, img.size() - 8));
  return img;
}

// **This board says `accessList` at every heartbeat** (task p1.33-97): its runner can run a job
// the server marks `login: none`, so `fillHeartbeat` sets the member and every heartbeat below
// carries it **last of all**, after the observer, the update, the settings and the console. No
// fixture of the copied tree has that member yet - `AgentHeartbeatAccessList.json` waits in
// `tests/fixtures/contracts-ahead/` and is `AgentHeartbeat.json` with the member appended, which
// `test_contract_fixtures` holds to the byte. `followsShapeOf` reads member **names**, so the
// shape to hold one of this board's heartbeats against is the fixture's with that name at the end.
std::string withTheAccessList(std::string fixture) {
  const std::size_t end = fixture.find_last_of('}');
  EXPECT_NE(end, std::string::npos) << fixture;
  if (end != std::string::npos) fixture.insert(end, ",\"accessList\":true");
  return fixture;
}

// The same member, taken off a heartbeat's member list: the four tests that say *this provider's
// member is the record's last* are about the member before it, and the access list is behind them
// all. Taking it off both sides leaves each of those rules exactly the rule it was.
std::vector<std::string> membersLessTheAccessList(const std::string& heartbeat) {
  std::vector<std::string> members = fake::keysOf(heartbeat);
  EXPECT_FALSE(members.empty()) << heartbeat;
  if (!members.empty()) {
    EXPECT_EQ(members.back(), "accessList") << "the access list is the heartbeat's last member: " << heartbeat;
    members.pop_back();
  }
  return members;
}

std::string memberOf(const std::string& json, const std::string& key) {
  const std::string needle = "\"" + key + "\":";
  const size_t found = json.find(needle);
  if (found == std::string::npos) return "";
  size_t at = found + needle.size();
  if (json[at] == '"') {
    const size_t end = json.find('"', at + 1);
    return end == std::string::npos ? "" : json.substr(at + 1, end - at - 1);
  }
  if (json[at] == '{' || json[at] == '[') {
    int depth = 0;
    bool inString = false;
    bool escaped = false;
    for (size_t i = at; i < json.size(); i++) {
      const char c = json[i];
      if (inString) {
        if (escaped) {
          escaped = false;
        } else if (c == '\\') {
          escaped = true;
        } else if (c == '"') {
          inString = false;
        }
        continue;
      }
      if (c == '"') {
        inString = true;
      } else if (c == '{' || c == '[') {
        depth++;
      } else if (c == '}' || c == ']') {
        depth--;
        if (depth == 0) return json.substr(at, i - at + 1);
      }
    }
    return "";
  }
  size_t end = at;
  while (end < json.size() && json[end] != ',' && json[end] != '}') end++;
  return json.substr(at, end - at);
}

// The payload of the daily `config.read` of meshmaster.dk's key table: **thirty** keys, of which
// `regions` is two commands and `acl` the binary access-list request, so the read is
// 30 + 2 + 1 = 33 transactions and **34** with its login - EXIT-NODES §7's `config.read` row, and
// the shape of job 22032, the read that reset a Walter on 7 November 2026. test_runner holds the
// same list for the pacing; here it is the **price** that matters. Every key the fake's repeater
// does not already hold is given a value, so that nothing of the read fails for a reason of its
// own.
std::string thirtyKeyPayload(fake::FakeMesh& mesh) {
  static const char* const keys[] = {
      "name",        "lat",              "lon",           "owner.info",       "advert.interval",
      "dutycycle",   "repeat",           "af",            "flood.max",        "flood.advert.interval",
      "flood.max.unscoped", "flood.max.advert", "path.hash.mode", "loop.detect", "txdelay",
      "direct.txdelay", "rxdelay",       "int.thresh",    "cad",              "multi.acks",
      "allow.read.only", "agc.reset.interval", "tx",      "radio",            "radio.rxgain",
      "radio.fem.rxgain", "radio.fem.txgain", "freq",     "regions",          "acl"};
  std::string json = "{\"keys\":[";
  for (const char* key : keys) {
    if (json.back() != '[') json += ",";
    json += std::string("\"") + key + "\"";
    const bool isGet = std::strcmp(key, "regions") != 0 && std::strcmp(key, "acl") != 0;
    if (isGet && mesh.config().count(key) == 0) mesh.setConfig(key, "0");
  }
  return json + "]}";
}
// What that read costs a wake, in seconds, at the conservative budget of EXIT-NODES §8 and the
// claim's default 8 000 ms reply: thirty-four exchanges, each of them a gap **and** a reply on the
// air, and each of them a reply alone through the local door (task p1.10-43).
constexpr int kThirtyKeyRead = 34;
constexpr uint32_t kReadOnTheAirS = kThirtyKeyRead * (mm::kDefaultMinGapSeconds + 8);  // 952
constexpr uint32_t kReadThroughTheDoorS = kThirtyKeyRead * 8;                          // 272

// One boot of a unit that sleeps (task p1.6-22): a loop and a runner that are built at the boot
// and destroyed at the sleep, which is what a deep sleep does to the RAM they live in.
struct Boot {
  std::unique_ptr<mm::JobRunner> jobs;
  std::unique_ptr<mm::AgentLoop> loop;
  bool restored = false;  // what `restoreKept()` said at this boot
};

class LoopTest : public ::testing::Test {
 protected:
  void SetUp() override {
    fake::LogCapture::the().begin();
    platform.fakeClock().setFromNetwork(kNow);
    mesh.setKey(repeater());
    mesh.setSelfKey(self());
    mesh.setAdminPassword("adm1n-pass");
    mesh.grant(self(), mm::kPermReadOnly);
    server.setLinkUp(true);
    server.setServerTime(kNow);

    identity.agentVersion = "0.2.0";
    identity.board = "heltec_v3";
    identity.companionFirmware = "companion-v1.17.1";
    identity.radio.freqMHz = 869.618;
    identity.radio.bwKHz = 62.5;
    identity.radio.sf = 8;
    identity.radio.cr = 5;

    jobs.begin(mesh, server, platform, &pumpDuringAJob);
    loop.begin(server, platform, mesh, jobs, identity);
    loop.setIdentity(self().c_str());
    g_loop = &loop;
  }
  void TearDown() override { g_loop = nullptr; }

  // The link comes up and the first config call falls due: what `main.cpp` does when WiFi
  // associates, and the 1500 ms the loop gives DNS and SNTP before it asks.
  void linkUp() {
    loop.onLinkUp();
    platform.advance(1600);
  }

  // Turn the Arduino loop until `server.calls()` grows, or give up. Nothing sleeps: a turn that
  // finds nothing due costs one millisecond of the fake clock.
  bool untilACall(uint32_t withinMs = 200000) {
    const size_t before = server.calls().size();
    const uint32_t deadline = platform.millis() + withinMs;
    while (platform.millis() < deadline) {
      loop.loop();
      if (server.calls().size() > before) return true;
      platform.advance(250);
    }
    return false;
  }

  // The budget most of these tests want: wide, so the pacing is not what is being measured.
  void wideBudget() { server.answerHeartbeat(60, 1, 30, true, platform.clock().now()); }

  // A boot of a unit that sleeps (task p1.6-22): a fresh loop and runner over the same world,
  // wired as `main.cpp` wires them, with `store` behind the seam and the image read back. With
  // `asleep` given it is the boot **after a deep sleep**: the state is taken from that unit, its
  // loop and runner are destroyed - as the RAM is - and the new pair restores the state and
  // then the image, in the order a consumer does it.
  Boot boot(fake::FakeRetained& store, Boot* asleep = nullptr) {
    mm::WakeState saved;
    const bool afterASleep = asleep != nullptr;
    if (afterASleep) {
      saved = asleep->loop->state();
      asleep->loop.reset();
      asleep->jobs.reset();
    }
    Boot b;
    b.jobs.reset(new mm::JobRunner());
    b.loop.reset(new mm::AgentLoop());
    b.jobs->begin(mesh, server, platform, &pumpDuringAJob);
    b.loop->begin(server, platform, mesh, *b.jobs, identity);
    b.loop->setIdentity(self().c_str());
    b.loop->setRetained(&store, keptScratch, sizeof keptScratch);
    if (afterASleep) {
      EXPECT_TRUE(b.loop->restore(saved));
    }
    b.restored = b.loop->restoreKept();
    g_loop = b.loop.get();
    return b;
  }

  // A boot after a sleep that only the `WakeState` survives (task p1.10-42): a fresh loop and
  // runner over the same world, wired as `main.cpp` wires them, with no store - so what the test
  // hands `restore()` is all that comes back. It does not restore anything itself, because the
  // call being measured is the caller's: one argument is *no time passed* and two is the sleep.
  Boot woken() {
    Boot b;
    b.jobs.reset(new mm::JobRunner());
    b.loop.reset(new mm::AgentLoop());
    b.jobs->begin(mesh, server, platform, &pumpDuringAJob);
    b.loop->begin(server, platform, mesh, *b.jobs, identity);
    b.loop->setIdentity(self().c_str());
    g_loop = b.loop.get();
    return b;
  }

  fake::FakePlatform platform;
  fake::FakeMesh mesh{platform};
  fake::FakeUplink server{platform};
  mm::JobRunner jobs;
  mm::HeartbeatIdentity identity;
  mm::AgentLoop loop;
  // The scratch a kept image is built in: the consumer's RAM, lent to the loop (task p1.6-22).
  uint8_t keptScratch[24576];
};

// ---------------------------------------------------------------------------------------------
// One pass, in the order EXIT-NODES §5 gives it

TEST_F(LoopTest, ThePassIsConfigThenHeartbeatThenTheClaimThenTheBatch) {
  wideBudget();
  server.queue(fake::Job(13000, "status")
                   .atClass("acl")
                   .leasedUntil(kLease)
                   .withAclLevel(mm::kPermReadOnly)
                   .withPayload("{\"version\":false}")
                   .json());
  for (uint8_t i = 0; i < mm::kObservationBatchSize; i++) loop.ring().push(advert(i, platform.millis()));

  linkUp();
  for (int pass = 0; pass < 6 && untilACall(); pass++) {
  }

  const std::vector<std::string>& calls = server.calls();
  ASSERT_GE(calls.size(), 5u) << "only " << calls.size() << " call(s) were made";
  EXPECT_EQ(calls[0], "config") << "GET /agent/v1/config, once, when the link comes up";
  EXPECT_EQ(calls[1], "heartbeat");
  EXPECT_EQ(calls[2], "claim") << "the heartbeat said work was waiting";
  EXPECT_EQ(calls[3], "result") << "each result is posted as its job ends";
  EXPECT_EQ(calls[4], "observations") << "the batch is last";
  EXPECT_GE(loop.counters().heartbeats, 1u);
  EXPECT_EQ(loop.counters().batches, 1u);
  EXPECT_EQ(loop.counters().observationsPosted, mm::kObservationBatchSize);
  EXPECT_TRUE(loop.online());
  EXPECT_EQ(loop.retrySeconds(), 0u);
  EXPECT_EQ(jobs.ran(), 1u);
}

TEST_F(LoopTest, TheOfflineBufferIsPostedBeforeAnythingNew) {
  wideBudget();
  server.failResults(fake::FakeUplink::Fault::Unreachable, 1);
  server.queue(fake::Job(13001, "status")
                   .atClass("acl")
                   .leasedUntil(kLease)
                   .withAclLevel(mm::kPermReadOnly)
                   .withPayload("{\"version\":false}")
                   .json());

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  ASSERT_TRUE(untilACall());  // the claim, the job, and the result the server would not take
  ASSERT_EQ(jobs.queueDepth(), 1) << "the result the server would not take";
  const size_t afterTheClaim = server.calls().size();

  // An hour of a server that is away, and then it is back. The heartbeat of the new pass goes
  // first - it is the call the interval is measured by - and then **the buffer, before the claim
  // the same heartbeat asked for** (EXIT-NODES §5, docs/ops/agent.md §4).
  platform.advanceSeconds(3600);
  ASSERT_TRUE(untilACall());
  ASSERT_TRUE(untilACall());
  ASSERT_GT(server.calls().size(), afterTheClaim + 1);
  EXPECT_EQ(server.calls()[afterTheClaim], "heartbeat");
  EXPECT_EQ(server.calls()[afterTheClaim + 1], "result") << "the buffer, before the claim";
  EXPECT_EQ(jobs.queueDepth(), 0);
  EXPECT_EQ(loop.counters().resultsPosted, 1u);
  ASSERT_EQ(server.results().size(), 1u);
  uint32_t finishedAt = 0;
  ASSERT_TRUE(mm::parseUtc(memberOf(server.results()[0].body, "finishedAt").c_str(), finishedAt));
  EXPECT_GE(platform.clock().now() - finishedAt, 3600u) << "with the timestamps it was made with";
}

TEST_F(LoopTest, AHeartbeatThatIsDueInsideALongJobGoesFromTheJobsOwnWait) {
  // Two transactions a minute: a config read of three keys is minutes of waiting, and the
  // heartbeat that falls due inside it goes from the pump rather than after the job (task 06).
  server.answerHeartbeat(mm::kDefaultMaxTransactionsPerMinute, mm::kDefaultMinGapSeconds, 30, true,
                         platform.clock().now());
  server.queue(fake::Job(13002, "config.read")
                   .atClass("admin")
                   .leasedUntil(kNow + 1800)
                   .withAdminPassword("adm1n-pass")
                   .withPayload("{\"keys\":[\"name\",\"tx\",\"repeat\"]}")
                   .json());

  linkUp();
  for (int pass = 0; pass < 4 && untilACall(); pass++) {
  }

  const std::vector<std::string>& calls = server.calls();
  ASSERT_GE(calls.size(), 4u);
  EXPECT_EQ(calls[0], "config");
  EXPECT_EQ(calls[1], "heartbeat");
  EXPECT_EQ(calls[2], "claim");
  // Between the claim and the result there is at least one more heartbeat: the job was six
  // transactions at two a minute, which is past the thirty-second poll interval several times.
  int heartbeatsInsideTheJob = 0;
  for (size_t i = 3; i < calls.size() && calls[i] != "result"; i++) {
    if (calls[i] == "heartbeat") heartbeatsInsideTheJob++;
  }
  EXPECT_GE(heartbeatsInsideTheJob, 1) << "the exit node's page went quiet while the board worked (task 06)";
  EXPECT_GE(loop.counters().heartbeats, 2u);
  EXPECT_GE(jobs.ran(), 1u);
  // And nothing else of the loop ran in there: between the claim and the result every call is a
  // heartbeat. No claim, no batch - one blocking call inside a wait that was going to be spent
  // waiting, and nothing more.
  for (size_t i = 3; i < calls.size() && calls[i] != "result"; i++) {
    EXPECT_EQ(calls[i], "heartbeat") << "call " << i << " came from inside a job";
  }
}

// ---------------------------------------------------------------------------------------------
// The heartbeat's body

TEST_F(LoopTest, TheHeartbeatsBodyIsTheContractsShapeAndThisBoardsIdentity) {
  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  ASSERT_EQ(server.heartbeats().size(), 1u);
  const std::string hb = server.heartbeats()[0];

  EXPECT_TRUE(fake::followsShapeOf(hb, withTheAccessList(fake::contract("AgentHeartbeat")))) << hb;
  EXPECT_NE(hb.find("\"transport\":\"onboard\""), std::string::npos) << hb;
  EXPECT_NE(hb.find("\"agentVersion\":\"0.2.0\""), std::string::npos) << hb;
  EXPECT_NE(hb.find("\"board\":\"heltec_v3\""), std::string::npos) << hb;
  EXPECT_NE(hb.find("\"companionFirmware\":\"companion-v1.17.1\""), std::string::npos) << hb;
  EXPECT_NE(hb.find("\"companionPublicKey\":\"" + self() + "\""), std::string::npos) << hb;
  EXPECT_NE(hb.find("\"companionConnected\":true"), std::string::npos) << hb;
  EXPECT_NE(hb.find("\"queueDepth\":0"), std::string::npos) << hb;
  EXPECT_EQ(memberOf(hb, "radio"), "{\"freqMHz\":869.618,\"bwKHz\":62.5,\"sf\":8,\"cr\":5}") << hb;
  // `at` is this board's clock as the server writes a DateTime.
  char at[24];
  mm::formatUtc(platform.clock().now(), at, sizeof at);
  EXPECT_NE(hb.find(std::string("\"at\":\"") + at + "\""), std::string::npos) << hb;

  // The fourteen, in JobTypes.All's order, and nothing else: routing requires the type advertised.
  std::string types = "[";
  for (int i = 0; i < mm::kJobTypeCount; i++) {
    types += std::string(i > 0 ? "," : "") + "\"" + mm::kJobTypes[i] + "\"";
  }
  types += "]";
  EXPECT_EQ(memberOf(hb, "jobTypes"), types) << hb;

  // The six counters the heartbeat carries, by the names the server shows.
  const std::string errors = memberOf(hb, "errors");
  for (const char* name : {"overheard", "wifiReconnects", "httpFailures", "observationsDropped", "resultsDropped",
                           "reboots"}) {
    EXPECT_NE(errors.find(std::string("\"") + name + "\":"), std::string::npos) << name << " in " << errors;
  }
}

TEST_F(LoopTest, AnExtensionsTypesFollowTheFourteenInTheHeartbeat) {
  FakeExtension extension;
  jobs.setExtension(&extension);

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  ASSERT_EQ(server.heartbeats().size(), 1u);
  const std::string types = memberOf(server.heartbeats()[0], "jobTypes");

  EXPECT_NE(types.find("\"reboot\",\"route.flood\",\"walter.sleep\",\"walter.firmware\"]"), std::string::npos)
      << "the fourteen first, then the extension's: " << types;
}

// The interface says what it is (task p1.6-23). The test above holds the default - the fixture
// nothing of this harness sets `transport`, and the heartbeat says `onboard` - and this one
// holds a consumer's word: the unit of D-45 fills `native` into the identity and the heartbeat
// carries it, with nothing else of the body moved by it.
TEST_F(LoopTest, AConsumerSaysWhatItsTransportIsAndTheHeartbeatCarriesIt) {
  identity.transport = "native";

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  ASSERT_EQ(server.heartbeats().size(), 1u);
  const std::string hb = server.heartbeats()[0];

  EXPECT_TRUE(fake::followsShapeOf(hb, withTheAccessList(fake::contract("AgentHeartbeat")))) << hb;
  EXPECT_NE(hb.find("\"agentVersion\":\"0.2.0\",\"transport\":\"native\",\"at\":"), std::string::npos) << hb;
  EXPECT_EQ(hb.find("onboard"), std::string::npos) << hb;
}

// A mesh that cannot carry one of the fourteen (IMesh::supports). The heartbeat does not
// advertise it - thirteen types, in the order of the fourteen, and the extension's
// after them as before - so routing sends none here; and a job of it that arrives all the same
// is answered `unsupported` at no transaction with **nothing sent**: no login, no packet, the
// job never begun on the mesh. This is the Walter's local door (its p4-02): a trace its UART link
// has no request for, declined once in `supports()` rather than failed on the air.
TEST_F(LoopTest, AMeshThatCannotTraceIsNotAdvertisedTraceAndATraceSentAnywayIsUnsupportedWithNothingSent) {
  FakeExtension extension;
  jobs.setExtension(&extension);
  mesh.cannotServe("trace");
  wideBudget();
  server.queue(fake::Job(13023, "trace").atClass("none").leasedUntil(kLease).json());

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  ASSERT_EQ(server.heartbeats().size(), 1u);
  const std::string types = memberOf(server.heartbeats()[0], "jobTypes");

  std::string expected = "[";
  int count = 0;
  for (int i = 0; i < mm::kJobTypeCount; i++) {
    if (std::strcmp(mm::kJobTypes[i], "trace") == 0) continue;
    expected += std::string(count++ > 0 ? "," : "") + "\"" + mm::kJobTypes[i] + "\"";
  }
  expected += ",\"walter.sleep\",\"walter.firmware\"]";
  EXPECT_EQ(count, mm::kJobTypeCount - 1);
  EXPECT_EQ(types, expected) << "the thirteen the mesh carries, then the extension's";
  EXPECT_EQ(types.find("trace"), std::string::npos) << types;

  ASSERT_TRUE(untilACall());  // the claim, the job, and its result
  ASSERT_EQ(server.results().size(), 1u) << "the job was answered";
  const std::string body = server.results()[0].body;
  EXPECT_EQ(memberOf(body, "outcome"), "unsupported") << body;
  EXPECT_EQ(memberOf(body, "transactions"), "0") << body;
  // The log carries the repeater's quoted label and a unicode-escaped quote around the type, which
  // the member helper above does not unescape, so the line is held in the whole body, by halves.
  EXPECT_NE(body.find("this mesh cannot carry a "), std::string::npos) << body;
  EXPECT_NE(body.find("job, so it is not advertised and nothing was sent"), std::string::npos) << body;
  EXPECT_EQ(mesh.sendCount(), 0) << "nothing went on the air for a job the mesh declined";
  EXPECT_EQ(mesh.logins(), 0);
  EXPECT_EQ(jobs.ran(), 1u);
  EXPECT_EQ(jobs.queueDepth(), 0) << "and the result was posted, so no job is left leased";
  EXPECT_TRUE(fake::followsShapeOf(body, fake::withTheLastMembers(fake::contract("JobResultReport"))));
}

TEST_F(LoopTest, TheObservationBatchIsTheContractsShapeAndKeepsItsClientIdAcrossARetry) {
  // No jobs waiting: the batch is what the pass after the heartbeat has to do.
  server.answerHeartbeat(60, 1, 120, false, platform.clock().now());
  for (uint8_t i = 0; i < mm::kObservationBatchSize; i++) loop.ring().push(advert(i, platform.millis()));

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat

  // The batch is refused once with a 5xx, and the retry is the same batch with the same id.
  server.failWith(fake::FakeUplink::Fault::ServerError, 1);
  ASSERT_TRUE(untilACall());
  ASSERT_EQ(server.observations().size(), 1u);
  const std::string first = server.observations()[0];
  EXPECT_EQ(loop.ring().size(), mm::kObservationBatchSize) << "a batch the server refused is not consumed";

  platform.advanceSeconds(120);
  for (int pass = 0; pass < 4 && server.observations().size() < 2 && untilACall(); pass++) {
  }
  ASSERT_EQ(server.observations().size(), 2u);
  EXPECT_EQ(memberOf(server.observations()[1], "clientId"), memberOf(first, "clientId"))
      << "the same batch is the same client id, or the server would store nothing and the items would go unsent";
  EXPECT_TRUE(fake::followsShapeOf(server.observations()[1], fake::contract("ObservationBatch")));
  EXPECT_EQ(loop.ring().size(), 0u);
  EXPECT_EQ(loop.counters().batches, 1u);
}

// ---------------------------------------------------------------------------------------------
// What the server's answers cost (agent/ServerPolicy.h)

TEST_F(LoopTest, A401HaltsEverythingUntilAPersonFixesIt) {
  linkUp();
  server.failAlways(fake::FakeUplink::Fault::Unauthorized);
  ASSERT_TRUE(untilACall());  // the config call

  EXPECT_TRUE(loop.halted());
  EXPECT_FALSE(loop.online());
  const size_t calls = server.calls().size();
  platform.advanceSeconds(600);
  for (int i = 0; i < 100; i++) loop.loop();
  EXPECT_EQ(server.calls().size(), calls) << "nothing more is sent after a 401";

  // `set meshmaster.token` (or a reboot) is what starts it again.
  server.answerAgain();
  loop.reconfigure();
  platform.advance(10);
  EXPECT_FALSE(loop.halted());
  EXPECT_TRUE(untilACall());
}

TEST_F(LoopTest, A429IsHeldForItsRetryAfterToTheSecond) {
  linkUp();
  ASSERT_TRUE(untilACall());  // config
  server.failWith(fake::FakeUplink::Fault::RateLimited, 1);
  server.setRetryAfter(45);
  ASSERT_TRUE(untilACall());  // the heartbeat, answered 429

  EXPECT_EQ(loop.retrySeconds(), 45u) << "Retry-After's own number, to the second";
  EXPECT_FALSE(loop.online()) << "a server that said *come back in 45 s* has not answered (task p1.3-12)";
  EXPECT_EQ(loop.counters().httpFailures, 0u) << "a 429 is not an http failure (EXIT-NODES §6)";
  EXPECT_EQ(loop.counters().consecutiveFailures, 0u) << "nor one of the twelve the reboot guard counts";
}

TEST_F(LoopTest, A503ThatSaysWhenToComeBackIsBelievedAndNotDoubledPast) {
  linkUp();
  ASSERT_TRUE(untilACall());  // config
  server.failWith(fake::FakeUplink::Fault::ServerError, 1);
  server.setRetryAfter(20);
  ASSERT_TRUE(untilACall());  // the heartbeat, answered 503 with a Retry-After

  EXPECT_LE(loop.retrySeconds(), 20u);
  EXPECT_GE(loop.retrySeconds(), 18u) << "the deploy's own number, not thirty doubling (task p1.2-10)";
  EXPECT_EQ(loop.counters().httpFailures, 1u) << "a 5xx still shows in the counters";
  EXPECT_EQ(loop.counters().consecutiveFailures, 0u);
}

TEST_F(LoopTest, A5xxWithNoRetryAfterBacksOffFromHalfAMinuteWithJitter) {
  linkUp();
  ASSERT_TRUE(untilACall());  // config
  server.failAlways(fake::FakeUplink::Fault::ServerError);
  server.setRetryAfter(0);
  ASSERT_TRUE(untilACall());  // the heartbeat

  EXPECT_EQ(loop.counters().consecutiveFailures, 1u);
  // 30 s plus or minus a quarter (agent/Backoff.h), so a hundred boards drift apart.
  EXPECT_GE(loop.retrySeconds(), 22u);
  EXPECT_LE(loop.retrySeconds(), 38u);

  // The second step is a minute, the third two - and the ceiling is two minutes while the link is
  // proven (the clock came off the network), which is what task p1.2-10 lowered it to.
  uint32_t worst = 0;
  for (int i = 0; i < 8; i++) {
    platform.advanceSeconds(loop.retrySeconds() + 31);
    ASSERT_TRUE(untilACall());
    if (loop.retrySeconds() > worst) worst = loop.retrySeconds();
  }
  EXPECT_LE(worst, static_cast<uint32_t>(mm::kMaxBackoffWhenLinkUpMs / 1000 * 125 / 100))
      << "the proven link's ceiling is two minutes";
  EXPECT_GE(loop.counters().consecutiveFailures, 8u);
  EXPECT_FALSE(loop.online());
}

TEST_F(LoopTest, TwelveUnansweredCallsOverNinetyMinutesWithTheLinkUpAsksThePlatformToReboot) {
  linkUp();
  ASSERT_TRUE(untilACall());  // config
  server.failAlways(fake::FakeUplink::Fault::Unreachable);

  bool asked = false;
  try {
    // Ten minutes between attempts: past every backoff the ceiling allows, so twelve failures
    // are two hours end to end - the hour and a half the guard wants, and the count.
    for (int i = 0; i < 20 && !asked; i++) {
      platform.advanceSeconds(600);
      loop.loop();
    }
  } catch (const fake::FakePlatform::Reboot& reboot) {
    asked = true;
    EXPECT_NE(reboot.why.find("server calls unanswered"), std::string::npos) << reboot.why;
    EXPECT_NE(reboot.why.find("wifi up"), std::string::npos) << reboot.why;
  }
  EXPECT_TRUE(asked) << "the reboot guard never fired; " << loop.counters().consecutiveFailures << " failure(s)";
  EXPECT_GE(loop.counters().consecutiveFailures, mm::kRebootAfterFailures);
  ASSERT_EQ(platform.reboots().size(), 1u) << "asked once, and nothing restarted";
  EXPECT_EQ(platform.selfReboots(), 1u) << "which is the heartbeat's `reboots` counter";
}

TEST_F(LoopTest, TheGuardDoesNotFireWhileTheLinkIsDown) {
  linkUp();
  ASSERT_TRUE(untilACall());  // config
  server.failAlways(fake::FakeUplink::Fault::Unreachable);
  for (int i = 0; i < 6; i++) {
    platform.advanceSeconds(600);
    loop.loop();
  }
  ASSERT_GE(loop.counters().consecutiveFailures, 3u);

  // The link falls over: the loop stops calling at all, so the count stops rising and the guard
  // - which asks for the link to be *up* - cannot fire.
  server.setLinkUp(false);
  const uint32_t failures = loop.counters().consecutiveFailures;
  for (int i = 0; i < 30; i++) {
    platform.advanceSeconds(600);
    loop.loop();
  }
  EXPECT_EQ(loop.counters().consecutiveFailures, failures);
  EXPECT_TRUE(platform.reboots().empty());
}

// ---------------------------------------------------------------------------------------------
// What the console and the panel read of the loop

TEST_F(LoopTest, TheConsoleReportsReadBackWhatTheLoopDid) {
  class Out : public mm::TextOut {
   public:
    void write(const char* text, size_t len) override { out.append(text, len); }
    std::string out;
  };
  wideBudget();
  mesh.setOverheard(41);
  mesh.setAdvertsDropped(2);
  for (uint8_t i = 0; i < mm::kObservationBatchSize; i++) loop.ring().push(advert(i, platform.millis()));
  linkUp();
  for (int pass = 0; pass < 4 && untilACall(); pass++) {
  }

  Out report;
  loop.report(report);
  EXPECT_NE(report.out.find("state     running"), std::string::npos) << report.out;
  EXPECT_NE(report.out.find("heartbeat last "), std::string::npos) << report.out;
  EXPECT_NE(report.out.find("overheard 41"), std::string::npos) << report.out;

  Out errors;
  loop.reportErrors(errors);
  EXPECT_NE(errors.out.find("overheard            41"), std::string::npos) << errors.out;
  EXPECT_NE(errors.out.find("undecodable adverts  2"), std::string::npos) << errors.out;

  char line[200];
  loop.describe(line, sizeof line);
  EXPECT_NE(std::string(line).find("answered"), std::string::npos) << line;
  EXPECT_TRUE(loop.everHeartbeated());
  EXPECT_NE(loop.lastHeartbeatAtEpoch(), 0u);
}

TEST_F(LoopTest, NothingIsSentWhileTheLinkIsDownOrTheTokenIsMissing) {
  server.setLinkUp(false);
  loop.onLinkUp();
  platform.advanceSeconds(60);
  for (int i = 0; i < 50; i++) loop.loop();
  EXPECT_TRUE(server.calls().empty()) << "no link, no call";

  server.setConfigured(false);
  server.setLinkUp(true);
  loop.onLinkUp();
  platform.advanceSeconds(60);
  for (int i = 0; i < 50; i++) loop.loop();
  EXPECT_TRUE(server.calls().empty()) << "no token, no call";
  EXPECT_FALSE(loop.online());
}


// ---------------------------------------------------------------------------------------------
// One wake (task p1.5-18): the same steps, in the same order, inside a budget
//
// `loop()` above is the Heltec. Everything below is `wake()`: what a device that sleeps does
// with one bounded slice of time and energy (proposal 01 parts B and C of the repeater-v2
// design, `spec/EXIT-NODES.md` §6 *An agent that paces itself*, and the Walter's
// `docs/ARCHITECTURE.md` §10). No test here calls `loop()` and none of the tests above calls
// `wake()`, so the two ways of being driven are held apart as well as together.

// The intent of a unit that checks in hourly and has room for a dozen transactions this wake.
mm::WakeIntent hourly(int cap = 12) {
  mm::WakeIntent intent;
  intent.nextCheckInS = 3600;
  intent.maxTransactionsThisWake = cap;
  return intent;
}

// The same intent, with room for more than the one claim a wake made before task p1.20-69.
mm::WakeIntent hourly(int cap, int claims) {
  mm::WakeIntent intent = hourly(cap);
  intent.maxClaimsThisWake = claims;
  return intent;
}

// One trace, leased for half an hour: the cheapest job there is - one transaction, no login and
// no password - which is what a test about **how many claims** a wake makes wants of a job.
std::string trace(long long id) { return fake::Job(id, "trace").leasedUntil(kLease).json(); }

TEST_F(LoopTest, AWakeWithNothingWaitingIsAConfigCallAHeartbeatAndNothingElse) {
  server.answerHeartbeat(60, 1, 3600, false, platform.clock().now());

  const mm::WakeReport first = loop.wake(hourly(), mm::Budget());

  ASSERT_EQ(server.calls().size(), 2u) << "a wake with nothing waiting is two calls";
  EXPECT_EQ(server.calls()[0], "config") << "the first wake of a boot has no config yet";
  EXPECT_EQ(server.calls()[1], "heartbeat");
  EXPECT_EQ(first.config, mm::StepOutcome::Done);
  EXPECT_EQ(first.heartbeat, mm::StepOutcome::Done);
  EXPECT_EQ(first.results, mm::StepOutcome::Skipped);
  EXPECT_EQ(first.claim, mm::StepOutcome::Skipped) << "the heartbeat said no work was waiting";
  EXPECT_EQ(first.jobs, mm::StepOutcome::Skipped);
  EXPECT_EQ(first.observations, mm::StepOutcome::Skipped) << "the ring is empty";
  EXPECT_STREQ(first.why, "");
  EXPECT_EQ(first.acceptedIntervalS, 3600) << "the reply's pollIntervalS is what the caller sleeps by";
  EXPECT_EQ(first.serverTime, kNow);
  EXPECT_EQ(first.sleepAtLeastS, 0u);
  EXPECT_EQ(first.transactionsSpent, 0) << "nothing went on the air";
  EXPECT_FALSE(first.halted);
  EXPECT_FALSE(first.rebootWanted);
  EXPECT_EQ(loop.counters().heartbeats, 1u);

  // The second wake of the same boot asks for no config: this uplink has one. A device that
  // deep-sleeps loses the object with its RAM and asks again on the next boot, which is what
  // "the config if stale" means for something that sleeps.
  const mm::WakeReport again = loop.wake(hourly(), mm::Budget());
  EXPECT_EQ(again.config, mm::StepOutcome::Skipped);
  EXPECT_EQ(again.heartbeat, mm::StepOutcome::Done);
  EXPECT_EQ(server.configCalls(), 1);
}

TEST_F(LoopTest, TheWakesHeartbeatCarriesTheIntentAndTheReplysIntervalIsTheAcceptedOne) {
  // The server accepted a quarter of an hour where the agent asked for one (AgentLimits clamps
  // rather than refuses, meshmaster.dk's p4.14-120), and says so in `pollIntervalS`.
  server.answerHeartbeat(60, 1, 900, false, platform.clock().now());

  const mm::WakeReport report = loop.wake(hourly(6), mm::Budget());

  ASSERT_EQ(server.heartbeats().size(), 1u);
  const std::string hb = server.heartbeats()[0];
  EXPECT_NE(hb.find("\"nextCheckInS\":3600"), std::string::npos) << hb;
  EXPECT_NE(hb.find("\"maxTransactionsThisWake\":6"), std::string::npos) << hb;
  EXPECT_TRUE(fake::followsShapeOf(hb, withTheAccessList(fake::contract("AgentHeartbeat")))) << hb;
  EXPECT_EQ(report.acceptedIntervalS, 900) << "the accepted proposal, and never 30 or 120";
}

TEST_F(LoopTest, TheHeltecsHeartbeatCarriesNeitherOfTheTwoWakeFields) {
  // The other half of the same rule: `loop()` sets no intent, so an agent that proposes nothing
  // writes the bytes it wrote before meshmaster.dk's task 120 (test_envelopes holds them against
  // the fixture).
  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  ASSERT_EQ(server.heartbeats().size(), 1u);
  EXPECT_EQ(server.heartbeats()[0].find("nextCheckInS"), std::string::npos) << server.heartbeats()[0];
  EXPECT_EQ(server.heartbeats()[0].find("maxTransactionsThisWake"), std::string::npos) << server.heartbeats()[0];
}

// ---------------------------------------------------------------------------------------------
// The observer in the heartbeat (task p1.7-28; meshmaster.dk's D-46 and its task p4.17-140)
//
// The loop knows nothing about brokers, topics or keys: a consumer that publishes every packet
// it hears to the community's MQTT maps hands it an `IHeartbeatObserver`, and the loop asks that
// at every heartbeat and writes whatever it says. These tests are the seam, not the dialect -
// the bytes are test/test_envelopes', the board's own answer is src/observer/Observer.cpp's.

// A provider as thin as the interface allows: it answers what the test told it to, and counts
// how often it was asked. The strings are its own, which is the contract (the loop copies none).
class FakeObserverProvider : public mm::IHeartbeatObserver {
 public:
  bool describeObserver(mm::HeartbeatObserver& out) override {
    asked++;
    if (!on) return false;
    slots[0].slot = 1;
    slots[0].preset = "meshview";
    slots[0].host = "wss://mqtt.meshview.dk:443/mqtt";
    slots[0].state = state;
    slots[0].since = since;
    slots[0].published = published;
    slots[0].dropped = 0;
    slots[1].slot = 2;
    slots[1].state = "off";
    out.iata = "AAR";
    out.hasSlots = true;
    out.slots = slots;
    out.slotCount = 2;
    return true;
  }

  bool on = true;
  int asked = 0;
  const char* state = "connected";
  uint32_t since = 0;
  long long published = 0;
  mm::HeartbeatObserverSlot slots[2];
};

// A consumer's own counters (task p1.32-94): this library knows neither name and writes both
// after its own six, in the same `errors` object.
struct FakeExtraCounters : public mm::IExtraCounters {
  int asked = 0;
  int count = 2;
  long long gaveWay = 2;
  long long errors = 11;

  int fillCounters(mm::ExtraCounter* out, int cap) override {
    asked++;
    if (out == nullptr || cap < 2) return 0;
    out[0].name = "observerGaveWay";
    out[0].value = gaveWay;
    out[0].note = "times a broker slot closed so the uplink could have the heap";
    out[1].name = "observerErrors";
    out[1].value = errors;
    out[1].note = nullptr;
    return count;
  }
};

TEST_F(LoopTest, AConsumersOwnCountersGoAfterTheSixAndAreAskedAtEachHeartbeat) {
  FakeExtraCounters counters;
  loop.setExtraCounters(&counters);

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  ASSERT_EQ(server.heartbeats().size(), 1u);
  EXPECT_EQ(counters.asked, 1) << "asked once per heartbeat";
  const std::string errors = memberOf(server.heartbeats()[0], "errors");
  EXPECT_NE(errors.find("\"reboots\":0,\"observerGaveWay\":2,\"observerErrors\":11}"), std::string::npos)
      << "the two go after the six, in that order: " << errors;

  // The next heartbeat asks again and takes the answer as it is then.
  counters.gaveWay = 3;
  while (server.heartbeats().size() < 2 && untilACall()) {
  }
  ASSERT_EQ(server.heartbeats().size(), 2u);
  EXPECT_EQ(counters.asked, 2);
  EXPECT_NE(memberOf(server.heartbeats()[1], "errors").find("\"observerGaveWay\":3"), std::string::npos);

  // And `errors` at the console lists them, by the same names and with the note the provider
  // gave - or "this board's own" for one that gave none.
  class Out : public mm::TextOut {
   public:
    void write(const char* text, size_t len) override { out.append(text, len); }
    std::string out;
  };
  Out report;
  loop.reportErrors(report);
  EXPECT_NE(report.out.find("observerGaveWay      3  (times a broker slot closed so the uplink could have the heap)"),
            std::string::npos)
      << report.out;
  EXPECT_NE(report.out.find("observerErrors       11  (this board's own)"), std::string::npos) << report.out;
}

TEST_F(LoopTest, AConsumerThatGivesNoCountersSendsTheSixItAlwaysSent) {
  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  ASSERT_EQ(server.heartbeats().size(), 1u);
  const std::string errors = memberOf(server.heartbeats()[0], "errors");
  EXPECT_EQ(errors.find("observer"), std::string::npos) << errors;
  int members = 0;
  for (size_t at = errors.find(':'); at != std::string::npos; at = errors.find(':', at + 1)) members++;
  EXPECT_EQ(mm::kHeartbeatCounters, members) << errors;

  // ...and a provider that answers none is the same body again.
  FakeExtraCounters none;
  none.count = 0;
  loop.setExtraCounters(&none);
  while (server.heartbeats().size() < 2 && untilACall()) {
  }
  ASSERT_EQ(server.heartbeats().size(), 2u);
  EXPECT_EQ(memberOf(server.heartbeats()[1], "errors").find("observer"), std::string::npos);
  EXPECT_EQ(none.asked, 1);
}

TEST_F(LoopTest, AHeartbeatWithNoObserverProviderIsTheHeartbeatItAlwaysWas) {
  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  ASSERT_EQ(server.heartbeats().size(), 1u);
  const std::string hb = server.heartbeats()[0];
  EXPECT_EQ(hb.find("observer"), std::string::npos) << hb;
  EXPECT_TRUE(fake::followsShapeOf(hb, withTheAccessList(fake::contract("AgentHeartbeatNoWake")))) << hb;
}

TEST_F(LoopTest, AProvidersObjectGoesIntoTheHeartbeatAndIsAskedAgainAtEachOne) {
  FakeObserverProvider provider;
  provider.state = "connected";
  provider.since = kNow - 118;
  provider.published = 1420;
  loop.setHeartbeatObserver(&provider);

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  ASSERT_EQ(server.heartbeats().size(), 1u);
  const std::string hb = server.heartbeats()[0];
  EXPECT_EQ(provider.asked, 1) << "asked once per heartbeat, and only at a heartbeat";
  EXPECT_TRUE(fake::followsShapeOf(hb, withTheAccessList(fake::contract("AgentHeartbeatObserver")))) << hb;
  const std::string observer = memberOf(hb, "observer");
  EXPECT_NE(observer.find("\"iata\":\"AAR\""), std::string::npos) << observer;
  EXPECT_NE(observer.find("\"slot\":1"), std::string::npos) << observer;
  EXPECT_NE(observer.find("\"state\":\"connected\""), std::string::npos) << observer;
  EXPECT_NE(observer.find("\"published\":1420"), std::string::npos) << observer;
  EXPECT_NE(observer.find("\"state\":\"off\""), std::string::npos) << "the second slot, empty";

  // The next heartbeat asks again and takes the answer as it is then: a slot that has gone to
  // backing-off is a slot the exit node's page shows backing off within one poll interval.
  provider.state = "backing-off";
  provider.published = 1431;
  while (server.heartbeats().size() < 2 && untilACall()) {
  }
  ASSERT_EQ(server.heartbeats().size(), 2u);
  EXPECT_EQ(provider.asked, 2) << "once per heartbeat, and nothing else of the loop asks";
  const std::string again = memberOf(server.heartbeats()[1], "observer");
  EXPECT_NE(again.find("\"state\":\"backing-off\""), std::string::npos) << again;
  EXPECT_NE(again.find("\"published\":1431"), std::string::npos) << again;
}

// A provider that answers false is the observer having been turned off between two heartbeats -
// `set mqtt1.preset none` on the console - and the member is left out exactly as it is for a
// consumer that never had one. Nothing else of the body moves with it.
TEST_F(LoopTest, AProviderThatSaysNoLeavesTheMemberOutAndMovesNothingElse) {
  FakeObserverProvider provider;
  loop.setHeartbeatObserver(&provider);
  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  ASSERT_EQ(server.heartbeats().size(), 1u);
  const std::string with = server.heartbeats()[0];
  EXPECT_NE(with.find("\"observer\""), std::string::npos) << with;

  provider.on = false;
  while (server.heartbeats().size() < 2 && untilACall()) {
  }
  ASSERT_EQ(server.heartbeats().size(), 2u);
  const std::string without = server.heartbeats()[1];
  EXPECT_EQ(without.find("observer"), std::string::npos) << without;
  // And nothing else of the body moved: the same members in the same order, less the one. The
  // values cannot be compared - `at` is a later second and the counters are a later reading -
  // but a field that appeared or moved with the observer would show up here.
  std::vector<std::string> members = membersLessTheAccessList(with);
  ASSERT_FALSE(members.empty());
  EXPECT_EQ(members.back(), "observer") << "the observer is the record's last member";
  members.pop_back();
  EXPECT_EQ(members, membersLessTheAccessList(without));
}

// ---------------------------------------------------------------------------------------------
// The update in the heartbeat, the ask in its reply, and the result's post (task p1.15-61;
// meshmaster.dk's task p4.42-244)
//
// The loop knows nothing about slots, releases, signatures or trials: a consumer that can be
// updated from the server hands it an `IUpdateProvider`, and the loop carries three things
// between it and the server - the member it writes, the ask it reads, and the one result it
// posts - and decides none of them. These tests are the seam, not the machine: the machine is
// test/test_update_ask's and the bytes are test/test_envelopes'.

// A provider as thin as the interface allows: it answers what the test told it to and writes down
// everything the loop handed it.
class FakeUpdateProvider : public mm::IUpdateProvider {
 public:
  bool describeUpdate(mm::HeartbeatUpdate& out) override {
    asked++;
    if (!canBeUpdated) return false;
    out.table = table;
    out.hasAsk = hasAsk;
    out.id = id;
    out.step = step;
    return true;
  }

  void onUpdateAsk(const mm::UpdateAsk& ask) override { asks.push_back(ask); }

  void onHeartbeatAnswered(const mm::HeartbeatUpdate& posted) override {
    answered++;
    lastAnsweredStep = posted.step == nullptr ? "" : posted.step;
    lastAnsweredId = posted.hasAsk ? posted.id : 0;
  }

  bool resultToPost(long long& outId, const char*& body, size_t& len) override {
    if (!resultWaits) return false;
    outId = id;
    body = result.c_str();
    len = result.size();
    return true;
  }

  void onResultPosted(long long postedId, bool taken, bool notFound) override {
    posted.push_back({postedId, taken, notFound});
    if (taken || notFound) resultWaits = false;
  }

  bool holdsJobs() const override { return holds; }

  struct Posted {
    long long id;
    bool taken;
    bool notFound;
  };

  bool canBeUpdated = true;
  const char* table = "two";
  bool hasAsk = false;
  long long id = 17;
  const char* step = nullptr;
  bool holds = false;
  bool resultWaits = false;
  std::string result = R"({"outcome":"committed","fromVersion":"0.7.2","toVersion":"0.8.0","journal":[]})";

  int asked = 0;
  int answered = 0;
  std::string lastAnsweredStep;
  long long lastAnsweredId = 0;
  std::vector<mm::UpdateAsk> asks;
  std::vector<Posted> posted;
};

TEST_F(LoopTest, AHeartbeatWithNoUpdateProviderIsTheHeartbeatItAlwaysWas) {
  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  ASSERT_EQ(server.heartbeats().size(), 1u);
  const std::string hb = server.heartbeats()[0];
  EXPECT_EQ(hb.find("update"), std::string::npos) << hb;
  EXPECT_TRUE(fake::followsShapeOf(hb, withTheAccessList(fake::contract("AgentHeartbeatNoWake")))) << hb;

  // And a reply that carries an ask is read by nobody and breaks nothing: a consumer that cannot
  // be updated takes the rest of the reply as it always did.
  server.askForAnUpdate(17, 9);
  while (server.heartbeats().size() < 2 && untilACall()) {
  }
  ASSERT_EQ(server.heartbeats().size(), 2u);
  EXPECT_TRUE(server.updateResults().empty());
}

TEST_F(LoopTest, AProvidersMemberGoesIntoTheHeartbeatAndTheAskInTheReplyGoesToTheProvider) {
  FakeUpdateProvider provider;
  provider.table = "one";
  loop.setUpdateProvider(&provider);
  server.askForAnUpdate(17, 9);

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  ASSERT_EQ(server.heartbeats().size(), 1u);
  const std::string hb = server.heartbeats()[0];
  EXPECT_EQ(provider.asked, 1) << "asked once per heartbeat, and only at a heartbeat";
  EXPECT_NE(hb.find("\"update\":{\"table\":\"one\"}"), std::string::npos) << hb;

  // The ask arrives as it came, and the loop decided nothing about it.
  ASSERT_EQ(provider.asks.size(), 1u);
  EXPECT_EQ(provider.asks[0].id, 17);
  EXPECT_EQ(provider.asks[0].releaseId, 9);
  EXPECT_STREQ(provider.asks[0].product, "twinoak-exitnode-firmware");
  EXPECT_STREQ(provider.asks[0].version, "0.8.0");
  EXPECT_STREQ(provider.asks[0].base, "/agent/v1/firmware/9");
  EXPECT_EQ(provider.asks[0].size, 1432000u);

  // And the member the loop wrote is handed back when that heartbeat was answered, which is how a
  // trial's third condition can be *a heartbeat that said `proving`* without this library knowing
  // there is a trial.
  EXPECT_EQ(provider.answered, 1);
  EXPECT_EQ(provider.lastAnsweredId, 0) << "nothing was in hand at that heartbeat";

  // The next heartbeat asks again and takes the answer as it is then.
  provider.table = "two";
  provider.hasAsk = true;
  provider.step = "proving";
  while (server.heartbeats().size() < 2 && untilACall()) {
  }
  ASSERT_EQ(server.heartbeats().size(), 2u);
  const std::string again = server.heartbeats()[1];
  EXPECT_NE(again.find("\"update\":{\"table\":\"two\",\"id\":17,\"step\":\"proving\"}"), std::string::npos)
      << again;
  EXPECT_EQ(provider.answered, 2);
  EXPECT_EQ(provider.lastAnsweredStep, "proving");
  EXPECT_EQ(provider.lastAnsweredId, 17);
  // The same ask came again, and the loop handed it over again: what is new is the provider's to
  // decide, because only it knows what it has in hand.
  EXPECT_EQ(provider.asks.size(), 2u);
}

// A provider that answers false is a build with no release key: the member is left out exactly as
// it is for a consumer that never had one, and nothing else of the body moves with it.
TEST_F(LoopTest, AnUpdateProviderThatSaysNoLeavesTheMemberOutAndMovesNothingElse) {
  FakeUpdateProvider provider;
  loop.setUpdateProvider(&provider);
  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  ASSERT_EQ(server.heartbeats().size(), 1u);
  const std::string with = server.heartbeats()[0];
  EXPECT_NE(with.find("\"update\""), std::string::npos) << with;

  provider.canBeUpdated = false;
  while (server.heartbeats().size() < 2 && untilACall()) {
  }
  ASSERT_EQ(server.heartbeats().size(), 2u);
  const std::string without = server.heartbeats()[1];
  EXPECT_EQ(without.find("update"), std::string::npos) << without;
  EXPECT_EQ(provider.answered, 1) << "a heartbeat that carried no member is not handed back";

  std::vector<std::string> members = membersLessTheAccessList(with);
  ASSERT_FALSE(members.empty());
  EXPECT_EQ(members.back(), "update") << "the update is the record's last member";
  members.pop_back();
  EXPECT_EQ(members, membersLessTheAccessList(without));
}

// Deliverable 6: the result goes out at each heartbeat's turn until the server takes it.
TEST_F(LoopTest, TheResultIsPostedAtEachHeartbeatsTurnUntilItIsTaken) {
  FakeUpdateProvider provider;
  provider.resultWaits = true;
  loop.setUpdateProvider(&provider);
  server.failUpdateResults(fake::FakeUplink::Fault::Unreachable, 2);

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  while (server.updateResults().size() < 3 && untilACall()) {
  }
  ASSERT_EQ(server.updateResults().size(), 3u);
  EXPECT_EQ(server.updateResults()[0].first, 17);
  EXPECT_EQ(server.updateResults()[0].second, provider.result) << "the bytes the provider gave, unchanged";
  ASSERT_EQ(provider.posted.size(), 3u);
  EXPECT_FALSE(provider.posted[0].taken);
  EXPECT_FALSE(provider.posted[0].notFound);
  EXPECT_TRUE(provider.posted[2].taken);

  // And then no more: the result was taken and the provider stopped offering it.
  const size_t taken = server.updateResults().size();
  for (int i = 0; i < 20 && untilACall(); i++) {
  }
  EXPECT_EQ(server.updateResults().size(), taken);

  // The post goes **after** the heartbeat that armed it and before any claim, which is the order
  // of one pass: nothing is said about an update that the heartbeat has not already carried.
  const std::vector<std::string>& calls = server.calls();
  const auto heartbeat = std::find(calls.begin(), calls.end(), "heartbeat");
  const auto result = std::find(calls.begin(), calls.end(), "update-result");
  ASSERT_NE(heartbeat, calls.end());
  ASSERT_NE(result, calls.end());
  EXPECT_LT(heartbeat - calls.begin(), result - calls.begin());
}

// The one 404 stops it, and it is not a failure: the loop does not back off over it.
TEST_F(LoopTest, AResultAnsweredWithTheOneFourOhFourIsNotPostedAgain) {
  FakeUpdateProvider provider;
  provider.resultWaits = true;
  loop.setUpdateProvider(&provider);
  server.failUpdateResults(fake::FakeUplink::Fault::NotFound, 1);

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  while (server.updateResults().empty() && untilACall()) {
  }
  ASSERT_EQ(server.updateResults().size(), 1u);
  ASSERT_EQ(provider.posted.size(), 1u);
  EXPECT_FALSE(provider.posted[0].taken);
  EXPECT_TRUE(provider.posted[0].notFound);
  EXPECT_EQ(loop.counters().httpFailures, 0u) << "the one 404 is an answer, not a failure to count";
  EXPECT_EQ(loop.retrySeconds(), 0u) << "and it earns no backoff";

  for (int i = 0; i < 20 && untilACall(); i++) {
  }
  EXPECT_EQ(server.updateResults().size(), 1u);
}

// ---------------------------------------------------------------------------------------------
// The settings in the heartbeat, the member of its reply, and the two posts (task p1.25-77)
//
// The same seam as the update's above, one deliverable wider: a consumer whose settings can be set
// from the server hands the loop an `ISettingsProvider`, and the loop carries four things between
// it and the server - the member it writes, the member of the reply it reads, the report it posts
// and the result it posts - and decides none of them. These cases are the seam, not a table of
// keys: the table is task p1.25-78's and the bytes are test/test_envelopes'.

namespace {

// A provider as thin as the interface allows: it answers what the test told it to and writes down
// everything the loop handed it - **including every value of every ask**, which is what
// deliverable 3's case then looks for everywhere else.
class FakeSettingsProvider : public mm::ISettingsProvider {
 public:
  bool describeSettings(mm::HeartbeatSettings& out) override {
    asked++;
    if (!canBeSet) return false;
    out.revision = revision;
    out.hasAsk = hasAsk;
    out.id = id;
    return true;
  }

  void onSettingsReply(const mm::SettingsReply& reply) override {
    Seen seen;
    seen.report = reply.report;
    seen.hasAsk = reply.hasAsk;
    if (reply.hasAsk) {
      seen.id = reply.ask.id;
      seen.truncated = reply.ask.truncated;
      for (int i = 0; i < reply.ask.count; i++) {
        const char* value = reply.ask.keys->value(i);
        seen.keys.emplace_back(reply.ask.keys->key(i), value == nullptr ? std::string("<unset>") : value);
      }
    }
    replies.push_back(seen);
    // What is new is the provider's to decide, and a real one decides this: a report the server
    // named a field in will not do, and nothing of this board has changed since, so it is not
    // offered again as it stands however often the server asks.
    if (reply.report && !wasRefused) reportWaits = true;
  }

  bool reportToPost(mm::SettingsReport& out) override {
    if (!reportWaits) return false;
    out.revision = revision;
    out.keys = &keys;
    return true;
  }

  void onReportPosted(bool taken, bool refused) override {
    reportsPosted.push_back({taken, refused});
    if (taken || refused) reportWaits = false;
    if (refused) wasRefused = true;
  }

  bool resultToPost(long long& outId, mm::SettingsResult& out) override {
    if (!resultWaits) return false;
    outId = id;
    out.outcome = "applied";
    out.revision = revision;
    return true;
  }

  void onSettingsResultPosted(long long postedId, bool taken, bool notFound) override {
    resultsPosted.push_back({postedId, taken, notFound});
    if (taken || notFound) resultWaits = false;
  }

  // The table of keys this provider enumerates, which the loop writes the bytes of. One key, so
  // that what a case measures is the seam and not the size of a table.
  class OneKey : public mm::SettingsKeys {
   public:
    int count() const override { return many ? mm::kMaxSettingsKeys : 1; }
    bool at(int i, mm::SettingDescription& out) const override {
      if (i >= count()) return false;
      out.key = "display.timeout";
      out.kind = "integer";
      out.value = "600";
      out.fallback = "0";
      out.help = "seconds the OLED stays lit after a button press, 0..86400; 0 never turns it off";
      out.hasMin = true;
      out.min = 0;
      out.hasMax = true;
      out.max = 86400;
      return true;
    }
    bool many = false;
  };

  struct Seen {
    bool report = false;
    bool hasAsk = false;
    long long id = 0;
    bool truncated = false;
    std::vector<std::pair<std::string, std::string>> keys;
  };
  struct Posted {
    bool taken;
    bool refused;
  };
  struct PostedResult {
    long long id;
    bool taken;
    bool notFound;
  };

  bool canBeSet = true;
  const char* revision = "7";
  bool hasAsk = false;
  long long id = 12;
  bool reportWaits = false;
  bool resultWaits = false;
  bool wasRefused = false;
  OneKey keys;

  int asked = 0;
  std::vector<Seen> replies;
  std::vector<Posted> reportsPosted;
  std::vector<PostedResult> resultsPosted;
};

// The `set` array of the contract fixture's own ask: three keys, the third with no value, which is
// *unset it*.
const char* const kThreeKeys =
    R"([{"key":"display.timeout","value":"600"},{"key":"mqtt1.password","value":"mqtt-pw-sample"},)"
    R"({"key":"log.frames"}])";

}  // namespace

// Every consumer whose settings are its console's: no member, nothing read, nothing posted - and
// the body does not move by a byte. The server's own rule is what makes that safe, and this is the
// half of it this end owes.
TEST_F(LoopTest, AHeartbeatWithNoSettingsProviderIsTheHeartbeatItAlwaysWas) {
  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  ASSERT_EQ(server.heartbeats().size(), 1u);
  const std::string hb = server.heartbeats()[0];
  EXPECT_EQ(hb.find("settings"), std::string::npos) << hb;
  EXPECT_TRUE(fake::followsShapeOf(hb, withTheAccessList(fake::contract("AgentHeartbeatNoWake")))) << hb;

  // And a reply that carries the member - which this server would never send such a board - is
  // read by nobody and breaks nothing: the rest of the reply is taken as it always was.
  server.answerSettings(true, 12, kThreeKeys, true);
  while (server.heartbeats().size() < 2 && untilACall()) {
  }
  ASSERT_EQ(server.heartbeats().size(), 2u);
  EXPECT_TRUE(server.settingsReports().empty());
  EXPECT_TRUE(server.settingsResults().empty());
  EXPECT_EQ(loop.counters().httpFailures, 0u);
}

// The member goes out, and the member of the reply comes back to the provider as it came - the
// same ask again included, because what is new is the provider's to decide.
TEST_F(LoopTest, AProvidersMemberGoesIntoTheHeartbeatAndTheReplysGoesToTheProvider) {
  FakeSettingsProvider provider;
  mm::SettingsAskKeys store;
  char body[4096];
  loop.setSettingsProvider(&provider, &store, body, sizeof body);
  server.answerSettings(true, 12, kThreeKeys);

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  ASSERT_EQ(server.heartbeats().size(), 1u);
  EXPECT_EQ(provider.asked, 1) << "asked once per heartbeat, and only at a heartbeat";
  EXPECT_NE(server.heartbeats()[0].find("\"settings\":{\"revision\":\"7\"}"), std::string::npos)
      << server.heartbeats()[0];

  // The member arrived as it came, and the loop decided nothing about it.
  ASSERT_EQ(provider.replies.size(), 1u);
  EXPECT_TRUE(provider.replies[0].report);
  ASSERT_TRUE(provider.replies[0].hasAsk);
  EXPECT_EQ(provider.replies[0].id, 12);
  EXPECT_FALSE(provider.replies[0].truncated);
  ASSERT_EQ(provider.replies[0].keys.size(), 3u);
  EXPECT_EQ(provider.replies[0].keys[0].first, "display.timeout");
  EXPECT_EQ(provider.replies[0].keys[0].second, "600");
  EXPECT_EQ(provider.replies[0].keys[2].first, "log.frames");
  EXPECT_EQ(provider.replies[0].keys[2].second, "<unset>") << "an absent value is *unset it*";

  // The store is wiped the moment the provider has had it: nothing of an ask outlives the call.
  EXPECT_EQ(store.count, 0);
  EXPECT_EQ(std::string(store.text, sizeof store.text).find("mqtt-pw-sample"), std::string::npos);

  // The next heartbeat says the ask is in hand, and the same ask comes again and is handed over
  // again.
  provider.hasAsk = true;
  provider.reportWaits = false;
  while (server.heartbeats().size() < 2 && untilACall()) {
  }
  ASSERT_EQ(server.heartbeats().size(), 2u);
  EXPECT_NE(server.heartbeats()[1].find("\"settings\":{\"revision\":\"7\",\"id\":12}"), std::string::npos)
      << server.heartbeats()[1];
  EXPECT_EQ(provider.replies.size(), 2u);
  EXPECT_EQ(provider.replies[1].id, 12);
}

// A provider that answers false is a board whose settings are its console's after all: the member
// is left out exactly as it is for a consumer that never had one, and nothing else of the body
// moves with it.
TEST_F(LoopTest, ASettingsProviderThatSaysNoLeavesTheMemberOutAndMovesNothingElse) {
  FakeSettingsProvider provider;
  mm::SettingsAskKeys store;
  char body[4096];
  loop.setSettingsProvider(&provider, &store, body, sizeof body);
  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  ASSERT_EQ(server.heartbeats().size(), 1u);
  const std::string with = server.heartbeats()[0];
  EXPECT_NE(with.find("\"settings\""), std::string::npos) << with;

  provider.canBeSet = false;
  while (server.heartbeats().size() < 2 && untilACall()) {
  }
  ASSERT_EQ(server.heartbeats().size(), 2u);
  const std::string without = server.heartbeats()[1];
  EXPECT_EQ(without.find("settings"), std::string::npos) << without;

  std::vector<std::string> members = membersLessTheAccessList(with);
  ASSERT_FALSE(members.empty());
  EXPECT_EQ(members.back(), "settings") << "the settings are the record's last member";
  members.pop_back();
  EXPECT_EQ(members, membersLessTheAccessList(without));
}

// Deliverable 6: the report goes out when the reply wants one, and not again once the server has
// taken it - the provider stops offering it, which is the only thing that stops it.
TEST_F(LoopTest, TheReportGoesOutWhenTheReplyWantsOneAndNotAgain) {
  FakeSettingsProvider provider;
  mm::SettingsAskKeys store;
  char body[4096];
  loop.setSettingsProvider(&provider, &store, body, sizeof body);
  server.answerSettings(true, 0, "");

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  while (server.settingsReports().empty() && untilACall()) {
  }
  ASSERT_EQ(server.settingsReports().size(), 1u);
  // The bytes the library wrote from what the provider enumerated: the provider owns no JSON.
  EXPECT_EQ(server.settingsReports()[0].rfind("{\"revision\":\"7\",\"keys\":[{\"key\":\"display.timeout\"", 0),
            0u)
      << server.settingsReports()[0];
  ASSERT_EQ(provider.reportsPosted.size(), 1u);
  EXPECT_TRUE(provider.reportsPosted[0].taken);
  EXPECT_FALSE(provider.reportsPosted[0].refused);

  // The post goes **after** the heartbeat that armed it: nothing is said about settings that the
  // heartbeat has not already asked for.
  const std::vector<std::string>& calls = server.calls();
  const auto heartbeat = std::find(calls.begin(), calls.end(), "heartbeat");
  const auto report = std::find(calls.begin(), calls.end(), "settings-report");
  ASSERT_NE(heartbeat, calls.end());
  ASSERT_NE(report, calls.end());
  EXPECT_LT(heartbeat - calls.begin(), report - calls.begin());

  // And then no more. The server holds the report of the revision the heartbeat names now, so its
  // member stops asking - and nothing of this board posts a report nobody asked for.
  server.answerSettings(false, 0, "");
  for (int i = 0; i < 20 && untilACall(); i++) {
  }
  EXPECT_EQ(server.settingsReports().size(), 1u);
  // Every reply was handed over all the same, asking or not: the member said something each time.
  EXPECT_GT(provider.replies.size(), 1u);
}

// A post that did not go through is tried again at the next heartbeat's turn, and not in a loop of
// its own.
TEST_F(LoopTest, AReportThatDidNotGoThroughIsPostedAgainAtTheNextHeartbeat) {
  FakeSettingsProvider provider;
  mm::SettingsAskKeys store;
  char body[4096];
  loop.setSettingsProvider(&provider, &store, body, sizeof body);
  server.answerSettings(true, 0, "");
  server.failSettingsReports(fake::FakeUplink::Fault::Unreachable, 2);

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  while (server.settingsReports().size() < 3 && untilACall()) {
  }
  ASSERT_EQ(server.settingsReports().size(), 3u);
  EXPECT_EQ(server.settingsReports()[0], server.settingsReports()[2]) << "the same bytes each time";
  ASSERT_EQ(provider.reportsPosted.size(), 3u);
  EXPECT_FALSE(provider.reportsPosted[0].taken);
  EXPECT_FALSE(provider.reportsPosted[0].refused);
  EXPECT_TRUE(provider.reportsPosted[2].taken);

  // One post per heartbeat's turn: every try is after a heartbeat of its own.
  int heartbeats = 0;
  int reports = 0;
  for (const std::string& call : server.calls()) {
    if (call == "heartbeat") heartbeats++;
    if (call == "settings-report") {
      reports++;
      EXPECT_LE(reports, heartbeats) << "a report went out that no heartbeat had armed";
    }
  }
}

// The 400 is an answer and not a failure: the server named a field, stored nothing, and the same
// bytes again would earn the same answer - so the provider hears it and the loop does not back
// off.
TEST_F(LoopTest, AReportTheServerWouldNotStoreIsAnAnswerAndNotAFailure) {
  FakeSettingsProvider provider;
  mm::SettingsAskKeys store;
  char body[4096];
  loop.setSettingsProvider(&provider, &store, body, sizeof body);
  server.answerSettings(true, 0, "");
  server.failSettingsReports(fake::FakeUplink::Fault::BadRequest, 1);

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  while (server.settingsReports().empty() && untilACall()) {
  }
  ASSERT_EQ(server.settingsReports().size(), 1u);
  ASSERT_EQ(provider.reportsPosted.size(), 1u);
  EXPECT_FALSE(provider.reportsPosted[0].taken);
  EXPECT_TRUE(provider.reportsPosted[0].refused);
  EXPECT_EQ(loop.counters().httpFailures, 0u) << "the 400 is an answer, not a failure to count";
  EXPECT_EQ(loop.retrySeconds(), 0u) << "and it earns no backoff";

  // The server goes on asking - it holds no report of this revision and never will of these bytes
  // - and the board posts none: the provider heard the answer and decides, which is the whole
  // reason it is told.
  for (int i = 0; i < 20 && untilACall(); i++) {
  }
  EXPECT_EQ(server.settingsReports().size(), 1u) << "the provider stopped offering it";
  EXPECT_GT(provider.replies.size(), 1u) << "and the server did keep asking";
}

// Deliverable 6: a result posted, taken - and it goes **before** the report, because the server
// gives an ask an hour to be answered and asks for a report at every heartbeat until one comes.
TEST_F(LoopTest, TheResultOfAnAskGoesBeforeTheReportAndIsPostedUntilItIsTaken) {
  FakeSettingsProvider provider;
  provider.resultWaits = true;
  mm::SettingsAskKeys store;
  char body[4096];
  loop.setSettingsProvider(&provider, &store, body, sizeof body);
  server.answerSettings(true, 0, "");
  server.failSettingsResults(fake::FakeUplink::Fault::Unreachable, 1);

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  while (server.settingsResults().size() < 2 && untilACall()) {
  }
  ASSERT_EQ(server.settingsResults().size(), 2u);
  EXPECT_EQ(server.settingsResults()[0].first, 12);
  EXPECT_EQ(server.settingsResults()[0].second, "{\"outcome\":\"applied\",\"revision\":\"7\"}")
      << "the bytes the library wrote from what the provider said";
  ASSERT_EQ(provider.resultsPosted.size(), 2u);
  EXPECT_FALSE(provider.resultsPosted[0].taken);
  EXPECT_TRUE(provider.resultsPosted[1].taken);

  // The report the same reply asked for waited its turn behind it, and went after.
  while (server.settingsReports().empty() && untilACall()) {
  }
  ASSERT_EQ(server.settingsReports().size(), 1u);
  const std::vector<std::string>& calls = server.calls();
  const auto result = std::find(calls.begin(), calls.end(), "settings-result");
  const auto report = std::find(calls.begin(), calls.end(), "settings-report");
  ASSERT_NE(result, calls.end());
  ASSERT_NE(report, calls.end());
  EXPECT_LT(result - calls.begin(), report - calls.begin());
}

// The one 404 stops it, and it is not a failure: an id that is not this exit node's, or is no ask
// at all, is something the server has told the board definitely.
TEST_F(LoopTest, ASettingsResultAnsweredWithTheOneFourOhFourIsNotPostedAgain) {
  FakeSettingsProvider provider;
  provider.resultWaits = true;
  mm::SettingsAskKeys store;
  char body[4096];
  loop.setSettingsProvider(&provider, &store, body, sizeof body);
  server.failSettingsResults(fake::FakeUplink::Fault::NotFound, 1);

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  while (server.settingsResults().empty() && untilACall()) {
  }
  ASSERT_EQ(server.settingsResults().size(), 1u);
  ASSERT_EQ(provider.resultsPosted.size(), 1u);
  EXPECT_FALSE(provider.resultsPosted[0].taken);
  EXPECT_TRUE(provider.resultsPosted[0].notFound);
  EXPECT_EQ(loop.counters().httpFailures, 0u) << "the one 404 is an answer, not a failure to count";
  EXPECT_EQ(loop.retrySeconds(), 0u) << "and it earns no backoff";

  for (int i = 0; i < 20 && untilACall(); i++) {
  }
  EXPECT_EQ(server.settingsResults().size(), 1u);
}

// Deliverable 3: a secret's value passes through and stays nowhere. A marked value goes through an
// ask, and then the log, every result this board kept, and the image a sleep keeps are read for
// it. The provider has it - it was handed over - and nothing else does.
TEST_F(LoopTest, ASecretsValueIsInNoLogLineNoKeptResultAndNoKeptImage) {
  static const char* const kMarked = "s3cr3t-mark-7f2a";
  FakeSettingsProvider provider;
  mm::SettingsAskKeys store;
  char body[4096];
  fake::FakeRetained kept;

  Boot b = boot(kept);
  b.loop->setSettingsProvider(&provider, &store, body, sizeof body);
  std::string set = R"([{"key":"mqtt1.password","value":")";
  set += kMarked;
  set += R"("}])";
  server.answerSettings(false, 12, set, true);
  // A job whose result cannot be posted, so that something of this board's is kept in the offline
  // buffer and goes into the image a sleep keeps.
  server.failResults(fake::FakeUplink::Fault::Unreachable, 1);
  server.queue(trace(14990));

  const mm::WakeReport report = b.loop->wake(hourly(), mm::Budget());
  ASSERT_EQ(report.jobsRun, 1);
  ASSERT_GT(kept.image().size(), 0u) << "nothing was kept, so this case is checking nothing";

  // The provider was handed it, once.
  ASSERT_EQ(provider.replies.size(), 1u);
  ASSERT_EQ(provider.replies[0].keys.size(), 1u);
  EXPECT_EQ(provider.replies[0].keys[0].second, kMarked);

  // And nowhere else. The log first: not a line of it, at Debug, where the reply's own members are
  // printed.
  EXPECT_EQ(fake::LogCapture::the().text().find(kMarked), std::string::npos)
      << "a secret's value reached the log";
  // Every body that went to the server, and every result this board kept.
  for (const std::string& hb : server.heartbeats()) {
    EXPECT_EQ(hb.find(kMarked), std::string::npos) << "a secret's value went back in a heartbeat";
  }
  for (const fake::PostedResult& posted : server.results()) {
    EXPECT_EQ(posted.body.find(kMarked), std::string::npos) << "a secret's value reached a result";
  }
  for (const std::string& batch : server.observations()) {
    EXPECT_EQ(batch.find(kMarked), std::string::npos);
  }
  // The image a sleep keeps: the kept results and the waiting adverts, as bytes.
  EXPECT_EQ(kept.text().find(kMarked), std::string::npos) << "a secret's value reached the kept image";
  // And the store it came in, which the loop wiped the moment the provider had it.
  EXPECT_EQ(store.count, 0);
  EXPECT_EQ(std::string(store.text, sizeof store.text).find(kMarked), std::string::npos)
      << "a secret's value is still in the ask's store";
}

// An ask larger than this library can read is handed over **saying so**, and the loop says so in
// the log: *all of it or none* is the contract's rule, so such an ask is one to refuse whole.
TEST_F(LoopTest, AnAskLargerThanTheLibraryCanReadIsHandedOverSayingSo) {
  FakeSettingsProvider provider;
  mm::SettingsAskKeys store;
  char body[4096];
  loop.setSettingsProvider(&provider, &store, body, sizeof body);
  std::string set = "[";
  for (int i = 0; i < mm::kMaxSettingsKeys + 2; i++) {
    if (i > 0) set += ",";
    set += "{\"key\":\"k" + std::to_string(i) + "\"}";
  }
  set += "]";
  server.answerSettings(false, 12, set);

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  ASSERT_EQ(provider.replies.size(), 1u);
  EXPECT_TRUE(provider.replies[0].truncated);
  EXPECT_TRUE(fake::LogCapture::the().holds("more than this agent can read"));
}

// A `settings` member a newer server sends in a shape this end cannot read is dropped and the rest
// of the reply is still taken: a member the server is free not to send must never be a heartbeat
// that failed.
TEST_F(LoopTest, ASettingsMemberThatCouldNotBeReadIsDroppedAndTheReplyIsStillTaken) {
  FakeSettingsProvider provider;
  mm::SettingsAskKeys store;
  char body[4096];
  loop.setSettingsProvider(&provider, &store, body, sizeof body);
  char json[320];
  char iso[32];
  mm::formatUtc(kNow, iso, sizeof iso);
  std::snprintf(json, sizeof json,
                "{\"serverTime\":\"%s\",\"budget\":{\"maxTransactionsPerMinute\":60,\"minGapSeconds\":1},"
                "\"pollIntervalS\":45,\"jobsWaiting\":false,\"settings\":{\"report\":\"yes\"}}",
                iso);
  server.setHeartbeatReplyJson(json);

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  EXPECT_TRUE(provider.replies.empty()) << "nothing was handed over";
  EXPECT_EQ(loop.counters().httpFailures, 0u) << "the heartbeat was answered";
  EXPECT_TRUE(fake::LogCapture::the().holds("a `settings` this agent could not read"));
  EXPECT_TRUE(server.settingsReports().empty());
}

// Deliverable 6: a wake's byte cap and its uplink seconds stop the settings step where they stop
// every other - and a report that will not fit is **kept** for the next wake, because a bound of
// ours is not a failure of the server's.
TEST_F(LoopTest, TheSettingsStepOfAWakeIsBoundedByItsBytesAndItsSeconds) {
  FakeSettingsProvider provider;
  mm::SettingsAskKeys store;
  char body[32768];
  loop.setSettingsProvider(&provider, &store, body, sizeof body);
  server.answerSettings(true, 0, "");

  // First, with room: what the report weighs, exactly.
  mm::WakeReport first = loop.wake(hourly(), mm::Budget());
  EXPECT_EQ(first.settings, mm::StepOutcome::Done);
  ASSERT_EQ(server.settingsReports().size(), 1u);
  const size_t weight = server.settingsReports()[0].size();
  ASSERT_GT(weight, 0u);
  EXPECT_GE(first.bytesPosted, weight) << "the report's bytes are in the wake's ledger";

  // Then with one byte less than it needs: nothing goes out, nothing fails, and the step says so.
  provider.reportWaits = true;
  server.forgetCalls();
  mm::Budget tight;
  tight.postBytes = weight - 1;
  const mm::WakeReport capped = loop.wake(hourly(), tight);
  EXPECT_EQ(capped.settings, mm::StepOutcome::NoBudget);
  EXPECT_EQ(server.settingsReports().size(), 1u) << "the report did not go out";
  EXPECT_LE(capped.bytesPosted, tight.postBytes);
  EXPECT_EQ(capped.counters.consecutiveFailures, 0u) << "a cap of ours is not a failure";
  EXPECT_TRUE(fake::LogCapture::the().holds("kept for the next wake"));

  // And with no uplink seconds left at all: the step is NoTime and the post is not attempted.
  provider.reportWaits = true;
  mm::Budget noTime;
  noTime.uplinkSeconds = 1;  // the fake charges 120 ms a call, and the heartbeat spends it
  server.setCallMs(1200);
  const mm::WakeReport outOfTime = loop.wake(hourly(), noTime);
  EXPECT_EQ(outOfTime.settings, mm::StepOutcome::NoTime);
  EXPECT_EQ(server.settingsReports().size(), 1u);

  // The wake with room again posts it, and the step is Done.
  server.setCallMs(120);
  const mm::WakeReport room = loop.wake(hourly(), mm::Budget());
  EXPECT_EQ(room.settings, mm::StepOutcome::Done);
  EXPECT_EQ(server.settingsReports().size(), 2u);
}

// And a wake of a consumer with no provider says `Skipped`, which is what every wake before this
// task reported: the step costs nothing and is in nobody's way.
TEST_F(LoopTest, AWakeWithNoSettingsProviderSkipsTheStep) {
  const mm::WakeReport report = loop.wake(hourly(), mm::Budget());
  EXPECT_EQ(report.settings, mm::StepOutcome::Skipped);
  EXPECT_TRUE(server.settingsReports().empty());
  EXPECT_TRUE(server.settingsResults().empty());
}

// A report a provider enumerates more of than its own buffer can hold is **not posted**, and the
// provider hears so: the contract's own bound is 16 384 characters of JSON and the provider is the
// only thing that can shorten a table.
TEST_F(LoopTest, AReportTooLongForTheBufferIsNotPostedAndTheProviderHearsSo) {
  FakeSettingsProvider provider;
  provider.keys.many = true;  // 48 keys, which is thousands of characters
  mm::SettingsAskKeys store;
  char body[256];              // and a buffer no such report fits
  loop.setSettingsProvider(&provider, &store, body, sizeof body);
  server.answerSettings(true, 0, "");

  const mm::WakeReport report = loop.wake(hourly(), mm::Budget());
  EXPECT_EQ(report.settings, mm::StepOutcome::Failed);
  EXPECT_TRUE(server.settingsReports().empty()) << "no half a body went out";
  ASSERT_EQ(provider.reportsPosted.size(), 1u);
  EXPECT_FALSE(provider.reportsPosted[0].taken);
  EXPECT_FALSE(provider.reportsPosted[0].refused);
  EXPECT_TRUE(fake::LogCapture::the().holds("did not fit"));
}

// ---------------------------------------------------------------------------------------------
// The console, task p1.31-88. The loop carries three things between an `IConsoleProvider` and the
// server - the list of commands it writes, the ask of the reply it reads and the result it posts -
// and decides none of them. What a command prints is src/console/Asked.cpp's and its own suite's;
// the bytes of the member and of the result are test/test_envelopes'. These cases are the seam.
// ---------------------------------------------------------------------------------------------

namespace {

// The commands this fake says it answers: two, so that what a case measures is the seam and not
// the length of a list.
const char* const kTwoCommands[] = {"status", "mesh"};

class FakeConsoleProvider : public mm::IConsoleProvider {
 public:
  bool describeConsole(mm::HeartbeatConsole& out) override {
    asked++;
    if (!hasConsole) return false;
    out.commands = kTwoCommands;
    out.commandCount = commandCount;
    return true;
  }

  void onConsoleAsk(const mm::ConsoleAsk& ask) override {
    asks.emplace_back(ask.id, std::string(ask.command));
    if (!answers) return;
    // The server carries the ask in every reply until it has a result, so this is handed the same
    // one again and again - and a real provider does what this does with it: the same id is never
    // run a second time, and the result already written is what goes out.
    if (ranId == ask.id) return;
    ranId = ask.id;
    resultId = ask.id;
    resultWaits = true;
  }

  bool resultToPost(long long& id, const char*& body, size_t& len) override {
    offered++;
    if (!resultWaits) return false;
    id = resultId;
    body = body_.c_str();
    len = body_.size();
    return true;
  }

  void onConsoleResultPosted(long long id, bool taken, bool notFound, bool refused) override {
    resultsPosted.push_back({id, taken, notFound, refused});
    // The provider decides what an answer means, and a real one decides this: taken, unknown or
    // refused, the result is gone - only a call that did not go through is posted again.
    if (taken || notFound || refused) resultWaits = false;
  }

  struct Posted {
    long long id;
    bool taken;
    bool notFound;
    bool refused;
  };

  bool hasConsole = true;
  int commandCount = 2;
  bool answers = true;
  long long ranId = 0;
  long long resultId = 0;
  bool resultWaits = false;
  std::string body_ = "{\"at\":\"2026-09-23T14:00:01Z\",\"output\":\"ok\",\"cut\":false}";

  int asked = 0;
  int offered = 0;
  std::vector<std::pair<long long, std::string>> asks;
  std::vector<Posted> resultsPosted;
};

}  // namespace

// Every consumer that gives no console provider: no member, nothing read, nothing posted - and the
// body does not move by a byte. The server's own rule is what makes that safe (it never asks a
// board that writes no list), and this is the half of it this end owes.
TEST_F(LoopTest, AHeartbeatWithNoConsoleProviderIsTheHeartbeatItAlwaysWas) {
  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  ASSERT_EQ(server.heartbeats().size(), 1u);
  const std::string hb = server.heartbeats()[0];
  EXPECT_EQ(hb.find("console"), std::string::npos) << hb;
  EXPECT_TRUE(fake::followsShapeOf(hb, withTheAccessList(fake::contract("AgentHeartbeatNoWake")))) << hb;

  // And a reply that carries an ask - which this server would never send such a board - is read by
  // nobody and breaks nothing: the rest of the reply is taken as it always was.
  server.answerConsole(31, "status", true);
  while (server.heartbeats().size() < 2 && untilACall()) {
  }
  ASSERT_EQ(server.heartbeats().size(), 2u);
  EXPECT_TRUE(server.consoleResults().empty());
  EXPECT_EQ(loop.counters().httpFailures, 0u);
}

// The list goes out, the ask comes back to the provider as it came, and the result of it is posted.
TEST_F(LoopTest, TheListGoesIntoTheHeartbeatAndTheAskComesBackToTheProvider) {
  FakeConsoleProvider provider;
  loop.setConsoleProvider(&provider);
  server.answerConsole(31, "status");

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  ASSERT_EQ(server.heartbeats().size(), 1u);
  EXPECT_EQ(provider.asked, 1) << "asked once per heartbeat, and only at a heartbeat";
  EXPECT_NE(server.heartbeats()[0].find("\"console\":{\"commands\":[\"status\",\"mesh\"]}"), std::string::npos)
      << server.heartbeats()[0];

  // The ask arrived as it came, and the loop decided nothing about it.
  ASSERT_EQ(provider.asks.size(), 1u);
  EXPECT_EQ(provider.asks[0].first, 31);
  EXPECT_EQ(provider.asks[0].second, "status");

  // And its result went to the server, under the ask's own id, as the bytes the provider wrote.
  while (server.consoleResults().empty() && untilACall()) {
  }
  ASSERT_EQ(server.consoleResults().size(), 1u);
  EXPECT_EQ(server.consoleResults()[0].first, 31);
  EXPECT_EQ(server.consoleResults()[0].second, provider.body_);
  ASSERT_EQ(provider.resultsPosted.size(), 1u);
  EXPECT_TRUE(provider.resultsPosted[0].taken);
}

// A member with no ask in it is what most heartbeats get back: nothing is handed over and nothing
// is posted, and the reply is taken as it always was.
TEST_F(LoopTest, AConsoleMemberWithNoAskHandsOverNothing) {
  FakeConsoleProvider provider;
  loop.setConsoleProvider(&provider);
  server.answerConsole(0, "");

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  EXPECT_TRUE(provider.asks.empty());
  for (int i = 0; i < 10 && untilACall(); i++) {
  }
  EXPECT_TRUE(server.consoleResults().empty());
  EXPECT_EQ(loop.counters().httpFailures, 0u);
}

// A provider that answers false is a board with no console after all: the member is left out
// exactly as it is for a consumer that never had one, and nothing else of the body moves with it.
TEST_F(LoopTest, AConsoleProviderThatSaysNoLeavesTheMemberOutAndMovesNothingElse) {
  FakeConsoleProvider provider;
  loop.setConsoleProvider(&provider);
  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  ASSERT_EQ(server.heartbeats().size(), 1u);
  const std::string with = server.heartbeats()[0];
  EXPECT_NE(with.find("\"console\""), std::string::npos) << with;

  provider.hasConsole = false;
  while (server.heartbeats().size() < 2 && untilACall()) {
  }
  ASSERT_EQ(server.heartbeats().size(), 2u);
  const std::string without = server.heartbeats()[1];
  EXPECT_EQ(without.find("console"), std::string::npos) << without;

  std::vector<std::string> members = membersLessTheAccessList(with);
  ASSERT_FALSE(members.empty());
  EXPECT_EQ(members.back(), "console") << "the console is the record's last member";
  members.pop_back();
  EXPECT_EQ(members, membersLessTheAccessList(without));
}

// A provider that answers with no commands writes the member all the same: an empty list is a
// board saying *I have a console and it answers nothing*, which the server reads as it reads a
// board with no member at all - it asks for nothing.
TEST_F(LoopTest, AProviderWithNoCommandsStillWritesTheMember) {
  FakeConsoleProvider provider;
  provider.commandCount = 0;
  loop.setConsoleProvider(&provider);
  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  ASSERT_EQ(server.heartbeats().size(), 1u);
  EXPECT_NE(server.heartbeats()[0].find("\"console\":{\"commands\":[]}"), std::string::npos)
      << server.heartbeats()[0];
}

// The result is posted until it is taken: a call that did not go through is a call to make again,
// and the command is not run a second time for it (the provider kept the bytes).
TEST_F(LoopTest, TheResultOfAnAskIsPostedUntilItIsTaken) {
  FakeConsoleProvider provider;
  loop.setConsoleProvider(&provider);
  server.answerConsole(31, "status");
  server.failConsoleResults(fake::FakeUplink::Fault::Unreachable, 1);

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  while (server.consoleResults().size() < 2 && untilACall()) {
  }
  ASSERT_EQ(server.consoleResults().size(), 2u);
  EXPECT_EQ(server.consoleResults()[0].first, 31);
  EXPECT_EQ(server.consoleResults()[1].second, provider.body_) << "the same bytes, not a second run";
  ASSERT_EQ(provider.resultsPosted.size(), 2u);
  EXPECT_FALSE(provider.resultsPosted[0].taken);
  EXPECT_TRUE(provider.resultsPosted[1].taken);
  EXPECT_TRUE(fake::LogCapture::the().holds("posted again at the next heartbeat"));
}

// The one 404 stops it, and it is not a failure: an ask the server no longer knows is something it
// has told the board definitely.
TEST_F(LoopTest, AConsoleResultAnsweredWithTheOneFourOhFourIsNotPostedAgain) {
  FakeConsoleProvider provider;
  loop.setConsoleProvider(&provider);
  server.answerConsole(31, "status");
  server.failConsoleResults(fake::FakeUplink::Fault::NotFound, 1);

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  while (server.consoleResults().empty() && untilACall()) {
  }
  ASSERT_EQ(server.consoleResults().size(), 1u);
  ASSERT_EQ(provider.resultsPosted.size(), 1u);
  EXPECT_FALSE(provider.resultsPosted[0].taken);
  EXPECT_TRUE(provider.resultsPosted[0].notFound);
  EXPECT_FALSE(provider.resultsPosted[0].refused);
  EXPECT_EQ(loop.counters().httpFailures, 0u) << "the one 404 is an answer, not a failure to count";
  EXPECT_EQ(loop.retrySeconds(), 0u) << "and it earns no backoff";

  for (int i = 0; i < 20 && untilACall(); i++) {
  }
  EXPECT_EQ(server.consoleResults().size(), 1u);
  EXPECT_GT(provider.asks.size(), 1u) << "and the server did keep carrying the ask";
}

// And the 400 the same way: the same bytes again would earn the same answer, so the provider hears
// it and stops.
TEST_F(LoopTest, AConsoleResultTheServerWillNotStoreIsNotPostedAgain) {
  FakeConsoleProvider provider;
  loop.setConsoleProvider(&provider);
  server.answerConsole(31, "status");
  server.failConsoleResults(fake::FakeUplink::Fault::BadRequest, 1);

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  while (server.consoleResults().empty() && untilACall()) {
  }
  ASSERT_EQ(provider.resultsPosted.size(), 1u);
  EXPECT_FALSE(provider.resultsPosted[0].taken);
  EXPECT_FALSE(provider.resultsPosted[0].notFound);
  EXPECT_TRUE(provider.resultsPosted[0].refused);
  EXPECT_EQ(loop.counters().httpFailures, 0u) << "a 400 is an answer, not a failure to count";

  for (int i = 0; i < 20 && untilACall(); i++) {
  }
  EXPECT_EQ(server.consoleResults().size(), 1u);
  EXPECT_GT(provider.asks.size(), 1u) << "and the server did keep carrying the ask";
  EXPECT_TRUE(fake::LogCapture::the().holds("would not store the result"));
}

// A `console` member a newer server sends in a shape this end cannot read is dropped and the rest
// of the reply is still taken: a member the server is free not to send must never be a heartbeat
// that failed.
TEST_F(LoopTest, AConsoleMemberThatCouldNotBeReadIsDroppedAndTheReplyIsStillTaken) {
  FakeConsoleProvider provider;
  loop.setConsoleProvider(&provider);
  server.answerConsoleRaw(R"({"ask":{"id":31}})");

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  EXPECT_TRUE(provider.asks.empty()) << "nothing was handed over";
  EXPECT_EQ(loop.counters().httpFailures, 0u) << "the heartbeat was answered";
  EXPECT_TRUE(fake::LogCapture::the().holds("a `console` this agent could not read"));
  EXPECT_TRUE(server.consoleResults().empty());
}

// What a command printed goes to the one place it is meant for. A marked line goes through a
// result, and then the log, every heartbeat and every job result are read for it.
TEST_F(LoopTest, WhatACommandPrintedIsInNoLogLineAndNoOtherBody) {
  static const char* const kMarked = "console-mark-7f2a";
  FakeConsoleProvider provider;
  provider.body_ = std::string("{\"at\":\"2026-09-23T14:00:01Z\",\"output\":\"") + kMarked + "\",\"cut\":false}";
  loop.setConsoleProvider(&provider);
  server.answerConsole(31, "status", true);
  server.queue(trace(14991));

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  while (server.consoleResults().empty() && untilACall()) {
  }
  ASSERT_EQ(server.consoleResults().size(), 1u);
  EXPECT_NE(server.consoleResults()[0].second.find(kMarked), std::string::npos);

  for (int i = 0; i < 20 && untilACall(); i++) {
  }
  EXPECT_EQ(fake::LogCapture::the().text().find(kMarked), std::string::npos)
      << "what a command printed reached the log";
  for (const std::string& hb : server.heartbeats()) {
    EXPECT_EQ(hb.find(kMarked), std::string::npos) << "what a command printed went out in a heartbeat";
  }
  for (const fake::PostedResult& posted : server.results()) {
    EXPECT_EQ(posted.body.find(kMarked), std::string::npos) << "what a command printed reached a job result";
  }
}

// ---------------------------------------------------------------------------------------------
// The log, followed from MeshMaster (task p1.31-89)
//
// The loop's half of it: one field more of the console's member, the follow heard from every
// reply, and the posts - after the claim's work, at most four after one heartbeat. What a line
// *is* belongs to the follower (src/console/Followed.h, held in test/test_log_follow), and this
// fake stands in for one: it hands out bytes it was given and remembers what it was told.

namespace {

class FakeLogFollower : public mm::ILogFollower {
 public:
  bool canFollowLog() override {
    asked++;
    return canFollow;
  }

  void onFollowLog(bool following) override {
    told.push_back(following);
    following_ = following;
  }

  bool logToPost(const char*& body, size_t& len) override {
    offered++;
    if (!following_ || left == 0) return false;
    if (left > 0) left--;
    body = body_.c_str();
    len = body_.size();
    return true;
  }

  void onLogPosted(bool taken, bool notFollowing, bool refused) override {
    posted.push_back({taken, notFollowing, refused});
    // What a real follower decides, and this one with it: a 409 is the end of the follow.
    if (notFollowing) following_ = false;
  }

  struct Answer {
    bool taken;
    bool notFollowing;
    bool refused;
  };

  bool canFollow = true;
  int left = -1;  // how many posts this follower has lines for; -1 is "for ever"
  std::string body_ = "{\"at\":\"2026-12-16T17:40:12Z\",\"run\":7,\"first\":1,\"lost\":0,\"text\":\"a line\\r\\n\"}";

  int asked = 0;
  int offered = 0;
  bool following_ = false;
  std::vector<bool> told;
  std::vector<Answer> posted;
};

// Where a word first stands in the order of the calls one pass made, or -1.
int firstAt(const std::vector<std::string>& calls, const char* what) {
  for (size_t i = 0; i < calls.size(); i++) {
    if (calls[i] == what) return static_cast<int>(i);
  }
  return -1;
}

}  // namespace

// Deliverable 6: the heartbeat says whether this build can follow its log at all, and says it
// only where there is something to say. No follower is the heartbeat as it was; a follower that
// answers no is the same bytes again.
TEST_F(LoopTest, TheConsoleMemberCarriesLogOnlyForABuildThatCanFollowItsLog) {
  FakeConsoleProvider provider;
  loop.setConsoleProvider(&provider);

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  ASSERT_EQ(server.heartbeats().size(), 1u);
  EXPECT_NE(server.heartbeats()[0].find("\"console\":{\"commands\":[\"status\",\"mesh\"]}"), std::string::npos)
      << "a consumer with no follower writes the member it always wrote";

  FakeLogFollower follower;
  loop.setLogFollower(&follower);
  while (server.heartbeats().size() < 2 && untilACall()) {
  }
  ASSERT_EQ(server.heartbeats().size(), 2u);
  EXPECT_NE(server.heartbeats()[1].find("\"console\":{\"commands\":[\"status\",\"mesh\"],\"log\":true}"),
            std::string::npos)
      << server.heartbeats()[1];
  EXPECT_GE(follower.asked, 1) << "the follower is asked, and the loop decides nothing";

  follower.canFollow = false;
  while (server.heartbeats().size() < 3 && untilACall()) {
  }
  ASSERT_EQ(server.heartbeats().size(), 3u);
  EXPECT_NE(server.heartbeats()[2].find("\"console\":{\"commands\":[\"status\",\"mesh\"]}"), std::string::npos)
      << "a follower that says no leaves the field out, down to the byte: " << server.heartbeats()[2];
}

// And a follower with no console provider beside it is never seen at all: the field lives inside
// the console's own member, which such a board does not write.
TEST_F(LoopTest, AFollowerWithNoConsoleProviderWritesNothingAndIsNeverFollowed) {
  FakeLogFollower follower;
  loop.setLogFollower(&follower);
  server.answerConsoleFollow(true);

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  ASSERT_EQ(server.heartbeats().size(), 1u);
  EXPECT_EQ(server.heartbeats()[0].find("console"), std::string::npos) << server.heartbeats()[0];
  for (int i = 0; i < 20 && untilACall(); i++) {
  }
  EXPECT_TRUE(server.consoleLogs().empty()) << "a board that writes no console member posts no log";
}

// What every answered heartbeat said about a person following goes to the follower as it came -
// and a member this end could not read says nothing at all, rather than *nobody is following*.
TEST_F(LoopTest, EveryAnsweredHeartbeatTellsTheFollowerWhatTheReplySaidAndARefusedMemberSaysNothing) {
  FakeConsoleProvider provider;
  FakeLogFollower follower;
  loop.setConsoleProvider(&provider);
  loop.setLogFollower(&follower);

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat: the plain reply, with no console member in it
  ASSERT_EQ(follower.told.size(), 1u);
  EXPECT_FALSE(follower.told[0]) << "no member is nobody following";

  server.answerConsoleFollow(true);
  while (follower.told.size() < 2 && untilACall()) {
  }
  ASSERT_EQ(follower.told.size(), 2u);
  EXPECT_TRUE(follower.told[1]);

  // A member in a shape this end cannot read: the follower hears nothing, so a follow that had
  // begun is not ended by a reply nobody could read.
  server.answerConsoleRaw(R"({"ask":{"id":31}})");
  const size_t heard = follower.told.size();
  const size_t beats = server.heartbeats().size();
  while (server.heartbeats().size() < beats + 2 && untilACall()) {
  }
  EXPECT_EQ(follower.told.size(), heard) << "a member that could not be read told the follower something";

  // And a reply that carries the member without `follow` is the end of it.
  server.answerConsoleFollow(false);
  while (follower.told.size() < heard + 1 && untilACall()) {
  }
  ASSERT_GE(follower.told.size(), heard + 1);
  EXPECT_FALSE(follower.told[heard]);
}

// Deliverable 4: the posts take their turn after the claim's work, and at most four follow one
// heartbeat however many lines the follower has.
TEST_F(LoopTest, AtMostFourPostsFollowOneHeartbeatAndTheClaimsWorkGoesFirst) {
  FakeConsoleProvider provider;
  FakeLogFollower follower;
  loop.setConsoleProvider(&provider);
  loop.setLogFollower(&follower);
  server.answerConsoleFollow(true, /*jobsWaiting=*/true);
  server.queue(trace(15101));

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  for (int i = 0; i < 30 && untilACall(); i++) {
  }
  ASSERT_GE(server.consoleLogs().size(), 1u) << "nothing was posted at all";

  // The claim came first: a person watching a log can wait a pass and a job cannot.
  const int claim = firstAt(server.calls(), "claim");
  const int log = firstAt(server.calls(), "console-log");
  ASSERT_GE(claim, 0);
  ASSERT_GE(log, 0);
  EXPECT_LT(claim, log) << "a log post went out before the claim the heartbeat asked for";

  // Four after the first heartbeat, and no fifth: the next four wait for the next heartbeat.
  const int secondBeat = [&] {
    int seen = 0;
    for (size_t i = 0; i < server.calls().size(); i++) {
      if (server.calls()[i] == "heartbeat" && ++seen == 2) return static_cast<int>(i);
    }
    return static_cast<int>(server.calls().size());
  }();
  int before = 0;
  for (int i = 0; i < secondBeat; i++) {
    if (server.calls()[static_cast<size_t>(i)] == "console-log") before++;
  }
  EXPECT_EQ(before, mm::kLogPostsPerHeartbeat) << "four posts follow one heartbeat, and no more";
  EXPECT_EQ(mm::kLogPostsPerHeartbeat, 4);

  // One post a pass, never two: a single turn of the Arduino loop makes at most one call, which
  // is what makes every step of it a step and not a loop of its own.
  for (int turn = 0; turn < 40; turn++) {
    const size_t before = server.calls().size();
    loop.loop();
    EXPECT_LE(server.calls().size(), before + 1) << "one turn of the loop made two calls";
    platform.advance(250);
  }
}

// A board nobody follows posts nothing, however long it runs - and that costs it one call on the
// follower per pass and nothing on the air.
TEST_F(LoopTest, ABoardWhoseRepliesNeverSayFollowPostsNothing) {
  FakeConsoleProvider provider;
  FakeLogFollower follower;
  loop.setConsoleProvider(&provider);
  loop.setLogFollower(&follower);
  server.answerConsoleFollow(false);

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  for (int i = 0; i < 40 && untilACall(); i++) {
  }
  EXPECT_GE(server.heartbeats().size(), 3u);
  EXPECT_TRUE(server.consoleLogs().empty());
  for (const std::string& call : server.calls()) {
    EXPECT_NE(call, "console-log");
  }
}

// The three answers that are answers and not failures reach the follower as they came: the loop
// reads none of them and decides nothing about the lines.
TEST_F(LoopTest, TheAnswersOfALogPostReachTheFollowerAsTheyCame) {
  FakeConsoleProvider provider;
  FakeLogFollower follower;
  loop.setConsoleProvider(&provider);
  loop.setLogFollower(&follower);
  server.answerConsoleFollow(true);
  server.failConsoleLogs(fake::FakeUplink::Fault::Conflict, 1);

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  while (follower.posted.empty() && untilACall()) {
  }
  ASSERT_EQ(follower.posted.size(), 1u);
  EXPECT_FALSE(follower.posted[0].taken);
  EXPECT_TRUE(follower.posted[0].notFollowing) << "the 409 of nobody following any more";
  EXPECT_FALSE(follower.posted[0].refused);

  // And the 409 ended the posting for this heartbeat: no second post followed it.
  const size_t after = server.consoleLogs().size();
  for (int i = 0; i < 4; i++) loop.loop();
  EXPECT_EQ(server.consoleLogs().size(), after);

  // The 400 of a body over a bound, at the next heartbeat's turn.
  follower.following_ = true;
  server.failConsoleLogs(fake::FakeUplink::Fault::BadRequest, 1);
  while (follower.posted.size() < 2 && untilACall()) {
  }
  ASSERT_EQ(follower.posted.size(), 2u);
  EXPECT_FALSE(follower.posted[1].taken);
  EXPECT_FALSE(follower.posted[1].notFollowing);
  EXPECT_TRUE(follower.posted[1].refused);
}

// A post that did not go through is not an answer: the same lines are offered again at the next
// heartbeat's turn, and no further post is made before it.
TEST_F(LoopTest, APostThatDidNotGoThroughWaitsForTheNextHeartbeat) {
  FakeConsoleProvider provider;
  FakeLogFollower follower;
  loop.setConsoleProvider(&provider);
  loop.setLogFollower(&follower);
  server.answerConsoleFollow(true);
  server.failConsoleLogs(fake::FakeUplink::Fault::Unreachable, 1);

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  while (server.consoleLogs().size() < 2 && untilACall()) {
  }
  ASSERT_GE(server.consoleLogs().size(), 2u);
  EXPECT_EQ(server.consoleLogs()[0], server.consoleLogs()[1]) << "the same lines, not the next ones";

  // A heartbeat stands between the two: the failed post did not earn another in its own pass.
  int logs = 0;
  bool beatBetween = false;
  for (const std::string& call : server.calls()) {
    if (call == "console-log") {
      logs++;
      if (logs == 2) break;
    }
    if (logs == 1 && call == "heartbeat") beatBetween = true;
  }
  EXPECT_TRUE(beatBetween) << "the post that did not go through was made again inside the same heartbeat's turn";
}

// Deliverable 5, as the loop sees it: a board at `debug` that is followed for a hundred passes
// writes no line of its own for any of it. The loop's text says so too - `doConsoleLog` holds no
// LOG_ of any level - and the capture holds the proof at runtime.
TEST_F(LoopTest, AHundredTurnsOfBeingFollowedAtDebugWriteNoLineOfTheirOwn) {
  FakeConsoleProvider provider;
  FakeLogFollower follower;
  loop.setConsoleProvider(&provider);
  loop.setLogFollower(&follower);
  server.answerConsoleFollow(true);
  fake::LogCapture::the().begin(mm::LogLevel::Debug);

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  while (server.consoleLogs().empty() && untilACall()) {
  }
  fake::LogCapture::the().clear();

  const size_t postsBefore = server.consoleLogs().size();
  size_t beats = server.heartbeats().size();
  size_t linesOfTheHeartbeats = 0;
  for (int turn = 0; turn < 100; turn++) {
    const size_t logsBefore = server.consoleLogs().size();
    const size_t linesBefore = fake::LogCapture::the().lines().size();
    while (server.consoleLogs().size() == logsBefore && untilACall()) {
    }
    if (server.heartbeats().size() != beats) {
      // A heartbeat happened on the way to this post, and that writes its own one debug line.
      linesOfTheHeartbeats += fake::LogCapture::the().lines().size() - linesBefore;
      beats = server.heartbeats().size();
    }
  }
  EXPECT_GE(server.consoleLogs().size() - postsBefore, 100u) << "a hundred posts were not made";
  EXPECT_EQ(fake::LogCapture::the().lines().size(), linesOfTheHeartbeats)
      << "being followed wrote lines of its own at debug:\n"
      << fake::LogCapture::the().text();

  const std::string text = readFile(fs::path(PROJECT_DIR) / "lib/agent-core/src/AgentLoop.cpp");
  const size_t at = text.find("bool AgentLoop::doConsoleLog() {");
  ASSERT_NE(at, std::string::npos);
  const size_t end = text.find("\n}", at);
  ASSERT_NE(end, std::string::npos);
  const std::string body = text.substr(at, end - at);
  for (const char* level : {"LOG_D(", "LOG_I(", "LOG_W(", "LOG_E("}) {
    EXPECT_EQ(body.find(level), std::string::npos)
        << "doConsoleLog writes " << level << ": a line per post is a line to post";
  }
}

// And the heartbeat's own debug line is written once, not twice, however many times a reply says
// somebody is following: the follow added no second place a reply is reported from.
TEST_F(LoopTest, TheHeartbeatsOwnLineIsWrittenOncePerReply) {
  FakeConsoleProvider provider;
  FakeLogFollower follower;
  loop.setConsoleProvider(&provider);
  loop.setLogFollower(&follower);
  server.answerConsoleFollow(true);
  fake::LogCapture::the().begin(mm::LogLevel::Debug);

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  while (server.heartbeats().size() < 3 && untilACall()) {
  }
  size_t lines = 0;
  for (const std::string& line : fake::LogCapture::the().lines()) {
    if (line.find("heartbeat reply: serverTime") != std::string::npos) lines++;
  }
  EXPECT_EQ(lines, server.heartbeats().size()) << "one line per reply, and one only";
}

// Deliverable 7: no claim while the provider holds the jobs, and the claim the server asked for is
// made once it lets go. The observation batch still goes out meanwhile.
TEST_F(LoopTest, NoClaimIsMadeWhileTheProviderHoldsTheJobsAndTheOneAskedForFollowsAfter) {
  FakeUpdateProvider provider;
  provider.holds = true;
  loop.setUpdateProvider(&provider);
  server.askForAnUpdate(17, 9, /*jobsWaiting=*/true);
  server.queue(fake::Job(16001, "status").leasedUntil(kLease).json());

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  ASSERT_EQ(server.heartbeats().size(), 1u);

  // The adverts the radio heard still go out while an update is in hand: this board is still an
  // exit node and what it heard is not the update's business.
  for (uint8_t i = 0; i < mm::kObservationBatchSize; i++) loop.ring().push(advert(i, platform.millis()));
  for (int i = 0; i < 30 && untilACall(); i++) {
  }
  EXPECT_EQ(server.claimCalls(), 0) << "no job is claimed while an update is in hand";
  EXPECT_FALSE(server.observations().empty()) << "and the observation batch still goes out";

  // The update ends. The claim the heartbeat asked for is made now, without the server having to
  // say so again.
  provider.holds = false;
  while (server.claimCalls() == 0 && untilACall()) {
  }
  EXPECT_EQ(server.claimCalls(), 1);
  EXPECT_EQ(server.queuedJobs(), 0u);
}

TEST_F(LoopTest, AWakeAsksForNoMoreJobsThanItsCapCanRunAndLeavesTheRestOnTheServer) {
  // Three traces waiting and a cap of two transactions: a trace is one transaction and no login
  // (EXIT-NODES §7), but the claim is sized before any type is known, so the cap buys one job at
  // the cheapest shape there is - a login and a request. One is claimed and run; the other two
  // stay queued and bound to nothing, for the next wake or another exit node (task p4.14-121).
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.queue(std::vector<std::string>{
      fake::Job(14001, "trace").leasedUntil(kLease).json(),
      fake::Job(14002, "trace").leasedUntil(kLease).json(),
      fake::Job(14003, "trace").leasedUntil(kLease).json(),
  });

  const mm::WakeReport report = loop.wake(hourly(2), mm::Budget());

  ASSERT_EQ(server.claimMaxes().size(), 1u) << "one claim per wake";
  EXPECT_EQ(server.claimMaxes()[0], 1) << "two transactions buy one job at the cheapest price there is";
  EXPECT_EQ(report.jobsClaimed, 1);
  EXPECT_EQ(report.jobsRun, 1);
  EXPECT_EQ(report.jobsNotRun, 0);
  EXPECT_EQ(report.jobs, mm::StepOutcome::Done);
  EXPECT_EQ(report.transactionsSpent, 1) << "a trace is one transaction and asks nobody for a session";
  ASSERT_EQ(server.results().size(), 1u);
  EXPECT_EQ(server.results()[0].jobId, 14001);
  EXPECT_EQ(server.queuedJobs(), 2u) << "the other two were never claimed";
  EXPECT_EQ(server.claimCalls(), 1);
}

TEST_F(LoopTest, AWakeWithNoRoomLeftMakesNoClaimAtAll) {
  // A cap below the cheapest job is a wake that reads the server and does not ask for work:
  // nothing is claimed, so nothing is leased and nothing is left silent.
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.queue(fake::Job(14010, "trace").leasedUntil(kLease).json());

  const mm::WakeReport report = loop.wake(hourly(1), mm::Budget());

  EXPECT_EQ(report.claim, mm::StepOutcome::NoBudget);
  EXPECT_EQ(report.jobsClaimed, 0);
  EXPECT_EQ(server.claimCalls(), 0);
  EXPECT_EQ(server.queuedJobs(), 1u);
  EXPECT_TRUE(fake::LogCapture::the().holds("which is less than a job: no claim is made"));
}

// ---------------------------------------------------------------------------------------------
// A wake claims again (task p1.20-69)
//
// A claim takes two jobs at most, because two is the room this firmware has at a time, so a wake
// that is one claim does two jobs an hour at best whatever is queued. A wake that has finished
// what it was handed therefore asks again - while the answer to its last result said more waits,
// nothing of that claim was kept back, the last claim handed over a job, and it has the time, the
// transactions and the claims for it. How many claims is the caller's `maxClaimsThisWake`, and a
// caller that says nothing gets one: what every wake got before this.

TEST_F(LoopTest, AWakeThatProposesNoClaimsOrOneMakesTheOneClaimItAlwaysMade) {
  // The acceptance criterion of the task: nothing of a wake that does not ask for this moves. The
  // server says more waits after the result, and the wake goes to sleep all the same.
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.sayMoreWaitsAfterEveryResult();
  server.queue(trace(14200));
  server.queue(trace(14201));

  const mm::WakeReport unset = loop.wake(hourly(), mm::Budget());

  EXPECT_EQ(unset.claimsMade, 1);
  EXPECT_EQ(unset.jobsRun, 1);
  EXPECT_STREQ(unset.claimsEndedBy, "the wake's claims");
  ASSERT_EQ(server.claimRequests().size(), 1u);
  EXPECT_EQ(server.claimRequests()[0], "{\"max\":2,\"holding\":[]}")
      << "and the one claim's bytes are `max` and the holding of task p1.20-70, which is empty";
  EXPECT_EQ(server.queuedJobs(), 1u) << "the second trace waits for the next wake";

  // And 1 is the same as 0: both of them are the one claim, so a caller can say what it means.
  server.forgetCalls();
  const mm::WakeReport one = loop.wake(hourly(12, 1), mm::Budget());
  EXPECT_EQ(one.claimsMade, 1);
  EXPECT_EQ(server.claimCalls(), 2) << "one claim this wake as well";
  EXPECT_EQ(server.queuedJobs(), 0u);
}

TEST_F(LoopTest, AWakeAllowedFourClaimsToldMoreWaitsEachTimeMakesExactlyFour) {
  // The evening of 21 November 2026 in one wake: five batches queued, four claims allowed, and
  // the fifth batch left for the next wake rather than a fifth claim made.
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.sayMoreWaitsAfterEveryResult();
  for (long long id = 14210; id < 14215; id++) server.queue(trace(id));

  const mm::WakeReport report = loop.wake(hourly(12, 4), mm::Budget());

  EXPECT_EQ(report.claimsMade, 4);
  EXPECT_EQ(server.claimCalls(), 4) << "four claims and no fifth";
  EXPECT_EQ(report.jobsClaimed, 4) << "counted over the whole wake";
  EXPECT_EQ(report.jobsRun, 4);
  EXPECT_EQ(report.jobsNotRun, 0);
  EXPECT_EQ(report.claim, mm::StepOutcome::Done);
  EXPECT_EQ(report.jobs, mm::StepOutcome::Done);
  EXPECT_EQ(report.transactionsSpent, 4);
  EXPECT_STREQ(report.claimsEndedBy, "the wake's claims");
  ASSERT_EQ(server.results().size(), 4u);
  for (size_t i = 0; i < 4; i++) EXPECT_EQ(server.results()[i].jobId, 14210 + static_cast<long long>(i));
  EXPECT_EQ(server.queuedJobs(), 1u) << "the fifth is queued and bound to nothing, as it always was";
  EXPECT_EQ(loop.counters().consecutiveFailures, 0u);
}

TEST_F(LoopTest, AServerThatNeverSaysMoreWaitsIsClaimedOfOnce) {
  // The answer to a result carries `jobsWaiting` only for an exit node that paces itself, and a
  // server that has never heard of the member says nothing - which is not "more waits".
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.queue(trace(14220));
  server.queue(trace(14221));

  const mm::WakeReport report = loop.wake(hourly(12, 4), mm::Budget());

  EXPECT_EQ(report.claimsMade, 1);
  EXPECT_EQ(server.claimCalls(), 1);
  EXPECT_STREQ(report.claimsEndedBy, "nothing waits");
  EXPECT_EQ(server.queuedJobs(), 1u);
  ASSERT_EQ(server.resultReplies().size(), 1u);
  EXPECT_EQ(server.resultReplies()[0].find("jobsWaiting"), std::string::npos) << server.resultReplies()[0];
}

TEST_F(LoopTest, AnEmptyClaimEndsTheWakesJobs) {
  // The server said more waits and then handed over nothing - another exit node took it, or the
  // job went away. There is nothing to run and nothing to ask about, so the wake's jobs are over.
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.sayMoreWaitsAfterEveryResult();
  server.queue(trace(14230));

  const mm::WakeReport report = loop.wake(hourly(12, 4), mm::Budget());

  EXPECT_EQ(report.claimsMade, 2) << "the second claim was made and came back empty";
  EXPECT_EQ(server.claimCalls(), 2);
  EXPECT_EQ(report.jobsClaimed, 1);
  EXPECT_EQ(report.jobsRun, 1);
  EXPECT_EQ(report.claim, mm::StepOutcome::Done) << "an empty claim is an answer, not a failure";
  EXPECT_STREQ(report.claimsEndedBy, "an empty claim");
  EXPECT_EQ(loop.counters().claimFailures, 0u);
}

TEST_F(LoopTest, AKeptResultEndsTheWakesJobs) {
  // A wake that could not post what it has must not take on more: the result of the claim just
  // finished is in the offline buffer for the next wake, and asking for two more jobs would put
  // two more behind it.
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.sayMoreWaitsAfterEveryResult();
  server.queue(trace(14240));
  server.queue(trace(14241));
  mm::Budget budget;
  budget.postBytes = 1;  // no result this firmware writes is one byte long

  const mm::WakeReport report = loop.wake(hourly(12, 4), budget);

  EXPECT_EQ(report.claimsMade, 1);
  EXPECT_EQ(server.claimCalls(), 1);
  EXPECT_EQ(report.jobsRun, 1) << "the job ran: the cap is on what is posted";
  EXPECT_EQ(report.resultsKept, 1);
  EXPECT_STREQ(report.claimsEndedBy, "a result kept");
  EXPECT_TRUE(server.results().empty());
  EXPECT_EQ(server.queuedJobs(), 1u);
  EXPECT_EQ(jobs.postFailures(), 0u) << "a bound of ours is not a failure of the server's";
  EXPECT_TRUE(fake::LogCapture::the().holds("a result of the last one is kept for the next wake"));
}

TEST_F(LoopTest, ATransactionCapWithNoRoomForAnotherJobEndsTheWakesJobs) {
  // Two transactions: one claim of one job at the cheapest price there is, and then one left -
  // less than a job - so no second claim is made however much the server says is waiting. It is
  // the same arithmetic the first claim is sized by (claimMax), read again before each one.
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.sayMoreWaitsAfterEveryResult();
  server.queue(trace(14250));
  server.queue(trace(14251));

  const mm::WakeReport report = loop.wake(hourly(2, 4), mm::Budget());

  EXPECT_EQ(report.claimsMade, 1);
  EXPECT_EQ(server.claimCalls(), 1);
  EXPECT_EQ(report.transactionsSpent, 1);
  EXPECT_STREQ(report.claimsEndedBy, "no transactions");
  EXPECT_EQ(report.claim, mm::StepOutcome::Done) << "a claim was made; it is the second that was not";
  EXPECT_EQ(server.queuedJobs(), 1u);
  EXPECT_TRUE(fake::LogCapture::the().holds("which is less than a job: no claim is made"));
}

TEST_F(LoopTest, TheWakesSecondsRunningOutBetweenTwoClaimsEndsItWithNoTimeAndNoClaimHalfMade) {
  // Four seconds of uplink at a second a call: the config, the heartbeat, the claim and the one
  // result spend them exactly. The result went through - it was inside the budget when it was
  // asked - and the second claim is not made at all: a claim is never half made.
  server.setCallMs(1000);
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.sayMoreWaitsAfterEveryResult();
  server.queue(trace(14260));
  server.queue(trace(14261));
  mm::Budget budget;
  budget.uplinkSeconds = 4;

  const mm::WakeReport report = loop.wake(hourly(12, 4), budget);

  EXPECT_EQ(report.claimsMade, 1);
  EXPECT_EQ(server.claimCalls(), 1);
  EXPECT_EQ(report.jobsRun, 1);
  EXPECT_EQ(report.resultsKept, 0) << "the result was posted; it is the next claim that had no time";
  ASSERT_EQ(server.results().size(), 1u);
  EXPECT_EQ(report.uplinkMs, 4000u) << "four calls of a second, and the fifth was not made";
  EXPECT_STREQ(report.claimsEndedBy, "no time");
  EXPECT_EQ(server.queuedJobs(), 1u);
  EXPECT_TRUE(fake::LogCapture::the().holds("this wake's seconds at the server are spent"));
}

TEST_F(LoopTest, TheFirstClaimOfAWakeIsMaxAloneAndTheSecondSaysWhatIsLeft) {
  // Eighteen transactions proposed and one trace run: the second claim states the seventeen that
  // are left, after `max` and in that order - which is the waiting fixture of this task, to the
  // byte. The first claim states nothing but `max`, as every claim did before.
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.sayMoreWaitsAfterEveryResult();
  server.queue(trace(14270));
  server.queue(trace(14271));

  const mm::WakeReport report = loop.wake(hourly(18, 2), mm::Budget());

  EXPECT_EQ(report.claimsMade, 2);
  EXPECT_EQ(report.transactionsSpent, 2);
  ASSERT_EQ(server.claimRequests().size(), 2u);
  EXPECT_EQ(server.claimRequests()[0], "{\"max\":2,\"holding\":[]}") << "never in the first claim of a wake";
  EXPECT_EQ(server.claimRequests()[1], "{\"max\":2,\"transactionsLeft\":17,\"holding\":[]}");
  // The fixture of task p1.20-69 is `max` and `transactionsLeft`; this claim is that with
  // task p1.20-70's `holding` appended, so the fixture is the claim's opening bytes to the byte.
  std::string fixture = readFile(fs::path(FIXTURES_DIR) / "ClaimRequestLeft.json");
  while (!fixture.empty() && (fixture.back() == '\n' || fixture.back() == '\r')) fixture.pop_back();
  ASSERT_GT(fixture.size(), 1u);
  EXPECT_EQ(server.claimRequests()[1].rfind(fixture.substr(0, fixture.size() - 1), 0), 0u)
      << "this wake's own number happens to be the fixture's: " << server.claimRequests()[1];
}

TEST_F(LoopTest, AWakeWithNoTransactionCapStatesNoneInItsLaterClaimsEither) {
  // `transactionsLeft` is what is left of a number the heartbeat stated, so a wake that proposed
  // none has nothing to say and leaves the member out of every claim - and still claims again.
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.sayMoreWaitsAfterEveryResult();
  server.queue(trace(14280));
  server.queue(trace(14281));
  mm::WakeIntent intent;
  intent.nextCheckInS = 3600;
  intent.maxClaimsThisWake = 2;

  const mm::WakeReport report = loop.wake(intent, mm::Budget());

  EXPECT_EQ(report.claimsMade, 2);
  ASSERT_EQ(server.claimRequests().size(), 2u);
  EXPECT_EQ(server.claimRequests()[0], "{\"max\":2,\"holding\":[]}");
  EXPECT_EQ(server.claimRequests()[1], "{\"max\":2,\"holding\":[]}")
      << "there is no cap, so there is nothing left of one";
}

TEST_F(LoopTest, EveryClaimOfAWakeIsPricedAsTheFirstIs) {
  // Four transactions and three claims allowed. Two traces spend two; a `status` at class `acl`
  // costs three, which is more than the two that are left, so it is **failed with wake budget**
  // and never put on the air - exactly as a job of the first claim would be - and the claim after
  // it is made all the same.
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.sayMoreWaitsAfterEveryResult();
  server.queue(std::vector<std::string>{trace(14290), trace(14291)});
  server.queue(fake::Job(14292, "status").atClass("acl").leasedUntil(kLease).json());
  server.queue(trace(14293));

  const mm::WakeReport report = loop.wake(hourly(4, 3), mm::Budget());

  EXPECT_EQ(report.claimsMade, 3);
  EXPECT_EQ(report.jobsClaimed, 4) << "two, then one, then one";
  EXPECT_EQ(report.jobsRun, 3);
  EXPECT_EQ(report.jobsNotRun, 1);
  EXPECT_EQ(report.transactionsSpent, 3) << "three traces; the status never went on the air";
  EXPECT_STREQ(report.claimsEndedBy, "the wake's claims");
  ASSERT_EQ(server.results().size(), 4u) << "no job a claim handed over is left leased and silent";
  EXPECT_EQ(server.results()[2].jobId, 14292);
  EXPECT_EQ(memberOf(server.results()[2].body, "outcome"), "failed");
  EXPECT_NE(server.results()[2].body.find("wake budget"), std::string::npos) << server.results()[2].body;
  ASSERT_EQ(server.claimRequests().size(), 3u);
  // And `max` is sized from the same arithmetic before each claim: two jobs while four
  // transactions could hold two, and one apiece after the two traces had spent two of them.
  EXPECT_EQ(server.claimRequests()[0], "{\"max\":2,\"holding\":[]}");
  EXPECT_EQ(server.claimRequests()[1], "{\"max\":1,\"transactionsLeft\":2,\"holding\":[]}");
  EXPECT_EQ(server.claimRequests()[2], "{\"max\":1,\"transactionsLeft\":2,\"holding\":[]}")
      << "the status spent nothing";
}

TEST_F(LoopTest, TheHeltecsLoopClaimsMaxAndWhatItHoldsHoweverOftenTheServerSaysMoreWaits) {
  // `loop()` makes one claim at its poll and does nothing with `jobsWaiting` in a result's answer:
  // a board that never sleeps claims again in thirty seconds, which is its next poll and not this
  // one (the pile's FOLLOWUPS.md). The one thing task p1.20-70 adds here is `holding`, empty while
  // this board keeps no result - because the claim's next poll **is** the second claim already.
  wideBudget();
  server.sayMoreWaitsAfterEveryResult();
  server.queue(trace(14300));
  server.queue(trace(14301));

  linkUp();
  ASSERT_TRUE(untilACall());  // config
  ASSERT_TRUE(untilACall());  // heartbeat
  ASSERT_TRUE(untilACall());  // the claim, the job and its result

  ASSERT_FALSE(server.claimRequests().empty());
  for (const std::string& request : server.claimRequests()) {
    EXPECT_EQ(request, "{\"max\":2,\"holding\":[]}") << "the Heltec's claim states max and what it holds";
  }
  ASSERT_FALSE(server.claimHoldings().empty());
  EXPECT_TRUE(server.claimHoldings()[0].empty()) << "nothing is kept, so the list is empty and is still written";
  ASSERT_FALSE(server.results().empty());
  EXPECT_TRUE(fake::followsShapeOf(server.results()[0].body, fake::withTheLastMembers(fake::contract("JobResultReport"))))
      << server.results()[0].body;
  EXPECT_EQ(std::count(server.calls().begin(), server.calls().end(), std::string("claim")), 1)
      << "one claim a pass, whatever the result's answer said";
}

// ---------------------------------------------------------------------------------------------
// A claim that was lost (task p1.20-70)
//
// The server leases the jobs of a claim in the moment it answers. When the answer does not arrive
// it holds leases this end knows nothing of: on 21 November 2026 the unit at Bellevue claimed at
// 19:11Z, the answer came back *http 200* without its body, and a download with one attempt was
// failed as *the exit node took this job and never reported a result*. So every claim now says
// what this exit node holds (`holding`), and a claim that did not come back whole is made once
// more in the same wake. The fake server behind these tests stands in for meshmaster.dk's task
// p4.47-254: it leases the jobs of a lost claim and hands them back to the next claim that says
// it does not hold them.

TEST_F(LoopTest, EveryClaimOfAWakeSaysWhatThisEndHoldsAndNothingHeldIsTheFixture) {
  // Nothing is kept, so the member is an **empty list** and not a member left out: `[]` tells the
  // server this exit node holds no job, where saying nothing would tell it this agent does not
  // say - and only on the first does it hand a lease back. The bytes are the contract fixture's.
  std::string fixture = readFile(fs::path(FIXTURES_DIR) / "ClaimRequestHoldingNothing.json");
  while (!fixture.empty() && (fixture.back() == '\n' || fixture.back() == '\r')) fixture.pop_back();
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.sayMoreWaitsAfterEveryResult();
  server.queue(trace(14440));
  server.queue(trace(14441));

  const mm::WakeReport report = loop.wake(hourly(0, 2), mm::Budget());

  EXPECT_EQ(report.claimsMade, 2);
  ASSERT_EQ(server.claimRequests().size(), 2u);
  for (const std::string& request : server.claimRequests()) {
    EXPECT_EQ(request, fixture) << "a wake with no transaction cap states nothing but max and what it holds";
  }
  ASSERT_EQ(server.claimHoldings().size(), 2u);
  for (const std::vector<long long>& said : server.claimHoldings()) EXPECT_TRUE(said.empty());
}

TEST_F(LoopTest, TheEveningOfTheTwentyFirstOfNovemberIsAClaimLostAndOneMadeAgainAtOnce) {
  // 19:11Z at Bellevue: the claim went out, the server leased it two jobs, and the answer came
  // back 200 with no body. The second claim is made at once, with the same `max` and `holding`
  // empty - this end holds nothing, because it never learned of the two - and the server hands
  // both back with no attempt spent. The wake runs them and reports them.
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.loseTheAnswerToClaims(1);
  server.queue(std::vector<std::string>{trace(39302), trace(39312)});

  const mm::WakeReport report = loop.wake(hourly(), mm::Budget());

  EXPECT_EQ(report.claimsLost, 1);
  EXPECT_EQ(report.claimsMade, 1) << "the first did not come back; the second is the claim this wake made";
  EXPECT_EQ(server.claimCalls(), 2) << "one more, and only one";
  EXPECT_EQ(report.claim, mm::StepOutcome::Done);
  EXPECT_EQ(report.jobsClaimed, 2);
  EXPECT_EQ(report.jobsRun, 2) << "the two jobs the lost answer had leased ran all the same";
  EXPECT_EQ(report.jobsNotRun, 0);
  EXPECT_EQ(loop.counters().claimFailures, 0u) << "a claim that came back the second time is no failure";
  ASSERT_EQ(server.claimRequests().size(), 2u);
  EXPECT_EQ(server.claimRequests()[0], "{\"max\":2,\"holding\":[]}");
  EXPECT_EQ(server.claimRequests()[1], "{\"max\":2,\"holding\":[]}") << "the same max, and nothing held";
  EXPECT_EQ(server.leasedAndLost(), 0u) << "both leases were handed back on the empty holding";
  ASSERT_EQ(server.results().size(), 2u);
  EXPECT_EQ(server.results()[0].jobId, 39302);
  EXPECT_EQ(server.results()[1].jobId, 39312);
  EXPECT_TRUE(fake::LogCapture::the().holds("asked once more"));
}

TEST_F(LoopTest, AClaimWhoseAnswerIsLostTwiceEndsTheWakesJobsAndCountsOneFailure) {
  // One more claim, not a loop: a second answer that does not come back ends the wake's jobs
  // exactly as a failed claim did before this task, and the pair counts **one** claimFailures.
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.loseTheAnswerToClaims(2);
  server.queue(std::vector<std::string>{trace(14450), trace(14451)});

  const mm::WakeReport report = loop.wake(hourly(12, 4), mm::Budget());

  EXPECT_EQ(report.claimsLost, 1);
  EXPECT_EQ(report.claimsMade, 0);
  EXPECT_EQ(server.claimCalls(), 2) << "two, and no third";
  EXPECT_EQ(report.claim, mm::StepOutcome::Failed);
  EXPECT_STREQ(report.claimsEndedBy, "") << "no claim was made, so the step's outcome is the answer";
  EXPECT_EQ(report.jobsRun, 0);
  EXPECT_EQ(loop.counters().claimFailures, 1u) << "once for the pair, not once each";
  EXPECT_GT(report.sleepAtLeastS, 0u) << "a failed claim still backs off";
}

TEST_F(LoopTest, AClaimTheServerRefusedIsNotMadeAgain) {
  // A 4xx, a 5xx and a 429 are the server having spoken: it leased nothing, it said so, and
  // asking again in the same breath would only be refused again.
  for (fake::FakeUplink::Fault refusal : {fake::FakeUplink::Fault::RateLimited, fake::FakeUplink::Fault::ServerError,
                                          fake::FakeUplink::Fault::Discard}) {
    server.answerAgain();
    server.forgetQueued();
    server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
    server.failClaims(refusal, 1);
    server.queue(trace(14460));
    const int before = server.claimCalls();
    const uint32_t failuresBefore = loop.counters().claimFailures;

    const mm::WakeReport report = loop.wake(hourly(12, 4), mm::Budget());

    EXPECT_EQ(report.claimsLost, 0) << "http " << static_cast<int>(refusal);
    EXPECT_EQ(server.claimCalls() - before, 1) << "one claim and no second";
    EXPECT_EQ(report.claim, mm::StepOutcome::Failed);
    EXPECT_EQ(loop.counters().claimFailures - failuresBefore, 1u);
    EXPECT_EQ(report.jobsRun, 0);
    EXPECT_EQ(server.leasedAndLost(), 0u) << "the server leased nothing: it refused the claim";
    // Past whatever wait that refusal earned, so the next round is a wake that sends something.
    platform.advance((report.sleepAtLeastS + 1) * 1000);
  }
}

TEST_F(LoopTest, AJobHandedOverAgainWhoseResultThisEndKeepsIsNotRunAndItsKeptResultIsPosted) {
  // The byte cap kept the result of 14420 for the next wake, so the server never had one: a
  // server that does not read `holding` may well hand the job over again. It is **not run a
  // second time** - nothing goes on the air for a job this end has already answered - and the
  // result it kept is what goes back. The claim says so first: 14420 is in its `holding`.
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.queue(trace(14420));
  mm::Budget tight;
  tight.postBytes = 1;  // no result this firmware writes is one byte long

  const mm::WakeReport first = loop.wake(hourly(), tight);
  ASSERT_EQ(first.jobsRun, 1);
  ASSERT_EQ(first.resultsKept, 1);
  ASSERT_TRUE(server.results().empty());
  ASSERT_EQ(server.claimHoldings().size(), 1u);
  EXPECT_TRUE(server.claimHoldings()[0].empty()) << "nothing was held when that claim went out";

  // The next wake. The kept result's own post fails once, so it is still in the buffer when the
  // claim goes out - and the server hands 14420 over again.
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.failResults(fake::FakeUplink::Fault::Unreachable, 1);
  server.queue(trace(14420));

  const mm::WakeReport again = loop.wake(hourly(), mm::Budget());

  ASSERT_EQ(server.claimHoldings().size(), 2u);
  ASSERT_EQ(server.claimHoldings()[1].size(), 1u);
  EXPECT_EQ(server.claimHoldings()[1][0], 14420) << "a kept result's id is what this end holds";
  ASSERT_EQ(server.claimRequests().size(), 2u);
  EXPECT_EQ(server.claimRequests()[1], "{\"max\":2,\"holding\":[14420]}");
  EXPECT_EQ(again.jobsClaimed, 1);
  EXPECT_EQ(again.jobsHandedOverAgain, 1);
  EXPECT_EQ(again.jobsRun, 0) << "a job handed over twice is run once";
  EXPECT_EQ(again.jobsNotRun, 0) << "and it is not refused either: it was answered the first time";
  EXPECT_EQ(again.transactionsSpent, 0) << "nothing went on the air";
  EXPECT_EQ(again.jobs, mm::StepOutcome::Done);
  ASSERT_EQ(server.results().size(), 1u) << "the kept result is what the server is handed";
  EXPECT_EQ(server.results()[0].jobId, 14420);
  EXPECT_EQ(jobs.queueDepth(), 0) << "and the buffer let it go once the server took it";
  EXPECT_EQ(jobs.handedOverAgain(), 1u);
  EXPECT_TRUE(fake::LogCapture::the().holds("was handed over again and this exit node keeps its result"));
}

TEST_F(LoopTest, AClaimWhoseAnswerWasLostIsNotMadeAgainWithNoUplinkSecondsLeft) {
  // The second claim is a call like any other and is made only while the wake has seconds at the
  // server for it: three of them here, which the config, the heartbeat and the first claim spend
  // exactly. The wake ends as a failed claim ends it, and the next wake's claim says `holding`.
  server.setCallMs(1000);
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.loseTheAnswerToClaims(1);
  server.queue(trace(14470));
  mm::Budget budget;
  budget.uplinkSeconds = 3;

  const mm::WakeReport report = loop.wake(hourly(12, 4), budget);

  EXPECT_EQ(report.claimsLost, 0) << "there were no seconds to ask again in";
  EXPECT_EQ(server.claimCalls(), 1);
  EXPECT_EQ(report.uplinkMs, 3000u) << "the config, the heartbeat and the one claim";
  EXPECT_EQ(report.claim, mm::StepOutcome::Failed);
  EXPECT_EQ(loop.counters().claimFailures, 1u);
  EXPECT_EQ(server.leasedAndLost(), 1u) << "the lease the server holds is for the sweep, not this wake";
}

TEST_F(LoopTest, AJobTheWakeHasNoTimeForIsFailedWithWakeBudgetAndItsResultIsPosted) {
  // A config read of the default list is thirty-three transactions, which at the conservative
  // budget of §8 is the better part of half an hour: a wake with a minute cannot finish it. It
  // is **not** put on the air and it is **not** left leased and silent - the result goes back
  // with *wake budget* in its log, which is what the server reads.
  server.answerHeartbeat(mm::kDefaultMaxTransactionsPerMinute, mm::kDefaultMinGapSeconds, 3600, true,
                         platform.clock().now());
  server.queue(fake::Job(14020, "config.read")
                   .atClass("admin")
                   .leasedUntil(kNow + 1800)
                   .withAdminPassword("adm1n-pass")
                   .withAclLevel(mm::kPermReadOnly)
                   .json());
  mm::Budget budget;
  budget.wakeSeconds = 60;

  const mm::WakeReport report = loop.wake(hourly(60), budget);

  EXPECT_EQ(report.jobsClaimed, 1);
  EXPECT_EQ(report.jobsRun, 0);
  EXPECT_EQ(report.jobsNotRun, 1);
  EXPECT_EQ(report.jobs, mm::StepOutcome::NoTime);
  EXPECT_EQ(report.transactionsSpent, 0) << "nothing went on the air for it";
  EXPECT_EQ(mesh.sends().size(), 0u) << "and the radio was never asked";
  ASSERT_EQ(server.results().size(), 1u) << "a job claimed is always answered";
  const std::string body = server.results()[0].body;
  EXPECT_EQ(server.results()[0].jobId, 14020);
  EXPECT_EQ(memberOf(body, "outcome"), "failed") << body;
  EXPECT_EQ(memberOf(body, "transactions"), "0") << body;
  EXPECT_NE(body.find("wake budget"), std::string::npos) << body;
  EXPECT_TRUE(fake::followsShapeOf(body, fake::withTheLastMembers(fake::contract("JobResultReport")))) << body;
  EXPECT_EQ(loop.counters().consecutiveFailures, 0u) << "the budget is not a failure of the server's";
}

TEST_F(LoopTest, AJobTheWakesTransactionCapHasNoRoomForIsFailedTheSameWay) {
  // The same rule, counted in transactions rather than seconds: the first job spends what the
  // wake had, and the second - claimed in the same breath - is answered without being sent.
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.queue(std::vector<std::string>{
      fake::Job(14030, "status")
          .atClass("acl")
          .leasedUntil(kLease)
          .withAclLevel(mm::kPermReadOnly)
          .withPayload("{\"version\":false}")
          .groupedWith(14031)
          .json(),
      fake::Job(14031, "telemetry")
          .atClass("acl")
          .leasedUntil(kLease)
          .withAclLevel(mm::kPermReadOnly)
          .json(),
  });
  // Four transactions buy two jobs at the cheapest price, and the first is priced at all four of
  // them - a login, the status request, and the ACL restore with the blank login that checks it
  // (task p1.10-48) - so the second will not fit. What it *spends* is the two it needed.
  const mm::WakeReport report = loop.wake(hourly(4), mm::Budget());

  ASSERT_EQ(server.claimMaxes().size(), 1u);
  EXPECT_EQ(report.jobsClaimed, 2);
  EXPECT_EQ(report.jobsRun, 1);
  EXPECT_EQ(report.jobsNotRun, 1);
  EXPECT_EQ(report.jobs, mm::StepOutcome::NoBudget);
  ASSERT_EQ(server.results().size(), 2u) << "both jobs are answered, whatever happened to them";
  EXPECT_EQ(memberOf(server.results()[1].body, "outcome"), "failed");
  EXPECT_NE(server.results()[1].body.find("wake budget"), std::string::npos) << server.results()[1].body;
  EXPECT_LE(report.transactionsSpent, 4) << "the cap was not exceeded";
}

TEST_F(LoopTest, AWakePricesTheRemovalOfOurOwnKeyAsItPricesTheRestore) {
  // `acl: 0` is the removal that stands in for the restore where this exit node's key should hold
  // nothing (task p1.10-50): one more line on the air, and the wake's estimate counts it exactly
  // as it counts a restore - `transactionsOf` asks whether the claim carried a level and not what
  // the level was, and `kTransactionsForAclRestore` is the line **and** the blank login that
  // checks it when the line is not answered (task p1.10-48). So this job is priced at four and a
  // cap of three has no room for it, and the reason the server is told names the number.
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.queue(fake::Job(14032, "cli")
                   .atClass("admin")
                   .leasedUntil(kLease)
                   .withAdminPassword("adm1n-pass")
                   .withAclLevel(0)
                   .withPayload("{\"command\":\"set tx 20\"}")
                   .json());

  const mm::WakeReport refused = loop.wake(hourly(3), mm::Budget());

  EXPECT_EQ(refused.jobsClaimed, 1);
  EXPECT_EQ(refused.jobsRun, 0);
  EXPECT_EQ(refused.jobsNotRun, 1);
  EXPECT_EQ(refused.jobs, mm::StepOutcome::NoBudget);
  EXPECT_EQ(mesh.sends().size(), 0u) << "nothing went on the air for it";
  ASSERT_EQ(server.results().size(), 1u) << "a job claimed is always answered";
  EXPECT_EQ(memberOf(server.results()[0].body, "outcome"), "failed");
  EXPECT_NE(server.results()[0].body.find("needs about 4"), std::string::npos) << server.results()[0].body;

  // The same job with no level in its claim is the two it has always been, and the same cap runs
  // it: what the difference prices is the removal and nothing else.
  server.queue(fake::Job(14033, "cli")
                   .atClass("admin")
                   .leasedUntil(kLease)
                   .withAdminPassword("adm1n-pass")
                   .withPayload("{\"command\":\"set tx 20\"}")
                   .json());

  const mm::WakeReport ran = loop.wake(hourly(3), mm::Budget());

  EXPECT_EQ(ran.jobsRun, 1);
  EXPECT_EQ(ran.jobsNotRun, 0);
  EXPECT_EQ(ran.transactionsSpent, 2) << "the login and the line";
  ASSERT_EQ(server.results().size(), 2u);
  EXPECT_EQ(memberOf(server.results()[1].body, "outcome"), "ok") << server.results()[1].body;
  EXPECT_EQ(mesh.timesSent("setperm " + self() + " 0"), 0);
}

TEST_F(LoopTest, AJobTheMeshCannotCarryIsDeclinedBeforeItIsPricedAgainstTheWake) {
  // The 1.6 review's third finding (task p1.7-25). The heartbeat does not advertise a type the
  // mesh declines, so the server routes none of it here - but a job **bound** to this agent, or
  // one claimed before a heartbeat said so, arrives all the same. A wake prices each claimed job
  // before it runs it, and priced first this one came back `failed`, *wake budget*: a wake too
  // small for a job this unit would never run at all, and a reason the server cannot act on.
  // Asked first, the answer is `unsupported` at no transaction - the same answer `loop()` gives
  // the same job, and the only one that is true of it.
  // The same job under the same tight wake, twice: once on a mesh that **can** carry a trace,
  // where the answer is the budget's and right, and once on a mesh that cannot. A trace is
  // estimated at its one transaction's gap plus a reply - nine seconds at this budget - and this
  // wake has five, so the price is what the old code reached first for both of them.
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.queue(fake::Job(14040, "trace").atClass("none").leasedUntil(kLease).json());
  mm::Budget tight;
  tight.wakeSeconds = 5;

  const mm::WakeReport outOfTime = loop.wake(hourly(), tight);

  EXPECT_EQ(outOfTime.jobsClaimed, 1);
  EXPECT_EQ(outOfTime.jobsRun, 0);
  EXPECT_EQ(outOfTime.jobsNotRun, 1);
  EXPECT_EQ(outOfTime.jobs, mm::StepOutcome::NoTime);
  ASSERT_EQ(server.results().size(), 1u);
  EXPECT_EQ(memberOf(server.results()[0].body, "outcome"), "failed") << "a mesh that carries a trace ran out of time";
  EXPECT_NE(server.results()[0].body.find("wake budget"), std::string::npos) << server.results()[0].body;

  // And now the mesh cannot carry it. Nothing else about the wake changes.
  mesh.cannotServe("trace");
  server.queue(fake::Job(14041, "trace").atClass("none").leasedUntil(kLease).json());

  const mm::WakeReport declined = loop.wake(hourly(), tight);

  EXPECT_EQ(declined.jobsClaimed, 1);
  EXPECT_EQ(declined.jobsRun, 1) << "the run is where the decline happens, at no transaction";
  EXPECT_EQ(declined.jobsNotRun, 0) << "it was not priced out of the wake";
  EXPECT_EQ(declined.jobs, mm::StepOutcome::Done);
  EXPECT_EQ(declined.transactionsSpent, 0) << "nothing went on the air for it";
  EXPECT_EQ(mesh.sends().size(), 0u) << "and the radio was never asked, in either wake";
  EXPECT_EQ(mesh.logins(), 0);
  ASSERT_EQ(server.results().size(), 2u) << "a job claimed is always answered";
  const std::string body = server.results()[1].body;
  EXPECT_EQ(server.results()[1].jobId, 14041);
  EXPECT_EQ(memberOf(body, "outcome"), "unsupported") << body;
  EXPECT_EQ(memberOf(body, "transactions"), "0") << body;
  EXPECT_NE(body.find("this mesh cannot carry a "), std::string::npos) << body;
  EXPECT_EQ(body.find("wake budget"), std::string::npos) << "the reason is the mesh's, not the budget's: " << body;
  EXPECT_TRUE(fake::followsShapeOf(body, fake::withTheLastMembers(fake::contract("JobResultReport")))) << body;
  EXPECT_EQ(loop.counters().consecutiveFailures, 0u) << "neither answer is a failure of the server's";
}

// ---- a local job is priced as local (task p1.10-43) ------------------------------------------
//
// Task p1.10-40 made a job the mesh answers **without the air** skip the airtime gate while it
// runs. The wake prices a claimed job **before** it runs, and priced it as air: `n x
// (minGapSeconds + loginMs)`, which for a 34-line `config.read` of a unit's own repeater is 952 s,
// nearly all of it gaps for air it was never going to use. The tests below are the line that
// arithmetic drew and which side of it the same job falls on now - the Walter's pile-9 follow-up
// *The wake still prices a local job as air*, with its arithmetic, on the host.

TEST_F(LoopTest, ALocalJobIsPricedAtItsRepliesAndTheSameJobOnTheAirIsStillRefused) {
  // A wake of 400 s is between the two prices: above the 272 s of thirty-four reply waits and far
  // below the 952 s of thirty-four gaps. The **same job** is priced against it twice, and the only
  // thing that differs is which repeater the mesh's door is keyed to.
  ASSERT_GT(kReadOnTheAirS, 400u);
  ASSERT_LT(kReadThroughTheDoorS, 400u);
  server.answerHeartbeat(mm::kDefaultMaxTransactionsPerMinute, mm::kDefaultMinGapSeconds, 3600, true,
                         platform.clock().now());
  // The door of this repeater - the Walter's own radio (`LinkMesh::setOwnKey`) - and the admin
  // session a local job gets from the empty login (task p1.10-41), which this fake answers at the
  // level its ACL holds this board's key at.
  mesh.setLocalDoorKey(repeater());
  mesh.grant(self(), mm::kPermAdmin);
  mm::Budget budget;
  budget.wakeSeconds = 400;
  server.queue(fake::Job(14050, "config.read")
                   .atClass("admin")
                   .leasedUntil(kNow + 1800)
                   .withAdminPassword("adm1n-pass")
                   .withPayload(thirtyKeyPayload(mesh))
                   .json());

  const mm::WakeReport local = loop.wake(hourly(60), budget);

  EXPECT_EQ(local.jobsClaimed, 1);
  EXPECT_EQ(local.jobsRun, 1) << "priced at its replies, the read fits this wake";
  EXPECT_EQ(local.jobsNotRun, 0);
  EXPECT_EQ(local.jobs, mm::StepOutcome::Done);
  EXPECT_EQ(local.transactionsSpent, 0) << "and none of it went on the air";
  ASSERT_EQ(server.results().size(), 1u);
  const std::string done = server.results()[0].body;
  EXPECT_EQ(server.results()[0].jobId, 14050);
  EXPECT_EQ(memberOf(done, "outcome"), "ok") << done;
  EXPECT_EQ(memberOf(done, "transactions"), "0") << done;
  EXPECT_EQ(done.find("wake budget"), std::string::npos) << "the job that used to be refused: " << done;
  EXPECT_GT(mesh.mostInAnyMinute(), mm::kDefaultMaxTransactionsPerMinute)
      << "thirty-four exchanges inside one minute, which no budget of the air would allow";
  EXPECT_LT(platform.millis(), 400u * 1000u) << "and the wake it was priced against really held it";

  // The same job, the same wake, and a door keyed to **another** repeater: priced as air, 952 s,
  // and refused exactly as it was before this task - `failed`, *wake budget*, nothing sent.
  mesh.setLocalDoorKey(self());
  server.queue(fake::Job(14051, "config.read")
                   .atClass("admin")
                   .leasedUntil(kNow + 1800)
                   .withAdminPassword("adm1n-pass")
                   .withPayload(thirtyKeyPayload(mesh))
                   .json());
  const size_t sendsBefore = mesh.sends().size();

  const mm::WakeReport onTheAir = loop.wake(hourly(60), budget);

  EXPECT_EQ(onTheAir.jobsClaimed, 1);
  EXPECT_EQ(onTheAir.jobsRun, 0) << "a door for somebody else's repeater is no door for this job";
  EXPECT_EQ(onTheAir.jobsNotRun, 1);
  EXPECT_EQ(onTheAir.jobs, mm::StepOutcome::NoTime);
  EXPECT_EQ(onTheAir.transactionsSpent, 0) << "nothing went on the air for it either";
  EXPECT_EQ(mesh.sends().size(), sendsBefore) << "and the radio was never asked";
  ASSERT_EQ(server.results().size(), 2u) << "a job claimed is always answered";
  const std::string refused = server.results()[1].body;
  EXPECT_EQ(server.results()[1].jobId, 14051);
  EXPECT_EQ(memberOf(refused, "outcome"), "failed") << refused;
  EXPECT_EQ(memberOf(refused, "transactions"), "0") << refused;
  EXPECT_NE(refused.find("needs about 952 s"), std::string::npos) << "the air's price, unmoved: " << refused;
  EXPECT_EQ(refused.find("answered without the air"), std::string::npos) << refused;
  EXPECT_TRUE(fake::followsShapeOf(refused, fake::withTheLastMembers(fake::contract("JobResultReport")))) << refused;
  EXPECT_EQ(loop.counters().consecutiveFailures, 0u) << "neither answer is a failure of the server's";
}

TEST_F(LoopTest, ALocalJobTooLargeForItsWakeIsRefusedAtTheLocalPriceAndSaysSo) {
  // The bound has not gone away, it has moved: a wake of 100 s cannot hold even the reply waits,
  // and the refusal says what the job was priced at and why that price - which is what the server
  // reads, and a bench after it.
  ASSERT_GT(kReadThroughTheDoorS, 100u);
  server.answerHeartbeat(mm::kDefaultMaxTransactionsPerMinute, mm::kDefaultMinGapSeconds, 3600, true,
                         platform.clock().now());
  mesh.setLocalDoorKey(repeater());
  mesh.grant(self(), mm::kPermAdmin);
  server.queue(fake::Job(14052, "config.read")
                   .atClass("admin")
                   .leasedUntil(kNow + 1800)
                   .withAdminPassword("adm1n-pass")
                   .withPayload(thirtyKeyPayload(mesh))
                   .json());
  mm::Budget budget;
  budget.wakeSeconds = 100;

  const mm::WakeReport report = loop.wake(hourly(60), budget);

  EXPECT_EQ(report.jobsRun, 0);
  EXPECT_EQ(report.jobsNotRun, 1);
  EXPECT_EQ(report.jobs, mm::StepOutcome::NoTime);
  ASSERT_EQ(server.results().size(), 1u);
  const std::string body = server.results()[0].body;
  EXPECT_EQ(memberOf(body, "outcome"), "failed") << body;
  EXPECT_EQ(memberOf(body, "transactions"), "0") << body;
  EXPECT_NE(body.find("needs about 272 s"), std::string::npos) << "the replies, not the gaps: " << body;
  EXPECT_NE(body.find("answered without the air"), std::string::npos) << body;
  EXPECT_EQ(body.find("needs about 952 s"), std::string::npos) << body;
  EXPECT_TRUE(fake::followsShapeOf(body, fake::withTheLastMembers(fake::contract("JobResultReport")))) << body;
}

// The wake's **transaction** cap is the other half of the price, and a local job is not under it
// at all: it spends none, so a cap on the air has nothing of it to refuse. The *claim* is still
// sized by that cap - a wake with no transactions left asks for no jobs, local or not, because
// nothing can know which a claim will bring back - so this is about jobs already claimed, under
// the very cap that turned the second of them away when they were priced as air.
TEST_F(LoopTest, ALocalJobCostsTheWakesTransactionCapNothing) {
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  mesh.setLocalDoorKey(repeater());
  mesh.grant(self(), mm::kPermAdmin);
  server.queue(std::vector<std::string>{
      fake::Job(14060, "status")
          .atClass("acl")
          .leasedUntil(kLease)
          .withAclLevel(mm::kPermReadOnly)
          .withPayload("{\"version\":false}")
          .groupedWith(14061)
          .json(),
      fake::Job(14061, "telemetry").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly).json(),
  });

  // Four transactions - the cap of AJobTheWakesTransactionCapHasNoRoomForIsFailedTheSameWay,
  // where the first job spent three of them and the second would not fit. Through the door the
  // first spends none, so the second fits.
  const mm::WakeReport report = loop.wake(hourly(4), mm::Budget());

  EXPECT_EQ(report.jobsClaimed, 2);
  EXPECT_EQ(report.jobsRun, 2) << "neither job was priced out: both are answered off the air";
  EXPECT_EQ(report.jobsNotRun, 0);
  EXPECT_EQ(report.jobs, mm::StepOutcome::Done);
  EXPECT_EQ(report.transactionsSpent, 0);
  ASSERT_EQ(server.results().size(), 2u);
  EXPECT_EQ(memberOf(server.results()[0].body, "outcome"), "ok") << server.results()[0].body;
  EXPECT_EQ(memberOf(server.results()[1].body, "outcome"), "ok") << server.results()[1].body;
  EXPECT_EQ(server.results()[1].body.find("wake budget"), std::string::npos) << server.results()[1].body;
}

TEST_F(LoopTest, NoWakeEverLeavesAJobLeasedAndSilent) {
  // The property, over a spread of budgets, transaction caps, byte caps and claims: **every job a
  // claim handed over is answered** - posted in the wake that ran it, or kept in the offline
  // buffer and posted by a later one - and the results reach the server **in the order they were
  // made**, under any cap. Nothing is dropped and nothing is left leased and silent. The
  // randomness is seeded, so a failure is the same failure twice.
  //
  // Since task p1.6-21 the byte cap is part of it: every other round is metered, which also means
  // every other round starts with results in the buffer from the one before. `owed` is what has
  // been claimed and not yet posted, and the invariant that ties the two halves together is
  // `owed.size() == jobs.queueDepth()` - what is owed is exactly what the buffer holds.
  //
  // Since task p1.6-22 the sleep is part of it: every fifth round the unit **deep-sleeps** - the
  // loop and the runner are destroyed and built again from `state()` and the image the store
  // holds - so what is owed has to survive the sleep as well, and does, because the store keeps
  // it: the invariant holds on the boot after the sleep exactly as it held before.
  uint32_t seed = 0x1f35c6d1u;
  const auto next = [&seed]() {
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
  };
  const char* const shapes[] = {"trace", "status", "telemetry", "config.read", "cli"};

  std::set<long long> owed;             // claimed, not yet posted: the buffer's contents
  std::vector<long long> postedInOrder; // every result the server was handed, in the order it came

  fake::FakeRetained store;
  Boot unit = boot(store);
  int sleeps = 0;

  for (int round = 0; round < 24; round++) {
    if (round > 0 && round % 5 == 0) {
      // The deep sleep: the RAM is gone, the state and the image come back, and nothing owed is
      // lost with it.
      unit = boot(store, &unit);
      EXPECT_TRUE(unit.restored) << "round " << round << ": the image was not read back";
      EXPECT_EQ(owed.size(), static_cast<size_t>(unit.jobs->queueDepth())) << "round " << round << ": the sleep lost a result";
      sleeps++;
    }
    server.forgetCalls();
    server.forgetQueued();
    const uint32_t lease = platform.clock().now() + 1800;
    std::vector<std::string> batch;
    std::vector<long long> queuedIds;
    const int howMany = 1 + static_cast<int>(next() % 3u);
    for (int i = 0; i < howMany; i++) {
      const char* type = shapes[next() % (sizeof shapes / sizeof shapes[0])];
      fake::Job job(20000 + round * 10 + i, type);
      job.leasedUntil(lease);
      if (std::strcmp(type, "trace") != 0) {
        job.atClass(std::strcmp(type, "config.read") == 0 || std::strcmp(type, "cli") == 0 ? "admin" : "acl")
            .withAclLevel(mm::kPermReadOnly)
            .withAdminPassword("adm1n-pass");
      }
      if (std::strcmp(type, "cli") == 0) job.withPayload("{\"command\":\"get name\"}");
      queuedIds.push_back(20000 + round * 10 + i);
      batch.push_back(job.json());
    }
    server.queue(batch);
    server.answerHeartbeat(mm::kDefaultMaxTransactionsPerMinute, mm::kDefaultMinGapSeconds, 3600, true,
                           platform.clock().now());

    mm::Budget budget;
    budget.wakeSeconds = 1 + next() % 400u;
    // Every other round is on a metered plan, and a cap of a few hundred to a few thousand bytes
    // is one result's worth or two: so some rounds post everything, some post what fits and keep
    // the rest, and the round after a metered one begins with a buffer to drain.
    const bool metered = round % 2 == 0;
    if (metered) budget.postBytes = 300 + next() % 3000u;
    const mm::WakeReport report = unit.loop->wake(hourly(1 + static_cast<int>(next() % 8u)), budget);

    ASSERT_EQ(report.jobsRun + report.jobsNotRun, report.jobsClaimed)
        << "round " << round << ": a claimed job was neither run nor answered";
    // A claim takes the oldest of what is queued, in order, so the first `jobsClaimed` ids of
    // this round are the ones this wake is answerable for.
    ASSERT_LE(static_cast<size_t>(report.jobsClaimed), queuedIds.size());
    for (int i = 0; i < report.jobsClaimed; i++) owed.insert(queuedIds[static_cast<size_t>(i)]);
    for (const fake::PostedResult& posted : server.results()) {
      postedInOrder.push_back(posted.jobId);
      owed.erase(posted.jobId);
    }
    // What is owed is exactly what the buffer holds: nothing claimed is forgotten, and nothing
    // is waiting that was not claimed.
    EXPECT_EQ(owed.size(), static_cast<size_t>(unit.jobs->queueDepth())) << "round " << round;
    EXPECT_EQ(unit.jobs->resultsDropped(), 0u) << "round " << round << ": a result was lost";
    if (metered) {
      EXPECT_LE(report.bytesPosted, budget.postBytes) << "round " << round << ": the byte cap was passed";
    }
    // And whatever was left behind is still queued and bound to nothing, for the next wake.
    EXPECT_EQ(server.queuedJobs(), queuedIds.size() - static_cast<size_t>(report.jobsClaimed)) << "round " << round;
    // And the cap was honoured, which is the other half of the promise to the server.
    EXPECT_LE(report.transactionsSpent, 8 + 33) << "round " << round;
  }

  EXPECT_EQ(sleeps, 4);
  // One wake with no cap at the end, after one more sleep: the buffer drains, and then **every**
  // job any round claimed has a posted result.
  unit = boot(store, &unit);
  server.forgetCalls();
  server.forgetQueued();
  server.answerHeartbeat(mm::kDefaultMaxTransactionsPerMinute, mm::kDefaultMinGapSeconds, 3600, false,
                         platform.clock().now());
  const mm::WakeReport drain = unit.loop->wake(hourly(), mm::Budget());
  EXPECT_EQ(drain.resultsKept, 0);
  for (const fake::PostedResult& posted : server.results()) {
    postedInOrder.push_back(posted.jobId);
    owed.erase(posted.jobId);
  }
  EXPECT_TRUE(owed.empty()) << owed.size() << " claimed job(s) were never answered, the first being " << *owed.begin();
  EXPECT_EQ(unit.jobs->queueDepth(), 0);
  EXPECT_EQ(unit.jobs->resultsDropped(), 0u);
  EXPECT_EQ(unit.loop->keptImagesRefused(), 0u);
  // The order: ids were handed out in increasing order and a result is made as its job ends, so
  // the server saw them in the order they were made if and only if this list is increasing.
  ASSERT_FALSE(postedInOrder.empty());
  for (size_t i = 1; i < postedInOrder.size(); i++) {
    EXPECT_GT(postedInOrder[i], postedInOrder[i - 1])
        << "result " << i << " (job " << postedInOrder[i] << ") reached the server out of order";
  }
}

TEST_F(LoopTest, AWakeTakesTheServersTimeBeforeAnyResultIsStamped) {
  // The Walter sets the radio's clock before anything else and has the server's time from the
  // heartbeat: so a board with no clock of its own still stamps its results with a real time,
  // because the heartbeat comes before the first job in a wake as it does in a pass.
  platform.fakeClock().unset();
  ASSERT_FALSE(platform.clock().hasTime());
  server.answerHeartbeat(60, 1, 3600, true, kNow);
  server.setServerTime(kNow);
  server.queue(fake::Job(14040, "trace").leasedUntil(kNow + 1800).json());

  const mm::WakeReport report = loop.wake(hourly(), mm::Budget());

  EXPECT_EQ(report.serverTime, kNow);
  EXPECT_TRUE(platform.clock().hasTime()) << "the heartbeat's reply is where the clock came from";
  EXPECT_EQ(platform.fakeClock().serverTimesTaken(), 1);
  ASSERT_EQ(server.results().size(), 1u);
  uint32_t startedAt = 0;
  ASSERT_TRUE(mm::parseUtc(memberOf(server.results()[0].body, "startedAt").c_str(), startedAt))
      << server.results()[0].body;
  EXPECT_GE(startedAt, kNow) << "the result's timestamps are the server's and not 1970";
  EXPECT_LE(startedAt, kNow + 600);
}

TEST_F(LoopTest, AByteCapPostsAsManyBatchesAsItFitsAndTheRestWaitForTheNextWake) {
  server.answerHeartbeat(60, 1, 3600, false, platform.clock().now());

  // What one batch of twenty costs is learned rather than guessed.
  for (uint8_t i = 0; i < mm::kObservationBatchSize; i++) loop.ring().push(advert(i, platform.millis()));
  const mm::WakeReport measuring = loop.wake(hourly(), mm::Budget());
  ASSERT_EQ(measuring.batchesPosted, 1);
  ASSERT_EQ(server.observations().size(), 1u);
  const size_t oneBatch = server.observations()[0].size();
  EXPECT_EQ(measuring.bytesPosted, oneBatch);

  // Forty adverts and a cap that fits one batch and not a byte more: twenty go, twenty stay.
  server.forgetCalls();
  const uint32_t heardAt = platform.millis();
  const uint32_t heardAtEpoch = platform.clock().now();
  // The same names as the batch that was measured, so that the first twenty of these are that
  // batch to the byte: "Repeater 100" is a longer line than "Repeater 0" and would not be.
  for (uint8_t i = 0; i < 40; i++) loop.ring().push(advert(i, heardAt));
  mm::Budget budget;
  budget.postBytes = oneBatch + 1;

  const mm::WakeReport capped = loop.wake(hourly(), budget);

  EXPECT_EQ(capped.batchesPosted, 1) << "as many batches as the byte cap allows, and no more";
  EXPECT_EQ(capped.observationsPosted, static_cast<int>(mm::kObservationBatchSize));
  EXPECT_EQ(capped.observationsLeft, 20);
  EXPECT_EQ(capped.observations, mm::StepOutcome::NoBudget);
  EXPECT_LE(capped.bytesPosted, budget.postBytes);
  EXPECT_EQ(loop.ring().size(), 20u) << "the rest stay in the ring; nothing is dropped";
  EXPECT_EQ(loop.ring().dropped(), 0u);

  // An hour later, a wake with room posts them **with the moment they were heard** - the ring's
  // own rule, and what makes a late batch worth keeping at all.
  server.forgetCalls();
  platform.advanceSeconds(3600);
  const mm::WakeReport later = loop.wake(hourly(), mm::Budget());
  EXPECT_EQ(later.observationsPosted, 20);
  EXPECT_EQ(loop.ring().size(), 0u);
  ASSERT_EQ(server.observations().size(), 1u);
  const std::string items = memberOf(server.observations()[0], "items");
  uint32_t at = 0;
  ASSERT_TRUE(mm::parseUtc(memberOf(items, "at").c_str(), at)) << items;
  EXPECT_LE(at, heardAtEpoch + 2) << "an hour late, and still stamped with when it was heard";
  EXPECT_GE(at + 2, heardAtEpoch);
  EXPECT_GE(platform.clock().now() - at, 3500u);
}

// ---------------------------------------------------------------------------------------------
// A wake keeps its budget (task p1.6-21): every call it makes, and every byte it posts
//
// 18 gave a wake four bounds and two of them leaked at the job step: `JobRunner::post()` began
// with the **whole** offline buffer flushed under no cap, and none of the job step's posts was in
// `report.bytesPosted` or in the uplink's seconds. One claimed job could post a day of kept
// results on a plan priced by the byte. Now every call either object makes goes through one
// ledger (agent/UplinkMeter.h), and these cases are its arithmetic.

TEST_F(LoopTest, EveryCallOfAWakeIsInItsUplinkSecondsAndEveryPostedByteInItsBytes) {
  // The fake charges every call the same hundred milliseconds of the test's clock, so "the
  // uplink's seconds" is a multiplication - and the job's own waits on the radio, which are the
  // rest of the wake, are deliberately not in it.
  server.setCallMs(100);
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.failResults(fake::FakeUplink::Fault::Unreachable, 1);
  server.queue(fake::Job(14100, "trace").leasedUntil(kLease).json());

  // The first wake of the boot: the config call, the heartbeat, the claim, and a result the
  // server would not take - four calls, and nothing of it arrived.
  const mm::WakeReport first = loop.wake(hourly(), mm::Budget());
  ASSERT_EQ(first.jobsRun, 1);
  ASSERT_EQ(jobs.queueDepth(), 1) << "the result the server refused";
  EXPECT_EQ(server.calls().size(), 4u) << "config, heartbeat, claim, result";
  EXPECT_EQ(first.uplinkMs, 100u * server.calls().size()) << "the config call is in the wake's seconds too";
  EXPECT_EQ(first.bytesPosted, 0u) << "the result did not arrive, so no byte of it was posted";

  // The second: the kept result, then the claim, the new result and the batch. Five calls of four
  // kinds, and the bytes are the bodies the fake was handed - from every step, which is the half
  // of this that leaked.
  server.forgetCalls();
  server.queue(fake::Job(14101, "trace").leasedUntil(platform.clock().now() + 1800).json());
  for (uint8_t i = 0; i < mm::kObservationBatchSize; i++) loop.ring().push(advert(i, platform.millis()));

  const mm::WakeReport second = loop.wake(hourly(), mm::Budget());

  ASSERT_EQ(server.calls().size(), 5u) << "heartbeat, result, claim, result, observations";
  EXPECT_EQ(server.calls()[1], "result") << "the buffer, before the claim";
  EXPECT_EQ(second.uplinkMs, 500u);
  EXPECT_EQ(second.resultsFlushed, 1);
  EXPECT_EQ(second.jobsRun, 1);
  EXPECT_EQ(second.batchesPosted, 1);
  size_t bodies = 0;
  for (const fake::PostedResult& posted : server.results()) bodies += posted.body.size();
  for (const std::string& batch : server.observations()) bodies += batch.size();
  ASSERT_EQ(server.results().size(), 2u) << "the kept one and this wake's own";
  EXPECT_EQ(second.bytesPosted, bodies) << "every byte of body, from every step";
  EXPECT_GT(second.bytesPosted, 0u);
  EXPECT_GT(second.elapsedMs, second.uplinkMs) << "the job's own waits are not the server's seconds";
}

TEST_F(LoopTest, AKeptResultGoesFirstAndANewOneWaitsBehindItUnderACapThatFitsOne) {
  // A cap that fits one of the two: the **older** result goes and the new one is kept behind it.
  // Posting the new one because it happened to fit would put the server's view of this exit node
  // out of order, which is the one thing the offline buffer exists to prevent (EXIT-NODES §5).
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.failResults(fake::FakeUplink::Fault::Unreachable, 1);
  server.queue(fake::Job(14110, "trace").leasedUntil(kLease).json());

  ASSERT_EQ(loop.wake(hourly(), mm::Budget()).jobsRun, 1);
  ASSERT_EQ(jobs.queueDepth(), 1);
  // What the kept result weighs, exactly: the buffer's own figure, not an estimate.
  const size_t kept = jobs.results().bytes();
  ASSERT_GT(kept, 0u);

  server.forgetCalls();
  server.queue(fake::Job(14111, "trace").leasedUntil(platform.clock().now() + 1800).json());
  mm::Budget budget;
  budget.postBytes = kept;  // the one that waited, and not a byte more

  const mm::WakeReport report = loop.wake(hourly(), budget);

  EXPECT_EQ(report.results, mm::StepOutcome::Done);
  EXPECT_EQ(report.resultsFlushed, 1);
  EXPECT_EQ(report.jobsRun, 1) << "the job still ran: the cap is on what is posted";
  EXPECT_EQ(report.resultsKept, 1) << "and its result did not fit: kept: budget";
  EXPECT_EQ(report.bytesPosted, kept) << "to the byte, and not one past the cap";
  ASSERT_EQ(server.results().size(), 1u);
  EXPECT_EQ(server.results()[0].jobId, 14110) << "the older result went first";
  EXPECT_EQ(jobs.queueDepth(), 1) << "and the new one is in the buffer, behind nothing";
  EXPECT_EQ(jobs.postFailures(), 1u) << "a byte cap of ours is not a failure of the server's";
  EXPECT_EQ(report.counters.consecutiveFailures, 0u) << "and nothing backs off for it";
  EXPECT_TRUE(fake::LogCapture::the().holds("kept: budget"));

  // The next wake, with room, posts it - with the timestamps it was made with.
  server.forgetCalls();
  platform.advanceSeconds(3600);
  const mm::WakeReport after = loop.wake(hourly(), mm::Budget());
  EXPECT_EQ(after.resultsFlushed, 1);
  ASSERT_EQ(server.results().size(), 1u);
  EXPECT_EQ(server.results()[0].jobId, 14111);
  EXPECT_EQ(jobs.queueDepth(), 0);
  uint32_t finishedAt = 0;
  ASSERT_TRUE(mm::parseUtc(memberOf(server.results()[0].body, "finishedAt").c_str(), finishedAt));
  EXPECT_GE(platform.clock().now() - finishedAt, 3500u) << "an hour late, with its own timestamps";
}

TEST_F(LoopTest, AnUplinkBudgetSpentAtTheJobStepKeepsTheResultRatherThanPostingPastIt) {
  // The other bound, at the same place: a second of uplink per call and three seconds to spend,
  // which the config call, the heartbeat and the claim use up. The job runs - its airtime is not
  // the uplink's - and its result is kept rather than posted outside the budget.
  server.setCallMs(1000);
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.queue(fake::Job(14120, "trace").leasedUntil(kLease).json());
  mm::Budget budget;
  budget.uplinkSeconds = 3;

  const mm::WakeReport report = loop.wake(hourly(), budget);

  EXPECT_EQ(report.claim, mm::StepOutcome::Done);
  EXPECT_EQ(report.jobsRun, 1);
  EXPECT_EQ(report.resultsKept, 1);
  EXPECT_EQ(report.uplinkMs, 3000u) << "three calls of a second, and the fourth was not made";
  EXPECT_EQ(report.bytesPosted, 0u);
  EXPECT_TRUE(server.results().empty()) << "the wake's seconds at the server were spent";
  EXPECT_EQ(jobs.queueDepth(), 1);
  EXPECT_EQ(jobs.postFailures(), 0u) << "nothing failed: the wake stopped posting";
  EXPECT_GT(report.elapsedMs, report.uplinkMs);

  // And the next wake posts it, which is what makes keeping it an answer and not a loss.
  server.forgetCalls();
  const mm::WakeReport next = loop.wake(hourly(), mm::Budget());
  EXPECT_EQ(next.resultsFlushed, 1);
  ASSERT_EQ(server.results().size(), 1u);
  EXPECT_EQ(server.results()[0].jobId, 14120);
}

TEST_F(LoopTest, AWakeWhoseCapNoPostCanFitPostsNothingAndKeepsEverything) {
  // A cap of nothing, spelled one byte: `Budget::postBytes` of 0 is "no bound", as every bound in
  // a Budget is, and no result and no batch this firmware writes is one byte long. The heartbeat
  // still goes - the byte cap is on what the library's own steps post, and a wake that could not
  // say hello would be a wake that learns nothing - and everything else waits.
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.failResults(fake::FakeUplink::Fault::Unreachable, 1);
  server.queue(fake::Job(14130, "trace").leasedUntil(kLease).json());
  ASSERT_EQ(loop.wake(hourly(), mm::Budget()).jobsRun, 1);
  ASSERT_EQ(jobs.queueDepth(), 1);

  server.forgetCalls();
  server.queue(fake::Job(14131, "trace").leasedUntil(platform.clock().now() + 1800).json());
  for (uint8_t i = 0; i < mm::kObservationBatchSize; i++) loop.ring().push(advert(i, platform.millis()));
  mm::Budget budget;
  budget.postBytes = 1;

  const mm::WakeReport report = loop.wake(hourly(), budget);

  EXPECT_EQ(report.heartbeat, mm::StepOutcome::Done) << "the heartbeat is not what a byte cap stops";
  EXPECT_EQ(report.results, mm::StepOutcome::NoBudget);
  EXPECT_EQ(report.resultsFlushed, 0);
  EXPECT_EQ(report.jobsRun, 1);
  EXPECT_EQ(report.resultsKept, 1);
  EXPECT_EQ(report.observations, mm::StepOutcome::NoBudget);
  EXPECT_EQ(report.batchesPosted, 0);
  EXPECT_EQ(report.bytesPosted, 0u);
  EXPECT_TRUE(server.results().empty());
  EXPECT_TRUE(server.observations().empty());
  EXPECT_EQ(jobs.queueDepth(), 2) << "both results wait, in the order they were made";
  EXPECT_EQ(jobs.resultsDropped(), 0u);
  EXPECT_EQ(loop.ring().size(), mm::kObservationBatchSize) << "and every advert is still in the ring";
  EXPECT_EQ(loop.ring().dropped(), 0u);
  EXPECT_EQ(report.observationsLeft, static_cast<int>(mm::kObservationBatchSize));

  // Nothing of it was lost: a wake with room posts the two results, oldest first, and the batch.
  server.forgetCalls();
  const mm::WakeReport after = loop.wake(hourly(), mm::Budget());
  EXPECT_EQ(after.resultsFlushed, 2);
  ASSERT_EQ(server.results().size(), 2u);
  EXPECT_EQ(server.results()[0].jobId, 14130);
  EXPECT_EQ(server.results()[1].jobId, 14131);
  EXPECT_EQ(after.batchesPosted, 1);
  EXPECT_EQ(loop.ring().size(), 0u);
}

// A wake whose oldest kept result the server refuses (task p1.22-72)
//
// The whole of 24 November 2026 in one wake: two results waiting, the server turns the older one
// away for what it said, and the newer one is posted in the same flush. The step is **Done** and
// not Failed - the server is answering, the link is well, and nothing backs off - the buffer is
// empty afterwards, and the claim that follows says this end holds nothing.
TEST_F(LoopTest, AKeptResultTheServerRefusesIsDroppedAndTheOneBehindItGoesInTheSameWake) {
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.failResults(fake::FakeUplink::Fault::Unreachable, 1);
  server.queue(fake::Job(14140, "trace").leasedUntil(kLease).json());
  ASSERT_EQ(loop.wake(hourly(), mm::Budget()).jobsRun, 1);
  ASSERT_EQ(jobs.queueDepth(), 1);

  // The second, kept by a byte cap of nothing rather than by a failure, so the link is proven
  // well all the way to the wake that matters.
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.queue(fake::Job(14141, "trace").leasedUntil(platform.clock().now() + 1800).json());
  mm::Budget tight;
  tight.postBytes = 1;
  ASSERT_EQ(loop.wake(hourly(), tight).jobsRun, 1);
  ASSERT_EQ(jobs.queueDepth(), 2) << "two results waiting, in the order they were made";

  // The wake of the fix: the server reads the older result and will not have it.
  server.answerHeartbeat(60, 1, 3600, false, platform.clock().now());
  server.forgetCalls();
  server.failResultsInTurn({fake::FakeUplink::Fault::BadRequest});

  const mm::WakeReport report = loop.wake(hourly(), mm::Budget());

  EXPECT_EQ(report.results, mm::StepOutcome::Done) << "the server answered, and the buffer is empty";
  EXPECT_EQ(report.resultsFlushed, 1) << "one went through; the other was refused, not posted";
  EXPECT_EQ(jobs.queueDepth(), 0) << "and neither is waiting any more";
  EXPECT_EQ(jobs.resultsRefused(), 1u);
  EXPECT_EQ(jobs.lastRefusedWith(), 400);
  EXPECT_EQ(jobs.resultsDropped(), 0u) << "the heartbeat's figure is the buffer running out of room, and it did not";
  EXPECT_EQ(report.counters.consecutiveFailures, 0u) << "nothing backs off for a server that answered";
  EXPECT_EQ(loop.retrySeconds(), 0u);
  ASSERT_EQ(server.results().size(), 1u);
  EXPECT_EQ(server.results()[0].jobId, 14141) << "the one behind the refused result";
  EXPECT_TRUE(fake::LogCapture::the().holds("the result of job 14140 was refused by the server: http 400"));

  // And the next claim says this end holds nothing: the refused result is out of `holding` too,
  // so the server does not hand job 14140 back expecting a result that will never come.
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.queue(fake::Job(14142, "trace").leasedUntil(platform.clock().now() + 1800).json());
  ASSERT_EQ(loop.wake(hourly(), mm::Budget()).jobsClaimed, 1);
  ASSERT_FALSE(server.claimHoldings().empty());
  EXPECT_TRUE(server.claimHoldings().back().empty()) << "nothing is held: the refusal settled job 14140";
}

TEST_F(LoopTest, AServerThatIsAwayIsABackoffTheCallerSleepsThroughAndTheNextWakeHonoursIt) {
  server.failAlways(fake::FakeUplink::Fault::Unreachable);
  server.setRetryAfter(0);

  const mm::WakeReport away = loop.wake(hourly(), mm::Budget());

  EXPECT_EQ(away.config, mm::StepOutcome::Failed);
  EXPECT_EQ(away.heartbeat, mm::StepOutcome::Failed);
  EXPECT_EQ(away.claim, mm::StepOutcome::Skipped) << "nothing else goes on a link that just failed";
  EXPECT_EQ(away.jobs, mm::StepOutcome::Skipped);
  EXPECT_EQ(away.observations, mm::StepOutcome::Skipped);
  EXPECT_GE(away.sleepAtLeastS, 22u) << "half a minute with a quarter of jitter (agent/Backoff.h)";
  EXPECT_LE(away.sleepAtLeastS, 90u);
  EXPECT_GE(away.counters.consecutiveFailures, 1u);
  EXPECT_FALSE(away.rebootWanted);

  // The state goes to retained storage as bytes, and comes back into a loop that has just booted.
  const mm::WakeState saved = loop.state();
  EXPECT_GT(saved.holdForMs, 0u);
  unsigned char bytes[sizeof(mm::WakeState)];
  std::memcpy(bytes, &saved, sizeof bytes);
  mm::WakeState back;
  std::memcpy(&back, bytes, sizeof bytes);

  std::unique_ptr<mm::JobRunner> runner(new mm::JobRunner());
  std::unique_ptr<mm::AgentLoop> woken(new mm::AgentLoop());
  runner->begin(mesh, server, platform, nullptr);
  woken->begin(server, platform, mesh, *runner, identity);
  woken->setIdentity(self().c_str());
  ASSERT_TRUE(woken->restore(back));
  EXPECT_EQ(woken->counters().consecutiveFailures, saved.consecutiveFailures);
  EXPECT_EQ(woken->counters().httpFailures, saved.counters.httpFailures);
  EXPECT_GE(woken->retrySeconds() + 1, saved.holdForMs / 1000);

  // A sleep shorter than the wait: the wake that follows sends nothing and says so.
  server.forgetCalls();
  platform.advance(saved.holdForMs / 2);
  const mm::WakeReport tooSoon = woken->wake(hourly(), mm::Budget());
  EXPECT_TRUE(server.calls().empty()) << "the wait the server asked for was not honoured";
  EXPECT_STREQ(tooSoon.why, "a wait the server asked for is still running");
  EXPECT_GT(tooSoon.sleepAtLeastS, 0u);

  // And once it is over, the backoff is where it was: the second failure is the second step and
  // not the first, because the state carried it across the sleep.
  platform.advance(saved.holdForMs);
  const mm::WakeReport again = woken->wake(hourly(), mm::Budget());
  EXPECT_FALSE(server.calls().empty());
  EXPECT_GE(again.counters.consecutiveFailures, saved.consecutiveFailures + 1);
  EXPECT_GE(again.sleepAtLeastS, 45u) << "a minute at the second step, jittered - not thirty again";
}

// ---------------------------------------------------------------------------------------------
// A wait counts the sleep (task p1.10-42)
//
// `restore()`'s second argument is how long the board was away, on a clock that ran through the
// sleep - the caller's, because the only clock this library has dies with the RAM. A hold is a
// number of seconds of real time, so the sleep spends it: these cases are the arithmetic of
// that, and the one-argument call that still means *no time passed*.

TEST_F(LoopTest, AHoldTheSleepOutlastsIsSpentAndTheNextWakeHeartbeats) {
  server.failAlways(fake::FakeUplink::Fault::Unreachable);
  server.setRetryAfter(0);
  const mm::WakeReport away = loop.wake(hourly(), mm::Budget());
  ASSERT_EQ(away.heartbeat, mm::StepOutcome::Failed);
  EXPECT_GT(away.sleepAtLeastS, 0u);

  const mm::WakeState saved = loop.state();
  ASSERT_GT(saved.holdForMs, 0u);
  ASSERT_LT(saved.holdForMs, 900000u) << "an early step of the backoff: fifteen minutes is longer than all of it";

  // Fifteen minutes away - the unit of 8 November - is more than the hold had left, so nothing
  // of it is owed and the wake is a wake like any other.
  fake::LogCapture::the().clear();
  Boot b = woken();
  ASSERT_TRUE(b.loop->restore(saved, 900000));
  EXPECT_EQ(b.loop->retrySeconds(), 0u);
  EXPECT_FALSE(fake::LogCapture::the().holds("still owed from before the sleep"))
      << "a hold the sleep spent whole is not a wait any more";

  server.answerAgain();
  server.answerHeartbeat(60, 1, 900, false, platform.clock().now());
  server.forgetCalls();
  const mm::WakeReport next = b.loop->wake(hourly(), mm::Budget());
  EXPECT_EQ(next.heartbeat, mm::StepOutcome::Done) << next.why;
  EXPECT_STREQ(next.why, "");
  EXPECT_EQ(next.sleepAtLeastS, 0u);
}

TEST_F(LoopTest, ASleepShorterThanTheHoldLeavesTheRestOfItOwedAndTheWakeSendsNothing) {
  server.failAlways(fake::FakeUplink::Fault::Unreachable);
  server.setRetryAfter(0);
  ASSERT_EQ(loop.wake(hourly(), mm::Budget()).heartbeat, mm::StepOutcome::Failed);

  const mm::WakeState saved = loop.state();
  // One wake is two failed calls - the config and the heartbeat - so the step it ends on is the
  // second, 60 s plus or minus a quarter (agent/Backoff.h). The arithmetic below is therefore on
  // what was actually saved and not on a round number: ten seconds away leaves the rest of it.
  ASSERT_GE(saved.holdForMs, 44000u);
  ASSERT_LE(saved.holdForMs, 75000u);
  const uint32_t awayMs = 10000;
  const uint32_t owedMs = saved.holdForMs - awayMs;

  fake::LogCapture::the().clear();
  Boot b = woken();
  ASSERT_TRUE(b.loop->restore(saved, awayMs));
  EXPECT_EQ(b.loop->retrySeconds(), owedMs / 1000) << "what the sleep did not spend, and no more";
  EXPECT_TRUE(fake::LogCapture::the().holds("still owed from before the sleep"));

  server.answerAgain();
  server.answerHeartbeat(60, 1, 900, false, platform.clock().now());
  server.forgetCalls();
  const mm::WakeReport tooSoon = b.loop->wake(hourly(), mm::Budget());
  EXPECT_TRUE(server.calls().empty()) << "the rest of the wait was not honoured";
  EXPECT_STREQ(tooSoon.why, "a wait the server asked for is still running");
  EXPECT_GT(tooSoon.sleepAtLeastS, 0u);

  // And the wake after the rest of it does send: the wait was twenty seconds, not thirty again.
  platform.advance(owedMs + 1);
  const mm::WakeReport next = b.loop->wake(hourly(), mm::Budget());
  EXPECT_FALSE(server.calls().empty());
  EXPECT_EQ(next.heartbeat, mm::StepOutcome::Done) << next.why;
}

TEST_F(LoopTest, ARetryAfterTheServerNamedLosesTheTimeAwayToo) {
  // A 429 with a Retry-After of ten minutes: the wait is the server's own, to the second, and it
  // is ten minutes of real time like any other.
  server.failAlways(fake::FakeUplink::Fault::RateLimited);
  server.setRetryAfter(600);
  const mm::WakeReport limited = loop.wake(hourly(), mm::Budget());
  ASSERT_EQ(limited.heartbeat, mm::StepOutcome::Failed);

  const mm::WakeState saved = loop.state();
  ASSERT_GE(saved.holdForMs, 599000u);
  ASSERT_LE(saved.holdForMs, 600000u);
  EXPECT_EQ(saved.consecutiveFailures, 0u) << "a server that answered and named a time has not gone unanswered";

  fake::LogCapture::the().clear();
  Boot b = woken();
  ASSERT_TRUE(b.loop->restore(saved, 900000));
  EXPECT_EQ(b.loop->retrySeconds(), 0u) << "fifteen minutes away is longer than the ten it asked for";
  EXPECT_FALSE(fake::LogCapture::the().holds("still owed from before the sleep"));

  server.answerAgain();
  server.answerHeartbeat(60, 1, 900, false, platform.clock().now());
  server.forgetCalls();
  const mm::WakeReport next = b.loop->wake(hourly(), mm::Budget());
  EXPECT_EQ(next.heartbeat, mm::StepOutcome::Done) << next.why;
}

TEST_F(LoopTest, RestoreWithOneArgumentIsExactlyTheFiguresItAlwaysWas) {
  server.failAlways(fake::FakeUplink::Fault::Unreachable);
  server.setRetryAfter(0);
  const mm::WakeReport first = loop.wake(hourly(), mm::Budget());
  ASSERT_EQ(first.heartbeat, mm::StepOutcome::Failed);
  platform.advanceSeconds(first.sleepAtLeastS + 1);
  ASSERT_EQ(loop.wake(hourly(), mm::Budget()).heartbeat, mm::StepOutcome::Failed);

  const mm::WakeState saved = loop.state();
  ASSERT_GT(saved.holdForMs, 0u);
  ASSERT_GT(saved.failingForMs, 0u);
  ASSERT_GE(saved.consecutiveFailures, 2u);

  // One argument is a caller that cannot measure the sleep - a power-on, or the Heltec, which
  // never sleeps at all: every duration comes back whole, against the clock it finds.
  fake::LogCapture::the().clear();
  Boot b = woken();
  ASSERT_TRUE(b.loop->restore(saved));
  const mm::WakeState again = b.loop->state();
  EXPECT_EQ(again.holdForMs, saved.holdForMs);
  EXPECT_EQ(again.failingForMs, saved.failingForMs);
  EXPECT_EQ(again.backoffMs, saved.backoffMs);
  EXPECT_EQ(again.consecutiveFailures, saved.consecutiveFailures);
  EXPECT_EQ(b.loop->retrySeconds(), saved.holdForMs / 1000);
  EXPECT_TRUE(fake::LogCapture::the().holds("still owed from before the sleep"));
}

TEST_F(LoopTest, TheTimeAwayIsAddedToTheRunOfFailures) {
  server.failAlways(fake::FakeUplink::Fault::Unreachable);
  server.setRetryAfter(0);
  const mm::WakeReport first = loop.wake(hourly(), mm::Budget());
  ASSERT_EQ(first.heartbeat, mm::StepOutcome::Failed);
  platform.advanceSeconds(first.sleepAtLeastS + 1);
  ASSERT_EQ(loop.wake(hourly(), mm::Budget()).heartbeat, mm::StepOutcome::Failed);

  const mm::WakeState saved = loop.state();
  ASSERT_GT(saved.failingForMs, 0u);

  // The run of unanswered calls lasted through the sleep: it is longer by exactly the time away.
  Boot b = woken();
  ASSERT_TRUE(b.loop->restore(saved, 900000));
  EXPECT_EQ(b.loop->state().failingForMs, saved.failingForMs + 900000u);
}

TEST_F(LoopTest, TheRebootGuardOnASleepingBoardReachesItsNinetyMinutesOnlyWhenTheSleepCounts) {
  // Twelve unanswered calls over ninety minutes, on a board that sleeps between them: the state
  // carries the run of failures and now the time away with it, so the guard measures the ninety
  // minutes it was written to measure. It is still only **told**: in one-wake mode the library
  // never asks the platform to restart anything (task p1.5-18), and the Walter's own
  // `rebootForHealth` is a door it keeps shut, so the honest figure costs nothing.
  server.failAlways(fake::FakeUplink::Fault::Unreachable);
  server.setRetryAfter(0);

  mm::WakeState saved;  // a board that has just been provisioned: nothing failing, nothing held
  bool wanted = false;
  std::string why;
  int wakes = 0;
  for (; wakes < 12 && !wanted; wakes++) {
    Boot b = woken();
    ASSERT_TRUE(b.loop->restore(saved, 900000)) << "fifteen minutes between wakes, as the unit of 8 November";
    const mm::WakeReport report = b.loop->wake(hourly(), mm::Budget());
    ASSERT_EQ(report.heartbeat, mm::StepOutcome::Failed) << report.why;
    wanted = report.rebootWanted;
    why = report.rebootWhy;
    saved = b.loop->state();
  }
  EXPECT_TRUE(wanted) << saved.consecutiveFailures << " failure(s) over " << saved.failingForMs
                      << " ms and the guard said nothing";
  EXPECT_NE(why.find("server calls unanswered"), std::string::npos) << why;
  EXPECT_TRUE(platform.reboots().empty()) << "a wake does not restart the device";
  EXPECT_EQ(platform.selfReboots(), 0u);

  // And with no time away - today's behaviour, which one argument still gets - the same wakes
  // never get that far: the hold is owed again whole at every one of them, so the second call is
  // never even made and the run of failures stays at the two of the first wake. That is the bug
  // this task is about, held here so it cannot come back.
  mm::WakeState blind;
  bool wantedBlind = false;
  for (int wake = 0; wake < 12 && !wantedBlind; wake++) {
    Boot b = woken();
    ASSERT_TRUE(b.loop->restore(blind));
    const mm::WakeReport report = b.loop->wake(hourly(), mm::Budget());
    wantedBlind = report.rebootWanted;
    blind = b.loop->state();
  }
  EXPECT_FALSE(wantedBlind);
  EXPECT_LE(blind.consecutiveFailures, 2u) << "the wakes after the first one send nothing at all";
  EXPECT_LT(blind.failingForMs, 5u * 60000u) << "and the run of failures is only the wakes' own milliseconds";
}

TEST_F(LoopTest, TheWakeStateRoundTripsThroughBytesAndARestoreOfAnotherVersionIsRefused) {
  server.answerHeartbeat(4, 10, 1800, false, platform.clock().now());
  ASSERT_EQ(loop.wake(hourly(), mm::Budget()).heartbeat, mm::StepOutcome::Done);

  const mm::WakeState saved = loop.state();
  EXPECT_EQ(saved.version, mm::WakeState::kVersion);
  EXPECT_EQ(saved.pollIntervalS, 1800) << "the interval the server accepted";
  EXPECT_EQ(saved.budget.maxTransactionsPerMinute, 4) << "and the budget it named";
  EXPECT_EQ(saved.budget.minGapSeconds, 10);
  EXPECT_TRUE(saved.everHeartbeated);
  EXPECT_EQ(saved.lastHeartbeatAtEpoch, kNow);
  EXPECT_EQ(saved.counters.heartbeats, 1u);
  EXPECT_FALSE(saved.halted);

  std::unique_ptr<mm::JobRunner> runner(new mm::JobRunner());
  std::unique_ptr<mm::AgentLoop> woken(new mm::AgentLoop());
  runner->begin(mesh, server, platform, nullptr);
  woken->begin(server, platform, mesh, *runner, identity);
  ASSERT_TRUE(woken->restore(saved));

  const mm::WakeState again = woken->state();
  EXPECT_EQ(again.version, saved.version);
  EXPECT_EQ(again.backoffMs, saved.backoffMs);
  EXPECT_EQ(again.consecutiveFailures, saved.consecutiveFailures);
  EXPECT_EQ(again.holdForMs, saved.holdForMs);
  EXPECT_EQ(again.failingForMs, saved.failingForMs);
  EXPECT_EQ(again.pollIntervalS, saved.pollIntervalS);
  EXPECT_EQ(again.budget.maxTransactionsPerMinute, saved.budget.maxTransactionsPerMinute);
  EXPECT_EQ(again.budget.minGapSeconds, saved.budget.minGapSeconds);
  EXPECT_EQ(again.halted, saved.halted);
  EXPECT_EQ(again.everHeartbeated, saved.everHeartbeated);
  EXPECT_EQ(again.lastHeartbeatAtEpoch, saved.lastHeartbeatAtEpoch);
  EXPECT_EQ(again.counters.heartbeats, saved.counters.heartbeats);
  EXPECT_EQ(again.counters.httpFailures, saved.counters.httpFailures);

  // A blob written by another build is not read into this one.
  mm::WakeState older = saved;
  older.version = mm::WakeState::kVersion + 1;
  EXPECT_FALSE(woken->restore(older));
  EXPECT_EQ(woken->state().pollIntervalS, saved.pollIntervalS) << "and nothing of it was taken";
}

TEST_F(LoopTest, AHaltedLoopWakesAndSendsNothing) {
  server.failAlways(fake::FakeUplink::Fault::Unauthorized);
  const mm::WakeReport refused = loop.wake(hourly(), mm::Budget());
  EXPECT_TRUE(refused.halted);
  EXPECT_TRUE(loop.halted());

  // And a 401 survives the sleep: nothing is sent until a person sets the token again.
  const mm::WakeState saved = loop.state();
  EXPECT_TRUE(saved.halted);
  server.answerAgain();
  server.forgetCalls();
  const mm::WakeReport next = loop.wake(hourly(), mm::Budget());
  EXPECT_TRUE(server.calls().empty());
  EXPECT_STREQ(next.why, "halted: the server refused the token (http 401)");
  EXPECT_TRUE(next.halted);
}

TEST_F(LoopTest, TheRebootGuardIsToldAndNotTakenInOneWakeMode) {
  // Twelve unanswered calls over ninety minutes is what makes the board restart itself in
  // `loop()`. A device that sleeps has a supervisor of its own, so the wake **says** the
  // platform would have been asked and nothing restarts.
  server.failAlways(fake::FakeUplink::Fault::Unreachable);
  server.setRetryAfter(0);
  bool wanted = false;
  std::string why;
  for (int wake = 0; wake < 12 && !wanted; wake++) {
    platform.advanceSeconds(600);
    const mm::WakeReport report = loop.wake(hourly(), mm::Budget());
    wanted = report.rebootWanted;
    why = report.rebootWhy;
  }
  EXPECT_TRUE(wanted) << loop.counters().consecutiveFailures << " failure(s) and the guard said nothing";
  EXPECT_NE(why.find("server calls unanswered"), std::string::npos) << why;
  EXPECT_TRUE(platform.reboots().empty()) << "a wake does not restart the device";
  EXPECT_EQ(platform.selfReboots(), 0u);
  EXPECT_TRUE(fake::LogCapture::the().holds("in one-wake mode it is not"));
}

TEST_F(LoopTest, AWakeFlushesWhatTheLastWakeCouldNotPostBeforeItClaimsAnything) {
  // "Offline is normal", in a wake: the result of a job whose POST the server would not take
  // waits in RAM, and the next wake posts it **before** it asks for more work - which is the
  // order of EXIT-NODES §5 and the order of `loop()`.
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.failResults(fake::FakeUplink::Fault::Unreachable, 1);
  server.queue(fake::Job(14050, "trace").leasedUntil(kLease).json());

  ASSERT_EQ(loop.wake(hourly(), mm::Budget()).jobsRun, 1);
  ASSERT_EQ(jobs.queueDepth(), 1) << "the result the server would not take";

  server.forgetCalls();
  platform.advanceSeconds(3600);
  server.queue(fake::Job(14051, "trace").leasedUntil(platform.clock().now() + 1800).json());
  const mm::WakeReport second = loop.wake(hourly(), mm::Budget());

  EXPECT_EQ(second.results, mm::StepOutcome::Done);
  EXPECT_EQ(second.resultsFlushed, 1);
  ASSERT_GE(server.calls().size(), 3u);
  EXPECT_EQ(server.calls()[0], "heartbeat");
  EXPECT_EQ(server.calls()[1], "result") << "the buffer, before the claim";
  EXPECT_EQ(server.calls()[2], "claim");
  EXPECT_EQ(jobs.queueDepth(), 0);
  // And the late result still carries the timestamps it was made with.
  ASSERT_GE(server.results().size(), 1u);
  uint32_t finishedAt = 0;
  ASSERT_TRUE(mm::parseUtc(memberOf(server.results()[0].body, "finishedAt").c_str(), finishedAt));
  EXPECT_GE(platform.clock().now() - finishedAt, 3500u);
}

TEST_F(LoopTest, AWakeWithNoUplinkOrNoTokenSendsNothingAndSaysWhich) {
  server.setLinkUp(false);
  const mm::WakeReport down = loop.wake(hourly(), mm::Budget());
  EXPECT_TRUE(server.calls().empty());
  EXPECT_STREQ(down.why, "the uplink is down");

  server.setLinkUp(true);
  server.setConfigured(false);
  const mm::WakeReport noToken = loop.wake(hourly(), mm::Budget());
  EXPECT_TRUE(server.calls().empty());
  EXPECT_STREQ(noToken.why, "not configured: the server's url and a token are needed");
}

TEST_F(LoopTest, TheAirtimeGateStillPacesAWakeWithRoomForSixTransactions) {
  // Pacing is untouched: a cap of six transactions is still spaced by the budget the server
  // named, because the gate is where every send goes through (agent/Airtime.h).
  server.answerHeartbeat(2, 20, 3600, true, platform.clock().now());
  server.queue(fake::Job(14060, "status")
                   .atClass("acl")
                   .leasedUntil(kNow + 1800)
                   .withAclLevel(mm::kPermReadOnly)
                   .json());

  const uint32_t began = platform.millis();
  const mm::WakeReport report = loop.wake(hourly(6), mm::Budget());

  ASSERT_EQ(report.jobsRun, 1) << "the job did not run at all";
  EXPECT_GE(report.transactionsSpent, 2);
  // Every gap between two **transactions** is the budget's twenty seconds, on the fake clock.
  // `gapsMs()` is where a transaction started and not where its command went out, which since
  // task p1.21-71 are two different moments: a direct login is preceded by the way back, inside
  // the same slot, and the login follows it by however long the mesh says the hops need.
  const std::vector<uint32_t> gaps = mesh.gapsMs();
  ASSERT_GE(gaps.size(), 1u);
  for (size_t i = 0; i < gaps.size(); i++) {
    EXPECT_GE(gaps[i], 20000u) << "transaction " << (i + 1) << " came too soon after " << i;
  }
  EXPECT_GE(platform.millis() - began, 20000u) << "a paced wake takes the time the pacing costs";
}

// ---------------------------------------------------------------------------------------------
// What a sleep keeps (task p1.6-22)
//
// A result a wake kept - for its budget, or because the server would not take it - lived in RAM,
// and a deep sleep is the end of RAM: the next boot had nothing to post and the job stayed leased
// until the server's lease lapsed. The cases below hand the loop a store (support/FakeRetained.h)
// and sleep the way the library sees a sleep: **the loop and the runner are destroyed** and new
// ones are built from `state()` and the image the store holds (`boot()` above). The world - the
// server, the repeater, the clock - stays, except where a case says the clocks restart too.

TEST_F(LoopTest, AKeptResultSurvivesASleepAndItsJobDoesNotStayLeased) {
  fake::FakeRetained store;
  Boot unit = boot(store);
  EXPECT_FALSE(unit.restored) << "a first boot: the store holds nothing";
  EXPECT_EQ(store.reads(), 1);

  // A metered wake runs the job and keeps its result: the heartbeat goes, no result can.
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.queue(fake::Job(16001, "trace").leasedUntil(kLease).json());
  mm::Budget metered;
  metered.postBytes = 1;
  const mm::WakeReport first = unit.loop->wake(hourly(), metered);
  ASSERT_EQ(first.jobsRun, 1);
  ASSERT_EQ(first.resultsKept, 1);
  ASSERT_EQ(unit.jobs->queueDepth(), 1);
  EXPECT_TRUE(server.results().empty());
  EXPECT_TRUE(first.keptImageWritten) << "the end of the wake wrote the image";
  EXPECT_EQ(store.writes(), 1);
  EXPECT_EQ(first.resultsNotKept, 0);
  long long keptId = 0;
  size_t keptLen = 0;
  const char* kept = unit.jobs->results().oldest(keptId, keptLen);
  ASSERT_NE(kept, nullptr);
  const std::string keptBody(kept, keptLen);
  const std::string clientId = memberOf(keptBody, "clientId");
  ASSERT_EQ(clientId.rfind("16001-", 0), 0u) << clientId;
  EXPECT_NE(store.text().find(keptBody), std::string::npos) << "the image holds the body as it would be posted";

  // The sleep. The loop and the runner are destroyed; the next boot builds new ones from the
  // state and the image.
  Boot woken = boot(store, &unit);
  EXPECT_TRUE(woken.restored);
  EXPECT_EQ(woken.jobs->queueDepth(), 1) << "the result came back from the store";
  EXPECT_EQ(woken.jobs->resultsDropped(), 0u);

  // The next wake posts it first, under the client id it was made with, and the job is answered.
  server.forgetCalls();
  platform.advanceSeconds(3600);
  server.answerHeartbeat(60, 1, 3600, false, platform.clock().now());
  const mm::WakeReport second = woken.loop->wake(hourly(), mm::Budget());
  EXPECT_EQ(second.results, mm::StepOutcome::Done);
  EXPECT_EQ(second.resultsFlushed, 1);
  ASSERT_EQ(server.results().size(), 1u);
  EXPECT_EQ(server.results()[0].jobId, 16001);
  EXPECT_EQ(memberOf(server.results()[0].body, "clientId"), clientId) << "the server de-duplicates on it";
  EXPECT_EQ(server.results()[0].body, keptBody) << "byte for byte what was made before the sleep";
  EXPECT_EQ(woken.jobs->queueDepth(), 0);
  EXPECT_EQ(server.queuedJobs(), 0u) << "nothing is left on the server";
  // And the store now says so: an empty image, written once, and not again while nothing changes.
  EXPECT_TRUE(second.keptImageWritten);
  EXPECT_EQ(store.writes(), 2);
  const mm::WakeReport third = woken.loop->wake(hourly(), mm::Budget());
  EXPECT_FALSE(third.keptImageWritten);
  EXPECT_EQ(store.writes(), 2);
  // A boot after *that* sleep finds nothing to post and nothing to post twice.
  Boot again = boot(store, &woken);
  EXPECT_TRUE(again.restored) << "an empty image is an image";
  EXPECT_EQ(again.jobs->queueDepth(), 0);
}

TEST_F(LoopTest, AStoreTooSmallKeepsTheOldestWholeResultAndTheOldestAdvertsAndCountsTheRest) {
  fake::FakeRetained store;
  Boot unit = boot(store);

  // Two jobs whose results the budget keeps, and twenty adverts it cannot post either.
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.queue({fake::Job(16011, "trace").leasedUntil(kLease).json(), fake::Job(16012, "trace").leasedUntil(kLease).json()});
  const uint32_t heardAt = platform.millis();
  for (uint8_t i = 0; i < 20; i++) unit.loop->ring().push(advert(i, heardAt));
  mm::Budget metered;
  metered.postBytes = 1;
  const mm::WakeReport first = unit.loop->wake(hourly(), metered);
  ASSERT_EQ(first.jobsRun, 2);
  ASSERT_EQ(unit.jobs->queueDepth(), 2);
  ASSERT_EQ(unit.loop->ring().size(), 20u);
  EXPECT_EQ(first.resultsNotKept, 0) << "the store was large";
  EXPECT_EQ(first.observationsNotKept, 0);
  long long oldestId = 0;
  size_t oldestLen = 0;
  ASSERT_NE(unit.jobs->results().oldest(oldestId, oldestLen), nullptr);
  ASSERT_EQ(oldestId, 16011);
  long long newerId = 0;
  size_t newerLen = 0;
  ASSERT_NE(unit.jobs->results().at(1, newerId, newerLen), nullptr);
  ASSERT_EQ(newerId, 16012);

  // A store that fits the header, the oldest result and three whole adverts - not a byte of a
  // fourth, and so not the newer result either, which is larger than three adverts.
  const size_t room = 3 * mm::kKeptAdvertLen;
  ASSERT_GT(mm::kKeptResultHeaderLen + newerLen, room) << "a trace result outweighs three adverts; this case rests on it";
  fake::FakeRetained small(mm::kKeptImageHeaderLen + mm::kKeptResultHeaderLen + oldestLen + room);
  unit.loop->setRetained(&small, keptScratch, sizeof keptScratch);
  server.answerHeartbeat(60, 1, 3600, false, platform.clock().now());
  const mm::WakeReport second = unit.loop->wake(hourly(), metered);
  EXPECT_TRUE(second.keptImageWritten);
  EXPECT_EQ(second.resultsNotKept, 1) << "the newer result did not fit";
  EXPECT_EQ(second.observationsNotKept, 17);
  EXPECT_EQ(unit.jobs->queueDepth(), 1) << "the buffer agrees with the image";
  EXPECT_EQ(unit.jobs->resultsDropped(), 1u);
  EXPECT_EQ(unit.loop->ring().size(), 3u);
  EXPECT_EQ(unit.loop->ring().dropped(), 17u);
  EXPECT_EQ(second.observationsLeft, 3);
  EXPECT_TRUE(fake::LogCapture::the().holds("1 result(s) and 17 advert(s) do not fit"));
  EXPECT_EQ(small.image().size(), small.capacity()) << "to the byte";
  mm::KeptImageReader image;
  ASSERT_EQ(image.check(small.image().data(), small.image().size()), nullptr);
  EXPECT_EQ(image.resultCount(), 1u);
  EXPECT_EQ(image.advertCount(), 3u);
  EXPECT_EQ(image.resultsDropped(), 1u);
  EXPECT_EQ(image.observationsDropped(), 17u);
  long long id = 0;
  size_t len = 0;
  ASSERT_NE(image.result(0, id, len), nullptr);
  EXPECT_EQ(id, 16011) << "the oldest, whole";
  EXPECT_EQ(len, oldestLen);
  mm::HeardAdvert back;
  ASSERT_TRUE(image.advert(0, back));
  EXPECT_STREQ(back.name, "Repeater 0") << "the oldest advert first";
  ASSERT_TRUE(image.advert(2, back));
  EXPECT_STREQ(back.name, "Repeater 2");
  EXPECT_FALSE(image.advert(3, back));

  // After the sleep the oldest result is posted, the three adverts go, and the heartbeat carries
  // both losses - a decision with a counter, which is what the store is for.
  Boot woken = boot(small, &unit);
  ASSERT_TRUE(woken.restored);
  EXPECT_EQ(woken.jobs->queueDepth(), 1);
  EXPECT_EQ(woken.loop->ring().size(), 3u);
  EXPECT_EQ(woken.jobs->resultsDropped(), 1u);
  EXPECT_EQ(woken.loop->ring().dropped(), 17u);
  server.forgetCalls();
  const mm::WakeReport third = woken.loop->wake(hourly(), mm::Budget());
  EXPECT_EQ(third.resultsFlushed, 1);
  ASSERT_EQ(server.results().size(), 1u);
  EXPECT_EQ(server.results()[0].jobId, 16011);
  EXPECT_EQ(third.observationsPosted, 3);
  ASSERT_EQ(server.heartbeats().size(), 1u);
  EXPECT_NE(server.heartbeats()[0].find("\"resultsDropped\":1"), std::string::npos) << server.heartbeats()[0];
  EXPECT_NE(server.heartbeats()[0].find("\"observationsDropped\":17"), std::string::npos) << server.heartbeats()[0];
}

TEST_F(LoopTest, AnAdvertNothingCanDateIsDroppedAtTheWriteAndCountedRatherThanKept) {
  // Task p1.7-25, the 1.6 review's second finding. The clock of this boot never got the time -
  // a Walter with no RTC whose heartbeat has not come back - and the server is away, which is
  // **exactly** the wake that keeps adverts. Nothing can date what the radio heard: there is no
  // epoch to write, `heardAtMillis` dies with the sleep, and the sleep's length is unknown. The
  // image used to carry epoch 0 and the next boot's `restoreKept` stamped the advert with the
  // moment of the restore - wrong by the whole outage, on the one observation the server draws a
  // coverage map from. So the advert is dropped at the write, and counted, which the heartbeat
  // says as soon as there is a server to say it to.
  platform.fakeClock().unset();
  ASSERT_FALSE(platform.clock().hasTime());
  server.failAlways(fake::FakeUplink::Fault::Unreachable);
  fake::FakeRetained store;
  Boot unit = boot(store);
  ASSERT_FALSE(unit.restored) << "a first boot: the store holds nothing";
  for (uint8_t i = 0; i < 5; i++) unit.loop->ring().push(advert(i, platform.millis()));

  const mm::WakeReport first = unit.loop->wake(hourly(), mm::Budget());

  EXPECT_EQ(first.heartbeat, mm::StepOutcome::Failed) << "the server is away, so the clock stays unset";
  ASSERT_FALSE(platform.clock().hasTime());
  EXPECT_TRUE(first.keptImageWritten) << "an image is still written: the counters cross the sleep in it";
  EXPECT_EQ(first.observationsNotKept, 5);
  EXPECT_EQ(first.observationsLeft, 0);
  EXPECT_EQ(unit.loop->ring().size(), 0u) << "the ring is made to agree with the image";
  EXPECT_EQ(unit.loop->ring().dropped(), 5u);
  EXPECT_TRUE(fake::LogCapture::the().holds("nothing can date them"));
  EXPECT_FALSE(fake::LogCapture::the().holds("do not fit")) << "the store was large; this is not a size";
  mm::KeptImageReader image;
  ASSERT_EQ(image.check(store.image().data(), store.image().size()), nullptr);
  EXPECT_EQ(image.advertCount(), 0u) << "not one of them is in the image";
  EXPECT_EQ(image.resultCount(), 0u);
  EXPECT_EQ(image.observationsDropped(), 5u) << "and the loss crosses the sleep";

  // The boot after the sleep, with a server that answers: the ring is empty, the count came back
  // with the image, and the heartbeat carries it - which is the whole of what the server learns
  // about an advert this unit could not date.
  server.answerAgain();
  server.answerHeartbeat(60, 1, 3600, false, kNow);
  Boot woken = boot(store, &unit);
  EXPECT_TRUE(woken.restored) << "an empty image is an image";
  EXPECT_EQ(woken.loop->ring().size(), 0u);
  EXPECT_EQ(woken.loop->ring().dropped(), 5u);
  platform.advanceSeconds(3600);  // past the backoff the failed wake left in the state

  const mm::WakeReport second = woken.loop->wake(hourly(), mm::Budget());

  EXPECT_EQ(second.heartbeat, mm::StepOutcome::Done);
  ASSERT_EQ(server.heartbeats().size(), 2u) << "the one the fake recorded before it faulted, and this one";
  EXPECT_NE(server.heartbeats().back().find("\"observationsDropped\":5"), std::string::npos)
      << server.heartbeats().back();
  EXPECT_TRUE(platform.clock().hasTime()) << "and the clock came from that heartbeat";
}

// The other side of the same rule: an advert the clock **can** date is kept with the moment it
// was heard, which is what task p1.6-22 put in the image and p1.7-25 did not touch.
TEST_F(LoopTest, AdvertsKeepTheMomentTheyWereHeardAcrossASleepThatRestartsEveryClock) {
  fake::FakeRetained store;
  Boot unit = boot(store);
  server.answerHeartbeat(60, 1, 3600, false, platform.clock().now());
  const uint32_t heardAtEpoch = platform.clock().now();
  for (uint8_t i = 0; i < 20; i++) unit.loop->ring().push(advert(i, platform.millis()));
  mm::Budget metered;
  metered.postBytes = 1;
  const mm::WakeReport first = unit.loop->wake(hourly(), metered);
  EXPECT_EQ(first.observations, mm::StepOutcome::NoBudget);
  EXPECT_EQ(first.observationsLeft, 20);
  EXPECT_TRUE(first.keptImageWritten);
  const mm::WakeState saved = unit.loop->state();
  unit.loop.reset();
  unit.jobs.reset();

  // The boot after the sleep, on a unit whose uptime clock starts at zero and whose wall clock
  // knows nothing until the heartbeat answers - the Walter with no RTC fitted, two hours later.
  fake::FakePlatform platform2;
  fake::FakeMesh mesh2{platform2};
  fake::FakeUplink server2{platform2};
  server2.setLinkUp(true);
  const uint32_t serverNow = heardAtEpoch + 7200;
  server2.setServerTime(serverNow);
  server2.answerHeartbeat(60, 1, 3600, false, serverNow);
  ASSERT_FALSE(platform2.clock().hasTime());
  ASSERT_EQ(platform2.millis(), 0u);
  std::unique_ptr<mm::JobRunner> jobs2(new mm::JobRunner());
  std::unique_ptr<mm::AgentLoop> loop2(new mm::AgentLoop());
  jobs2->begin(mesh2, server2, platform2, nullptr);
  loop2->begin(server2, platform2, mesh2, *jobs2, identity);
  loop2->setIdentity(self().c_str());
  loop2->setRetained(&store, keptScratch, sizeof keptScratch);
  ASSERT_TRUE(loop2->restore(saved));
  ASSERT_TRUE(loop2->restoreKept());
  ASSERT_EQ(loop2->ring().size(), 20u);
  EXPECT_EQ(loop2->ring().at(0).heardAtEpoch, heardAtEpoch) << "the moment it was heard came back with it";
  EXPECT_STREQ(loop2->ring().at(19).name, "Repeater 19");

  const mm::WakeReport second = loop2->wake(hourly(), mm::Budget());
  EXPECT_EQ(second.observationsPosted, 20);
  EXPECT_EQ(loop2->ring().size(), 0u);
  ASSERT_EQ(server2.observations().size(), 1u);
  const std::string items = memberOf(server2.observations()[0], "items");
  uint32_t at = 0;
  ASSERT_TRUE(mm::parseUtc(memberOf(items, "at").c_str(), at)) << items;
  EXPECT_EQ(at, heardAtEpoch) << "two hours late, on clocks that restarted, and stamped with when it was heard";
  EXPECT_EQ(platform2.clock().now(), serverNow) << "the heartbeat is where this boot's clock came from";
  EXPECT_NE(items.find("\"name\":\"Repeater 0\""), std::string::npos) << items;
  EXPECT_NE(items.find("\"role\":\"repeater\""), std::string::npos) << items;
}

TEST_F(LoopTest, EveryKindOfBadImageIsRefusedWholeAndCounted) {
  fake::FakeRetained store;
  Boot unit = boot(store);
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.queue({fake::Job(16021, "trace").leasedUntil(kLease).json(), fake::Job(16022, "trace").leasedUntil(kLease).json()});
  for (uint8_t i = 0; i < 3; i++) unit.loop->ring().push(advert(i, platform.millis()));
  mm::Budget metered;
  metered.postBytes = 1;
  ASSERT_EQ(unit.loop->wake(hourly(), metered).jobsRun, 2);
  ASSERT_EQ(store.writes(), 1);
  const std::vector<uint8_t> good = store.image();
  {
    mm::KeptImageReader whole;
    ASSERT_EQ(whole.check(good.data(), good.size()), nullptr);
    ASSERT_EQ(whole.resultCount(), 2u);
    ASSERT_EQ(whole.advertCount(), 3u);
  }
  unit.loop.reset();
  unit.jobs.reset();

  // The checksum written again over a header somebody changed on purpose, so that what is
  // tested is the check that comes after the checksum and not the checksum itself.
  const auto reseal = [](std::vector<uint8_t>& img) {
    const uint32_t crc = mm::crc32Of(img.data() + 8, img.size() - 8);
    img[4] = static_cast<uint8_t>(crc);
    img[5] = static_cast<uint8_t>(crc >> 8);
    img[6] = static_cast<uint8_t>(crc >> 16);
    img[7] = static_cast<uint8_t>(crc >> 24);
  };
  struct Damage {
    const char* name;
    std::function<void(std::vector<uint8_t>&)> apply;
    const char* said;
  };
  const Damage damages[] = {
      {"short", [](std::vector<uint8_t>& img) { img.resize(10); }, "shorter than a header"},
      {"torn", [](std::vector<uint8_t>& img) { img.resize(img.size() - 1); }, "torn"},
      {"not an image", [](std::vector<uint8_t>& img) { img[0] ^= 0xFF; }, "not a kept image"},
      {"another version",
       [&](std::vector<uint8_t>& img) {
         img[8] = static_cast<uint8_t>(mm::kKeptImageVersion + 1);
         reseal(img);
       },
       "another version"},
      {"a bad checksum", [](std::vector<uint8_t>& img) { img[mm::kKeptImageHeaderLen + 20] ^= 0x01; }, "checksum"},
      {"a count the buffer cannot hold",
       [&](std::vector<uint8_t>& img) {
         img[10] = static_cast<uint8_t>(mm::ResultBuffer::kMaxResults + 1);
         reseal(img);
       },
       "counts do not add up"},
      {"a record past the end",
       [&](std::vector<uint8_t>& img) {
         img[mm::kKeptImageHeaderLen + 11] = 0x7F;  // the first result's length, now enormous
         reseal(img);
       },
       "records do not add up"},
      {"a batch of more adverts than the image holds",
       [&](std::vector<uint8_t>& img) {
         img[14] = 4;  // the image holds three adverts, so no batch of four is in it
         reseal(img);
       },
       "counts do not add up"},
      {"a batch whose id is not in the image",
       [&](std::vector<uint8_t>& img) {
         img[14] = 2;  // two of the three adverts, but no block for the id behind them
         reseal(img);
       },
       "records do not add up"},
  };
  for (const Damage& damage : damages) {
    std::vector<uint8_t> bad = good;
    damage.apply(bad);
    store.set(bad);
    store.forgetCounts();
    fake::LogCapture::the().clear();
    std::unique_ptr<mm::JobRunner> jobs2(new mm::JobRunner());
    std::unique_ptr<mm::AgentLoop> loop2(new mm::AgentLoop());
    jobs2->begin(mesh, server, platform, nullptr);
    loop2->begin(server, platform, mesh, *jobs2, identity);
    loop2->setIdentity(self().c_str());
    loop2->setRetained(&store, keptScratch, sizeof keptScratch);

    EXPECT_FALSE(loop2->restoreKept()) << damage.name;
    EXPECT_EQ(jobs2->queueDepth(), 0) << damage.name << ": a result of a refused image reached the buffer";
    EXPECT_EQ(loop2->ring().size(), 0u) << damage.name << ": an advert of a refused image reached the ring";
    EXPECT_EQ(loop2->keptImagesRefused(), 1u) << damage.name;
    EXPECT_TRUE(fake::LogCapture::the().holds("refused whole")) << damage.name;
    EXPECT_TRUE(fake::LogCapture::the().holds(damage.said)) << damage.name << ": " << fake::LogCapture::the().text();

    // And the next wake writes a fresh image over the bad one, whatever it would hold, carrying
    // the count - so a refusal is a figure that survives the sleep and not a line that scrolled by.
    server.forgetCalls();
    server.answerHeartbeat(60, 1, 3600, false, platform.clock().now());
    const mm::WakeReport fresh = loop2->wake(hourly(), mm::Budget());
    EXPECT_TRUE(fresh.keptImageWritten) << damage.name;
    EXPECT_EQ(store.writes(), 1) << damage.name;
    mm::KeptImageReader written;
    ASSERT_EQ(written.check(store.image().data(), store.image().size()), nullptr) << damage.name;
    EXPECT_EQ(written.imagesRefused(), 1u) << damage.name;
    EXPECT_EQ(written.resultCount(), 0u) << damage.name;
  }

  // The count comes back from the image after a sleep, and a good image is read whole.
  {
    std::unique_ptr<mm::JobRunner> jobs2(new mm::JobRunner());
    std::unique_ptr<mm::AgentLoop> loop2(new mm::AgentLoop());
    jobs2->begin(mesh, server, platform, nullptr);
    loop2->begin(server, platform, mesh, *jobs2, identity);
    loop2->setRetained(&store, keptScratch, sizeof keptScratch);
    EXPECT_TRUE(loop2->restoreKept());
    EXPECT_EQ(loop2->keptImagesRefused(), 1u) << "the refusal before the sleep is still counted after it";
  }
  store.set(good);
  Boot whole = boot(store);
  EXPECT_TRUE(whole.restored);
  EXPECT_EQ(whole.jobs->queueDepth(), 2);
  EXPECT_EQ(whole.loop->ring().size(), 3u);
  EXPECT_EQ(whole.loop->keptImagesRefused(), 0u);
}

TEST_F(LoopTest, TheImageHoldsNothingAResultDoesNot) {
  // The rail, on the image's own bytes: a rotation, a guest login, a `cli` line and two logins
  // with passwords longer than a repeater keeps all pass through the runner, every result is
  // kept for the budget, and the image that would go to a flash somebody can read holds none of
  // the five secrets - because a result holds none, and the image holds nothing a result does not.
  const std::string admin = "hunter2";                       // MeshMaster.Agent.Tests' CredentialTests
  const std::string rotated = "Rotated-Admin-9";             // and its rotation
  // Three the test builds itself, each longer than the fifteen bytes a repeater keeps. They
  // were `JobCredential.json`'s samples until meshmaster.dk's task p4.15-131 shortened them to
  // fifteen - the server refuses to store a longer one now - but this end still cuts one that
  // arrives and says so, and the rail is that neither the whole secret nor the cut prefix
  // reaches the image. So they are typed here, where their length is the point.
  const std::string guestSample = "guest-password-sample";
  const std::string adminSample = "admin-password-sample";
  const std::string newSample = "new-password-sample";
  mesh.setAdminPassword(admin);
  mesh.setGuestPassword(guestSample);  // the repeater keeps fifteen bytes of it, as stock firmware does

  fake::FakeRetained store;
  Boot unit = boot(store);
  mm::Budget metered;
  metered.postBytes = 1;  // every result is kept, so every one of them is in the image

  // Wake one: the guest login and the CLI line.
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.queue({fake::Job(16031, "status").atClass("guest").leasedUntil(kLease).withGuestPassword(guestSample).json(),
                fake::Job(16032, "cli")
                    .atClass("admin")
                    .leasedUntil(kLease)
                    .withAdminPassword(admin)
                    .withAclLevel(mm::kPermReadOnly)
                    .withPayload("{\"command\":\"get name\"}")
                    .json()});
  ASSERT_EQ(unit.loop->wake(hourly(), metered).jobsRun, 2);
  // Wake two: the rotation, then a rotation to a value the firmware would cut, which is refused.
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.queue({fake::Job(16033, "password.set")
                    .atClass("admin")
                    .leasedUntil(kLease)
                    .withAdminPassword(admin)
                    .withNewPassword(rotated)
                    .withAclLevel(mm::kPermReadOnly)
                    .withPayload("{\"field\":\"adminPassword\"}")
                    .json(),
                fake::Job(16034, "password.set")
                    .atClass("admin")
                    .leasedUntil(kLease)
                    .withAdminPassword(rotated)
                    .withNewPassword(newSample)
                    .withAclLevel(mm::kPermReadOnly)
                    .withPayload("{\"field\":\"adminPassword\"}")
                    .json()});
  ASSERT_EQ(unit.loop->wake(hourly(), metered).jobsRun, 2);
  EXPECT_EQ(mesh.adminPassword(), rotated) << "the rotation went through";
  // Wake three: an admin login with the sample, which the repeater no longer answers.
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.queue(fake::Job(16035, "cli")
                   .atClass("admin")
                   .leasedUntil(kLease)
                   .withAdminPassword(adminSample)
                   .withAclLevel(mm::kPermReadOnly)
                   .withPayload("{\"command\":\"get name\"}")
                   .json());
  const mm::WakeReport third = unit.loop->wake(hourly(), metered);
  ASSERT_EQ(third.jobsRun, 1);
  ASSERT_EQ(unit.jobs->queueDepth(), 5) << "all five results kept";
  EXPECT_TRUE(third.keptImageWritten);

  // The image: five results, as they would be posted, and not one byte of a secret.
  const std::string image = store.text();
  mm::KeptImageReader whole;
  ASSERT_EQ(whole.check(store.image().data(), store.image().size()), nullptr);
  EXPECT_EQ(whole.resultCount(), 5u);
  for (long long id = 16031; id <= 16035; id++) {
    EXPECT_NE(image.find("\"clientId\":\"" + std::to_string(id) + "-"), std::string::npos) << "job " << id << " is not in the image";
  }
  // The rotation's echo, redacted: `password now: <set>`, with the angle brackets as the writer
  // writes them since task p1.6-24 - themselves, the relaxed encoder's clause 5
  // (agent/JsonWriter.h; they were \u003C and \u003E before it).
  EXPECT_NE(image.find("password now: <set>"), std::string::npos)
      << "the rotation's echo is in it, redacted: " << image.substr(image.find("16033-"), 600);
  EXPECT_NE(image.find("lock-out"), std::string::npos) << "the refused rotation's reason is in it";
  for (const std::string& secret : {admin, rotated, guestSample, adminSample, newSample}) {
    EXPECT_EQ(image.find(secret), std::string::npos) << "the image carries " << secret;
    // And the fifteen bytes a repeater would have kept of a longer one.
    EXPECT_EQ(image.find(secret.substr(0, mm::kMaxPasswordLen)), std::string::npos) << "the image carries " << secret;
    EXPECT_FALSE(fake::LogCapture::the().holds(secret)) << "a log line carries " << secret;
  }
  // The same bytes, read back after the sleep, are still what would be posted - and no more.
  Boot woken = boot(store, &unit);
  ASSERT_TRUE(woken.restored);
  EXPECT_EQ(woken.jobs->queueDepth(), 5);
  server.forgetCalls();
  server.answerHeartbeat(60, 1, 3600, false, platform.clock().now());
  EXPECT_EQ(woken.loop->wake(hourly(), mm::Budget()).resultsFlushed, 5);
  ASSERT_EQ(server.results().size(), 5u);
  for (const fake::PostedResult& posted : server.results()) {
    for (const std::string& secret : {admin, rotated, guestSample, adminSample, newSample}) {
      EXPECT_EQ(posted.body.find(secret.substr(0, mm::kMaxPasswordLen)), std::string::npos) << posted.body;
    }
  }
}

TEST_F(LoopTest, AWakeWritesAtMostOneImageAndNoneWhenTheStoreAlreadyHoldsIt) {
  fake::FakeRetained store;
  Boot unit = boot(store);
  EXPECT_FALSE(unit.restored);
  mm::Budget metered;
  metered.postBytes = 1;

  // Nothing kept and nothing in the store: no write.
  server.answerHeartbeat(60, 1, 3600, false, platform.clock().now());
  EXPECT_FALSE(unit.loop->wake(hourly(), mm::Budget()).keptImageWritten);
  EXPECT_EQ(store.writes(), 0);

  // A kept result: one write.
  server.answerHeartbeat(60, 1, 3600, true, platform.clock().now());
  server.queue(fake::Job(16041, "trace").leasedUntil(kLease).json());
  EXPECT_TRUE(unit.loop->wake(hourly(), metered).keptImageWritten);
  EXPECT_EQ(store.writes(), 1);

  // The same wake again with nothing new: the store already holds this image, so no write.
  server.answerHeartbeat(60, 1, 3600, false, platform.clock().now());
  EXPECT_FALSE(unit.loop->wake(hourly(), metered).keptImageWritten);
  EXPECT_FALSE(unit.loop->wake(hourly(), metered).keptImageWritten);
  EXPECT_EQ(store.writes(), 1);

  // Something new and a store that will not take it: said, and tried again at the next wake
  // even though nothing changed since, because what the store holds is unknown from here.
  unit.loop->ring().push(advert(1, platform.millis()));
  store.refuseWrites(true);
  const mm::WakeReport refused = unit.loop->wake(hourly(), metered);
  EXPECT_FALSE(refused.keptImageWritten);
  EXPECT_EQ(store.writes(), 2) << "one attempt";
  EXPECT_TRUE(fake::LogCapture::the().holds("the store would not take an image"));
  store.refuseWrites(false);
  EXPECT_TRUE(unit.loop->wake(hourly(), metered).keptImageWritten);
  EXPECT_EQ(store.writes(), 3);

  // Everything posted: the empty image is written once, and then not again.
  const mm::WakeReport drained = unit.loop->wake(hourly(), mm::Budget());
  EXPECT_EQ(drained.resultsFlushed, 1);
  EXPECT_EQ(drained.observationsPosted, 1);
  EXPECT_TRUE(drained.keptImageWritten);
  EXPECT_EQ(store.writes(), 4);
  EXPECT_FALSE(unit.loop->wake(hourly(), mm::Budget()).keptImageWritten);
  EXPECT_FALSE(unit.loop->wake(hourly(), mm::Budget()).keptImageWritten);
  EXPECT_EQ(store.writes(), 4);
  mm::KeptImageReader empty;
  ASSERT_EQ(empty.check(store.image().data(), store.image().size()), nullptr);
  EXPECT_EQ(empty.resultCount(), 0u);
  EXPECT_EQ(empty.advertCount(), 0u);
  EXPECT_EQ(store.image().size(), mm::kKeptImageHeaderLen);
}

// ---------------------------------------------------------------------------------------------
// A batch keeps its id over a sleep (task p1.13-55)
//
// `doObservations` says it itself: a batch built and not yet accepted must go out again exactly
// as it was, under the client id it was built with, because the server de-duplicates on that id.
// Until this task the id and the count lived in two fields of the loop and nowhere else, so a
// board that deep-sleeps woke with the adverts and no id, built a new batch of the old adverts
// and the new ones, and the server - which could not know - stored every one of them again. On
// 16 November 2026 the Walter unit sent batches of 13, 14, 15, 16, 17 and 18 adverts in six
// wakes running, and the hundred newest rows meshmaster.dk held from it were 19 adverts.

TEST_F(LoopTest, ABatchWhoseAnswerWasLostGoesOutAgainUnderItsIdAfterASleep) {
  fake::FakeRetained store;
  Boot unit = boot(store);
  server.answerHeartbeat(60, 1, 3600, false, platform.clock().now());
  for (uint8_t i = 0; i < 5; i++) unit.loop->ring().push(advert(i, platform.millis()));

  // The post reaches the server, which stores it; the answer never reaches the board.
  server.loseTheAnswerToObservations(1);
  const mm::WakeReport first = unit.loop->wake(hourly(), mm::Budget());

  EXPECT_EQ(first.observations, mm::StepOutcome::Failed);
  ASSERT_EQ(server.observations().size(), 1u);
  const std::string id = memberOf(server.observations()[0], "clientId");
  ASSERT_FALSE(id.empty());
  EXPECT_EQ(itemsIn(server.observations()[0]), 5);
  EXPECT_EQ(unit.loop->pendingBatchCount(), 5u);
  EXPECT_STREQ(unit.loop->pendingBatchId(), id.c_str());
  EXPECT_EQ(unit.loop->ring().size(), 5u) << "nothing is consumed until the server says it has them";
  ASSERT_TRUE(first.keptImageWritten);

  // The image holds the id and how many of its adverts the batch is - the whole of what a sleep
  // used to lose.
  mm::KeptImageReader image;
  ASSERT_EQ(image.check(store.image().data(), store.image().size()), nullptr);
  EXPECT_EQ(image.version(), mm::kKeptImageVersion);
  EXPECT_EQ(image.advertCount(), 5u);
  EXPECT_EQ(image.batchCount(), 5u);
  EXPECT_STREQ(image.batchId(), id.c_str());
  EXPECT_NE(store.text().find(id), std::string::npos) << "and it is in the bytes";

  // The sleep, and the boot after it: the first post is that batch, under that id.
  Boot woken = boot(store, &unit);
  ASSERT_TRUE(woken.restored);
  EXPECT_EQ(woken.loop->pendingBatchCount(), 5u);
  EXPECT_STREQ(woken.loop->pendingBatchId(), id.c_str());
  EXPECT_EQ(woken.loop->ring().size(), 5u);
  server.forgetCalls();
  server.answerHeartbeat(60, 1, 3600, false, platform.clock().now());
  platform.advanceSeconds(3600);  // past the backoff the failed post left in the state

  const mm::WakeReport second = woken.loop->wake(hourly(), mm::Budget());

  ASSERT_EQ(server.observations().size(), 1u);
  EXPECT_EQ(memberOf(server.observations()[0], "clientId"), id) << "the id it was built with";
  EXPECT_EQ(itemsIn(server.observations()[0]), 5) << "and the same five";
  for (int i = 0; i < 5; i++) {
    const std::string name = "\"name\":\"Repeater " + std::to_string(i) + "\"";
    EXPECT_NE(server.observations()[0].find(name), std::string::npos) << name;
  }
  // The server answers *had it already*, and the five cost the ring exactly themselves.
  EXPECT_TRUE(fake::LogCapture::the().holds("the server had this batch already"));
  EXPECT_EQ(second.observationsPosted, 5);
  EXPECT_EQ(woken.loop->ring().size(), 0u);
  EXPECT_EQ(woken.loop->pendingBatchCount(), 0u);
  EXPECT_STREQ(woken.loop->pendingBatchId(), "");

  // What was heard since goes out next, as a new batch under another id.
  for (uint8_t i = 10; i < 13; i++) woken.loop->ring().push(advert(i, platform.millis()));
  server.forgetCalls();
  server.answerHeartbeat(60, 1, 3600, false, platform.clock().now());
  const mm::WakeReport third = woken.loop->wake(hourly(), mm::Budget());

  EXPECT_EQ(third.observationsPosted, 3);
  ASSERT_EQ(server.observations().size(), 1u);
  EXPECT_NE(memberOf(server.observations()[0], "clientId"), id) << "a new batch is a new id";
  EXPECT_EQ(itemsIn(server.observations()[0]), 3);
  EXPECT_EQ(server.seenBatches().size(), 2u) << "two batches in all, and neither stored twice";
}

TEST_F(LoopTest, TheBatchIsStillThatBatchAfterASecondSleepWithTheAnswerLostAgain) {
  fake::FakeRetained store;
  Boot unit = boot(store);
  server.answerHeartbeat(60, 1, 3600, false, platform.clock().now());
  for (uint8_t i = 0; i < 5; i++) unit.loop->ring().push(advert(i, platform.millis()));
  server.loseTheAnswerToObservations(2);

  const mm::WakeReport first = unit.loop->wake(hourly(), mm::Budget());
  EXPECT_EQ(first.observations, mm::StepOutcome::Failed);
  ASSERT_EQ(server.observations().size(), 1u);
  const std::string id = memberOf(server.observations()[0], "clientId");
  ASSERT_FALSE(id.empty());

  // The first sleep, and a second wake whose answer is lost in the same way.
  Boot second = boot(store, &unit);
  ASSERT_TRUE(second.restored);
  EXPECT_STREQ(second.loop->pendingBatchId(), id.c_str());
  platform.advanceSeconds(3600);
  server.answerHeartbeat(60, 1, 3600, false, platform.clock().now());
  const mm::WakeReport again = second.loop->wake(hourly(), mm::Budget());
  EXPECT_EQ(again.observations, mm::StepOutcome::Failed);
  ASSERT_EQ(server.observations().size(), 2u);
  EXPECT_EQ(memberOf(server.observations()[1], "clientId"), id);
  EXPECT_EQ(second.loop->pendingBatchCount(), 5u);
  EXPECT_EQ(second.loop->ring().size(), 5u);

  // The second sleep: the third post is still that batch under that id, and the server - which
  // has had it since the first - stores nothing a third time.
  Boot third = boot(store, &second);
  ASSERT_TRUE(third.restored);
  EXPECT_STREQ(third.loop->pendingBatchId(), id.c_str());
  platform.advanceSeconds(3600);
  server.answerHeartbeat(60, 1, 3600, false, platform.clock().now());
  const mm::WakeReport last = third.loop->wake(hourly(), mm::Budget());

  ASSERT_EQ(server.observations().size(), 3u);
  EXPECT_EQ(memberOf(server.observations()[2], "clientId"), id) << "two sleeps on, the same batch";
  EXPECT_EQ(itemsIn(server.observations()[2]), 5);
  EXPECT_EQ(last.observationsPosted, 5);
  EXPECT_EQ(third.loop->ring().size(), 0u);
  EXPECT_EQ(server.seenBatches().size(), 1u) << "one batch reached the server, three times";
}

TEST_F(LoopTest, ABatchTheRingNoLongerHoldsIsForgottenAndNothingIsConsumedUnsent) {
  // A batch that is no longer whole is no longer that batch. Before this task the loop kept the
  // count and the id whatever the ring did under them: it would have posted the **new** oldest
  // five under the old id, the server would have de-duplicated on that id and stored nothing,
  // and `ring_.consume(5)` would have taken five adverts the server never saw. That is the same
  // failure a sleep caused, without a sleep.
  fake::FakeRetained store;
  Boot unit = boot(store);
  server.answerHeartbeat(60, 1, 3600, false, platform.clock().now());
  for (uint8_t i = 0; i < 5; i++) unit.loop->ring().push(advert(i, platform.millis()));
  server.loseTheAnswerToObservations(1);
  ASSERT_EQ(unit.loop->wake(hourly(), mm::Budget()).observations, mm::StepOutcome::Failed);
  ASSERT_EQ(server.observations().size(), 1u);
  const std::string id = memberOf(server.observations()[0], "clientId");
  ASSERT_EQ(unit.loop->pendingBatchCount(), 5u);

  // The channel is busy while the batch waits: the ring fills and drops its oldest, which are
  // the batch's own five.
  for (size_t i = 0; i < mm::ObservationRing::kCapacity; i++) {
    unit.loop->ring().push(advert(static_cast<uint8_t>(100 + i), platform.millis()));
  }
  ASSERT_EQ(unit.loop->ring().size(), mm::ObservationRing::kCapacity);
  ASSERT_EQ(unit.loop->ring().dropped(), 5u);

  platform.advanceSeconds(3600);
  server.forgetCalls();
  server.answerHeartbeat(60, 1, 3600, false, platform.clock().now());
  const mm::WakeReport second = unit.loop->wake(hourly(), mm::Budget());

  EXPECT_TRUE(fake::LogCapture::the().holds("is not the ring's oldest"));
  EXPECT_EQ(unit.loop->pendingBatchCount(), 0u);
  ASSERT_FALSE(server.observations().empty());
  int posted = 0;
  for (const std::string& batch : server.observations()) {
    EXPECT_NE(memberOf(batch, "clientId"), id) << "the forgotten id is never used again";
    posted += itemsIn(batch);
  }
  EXPECT_EQ(posted, static_cast<int>(mm::ObservationRing::kCapacity))
      << "every advert the ring still held went out; nothing was consumed unsent";
  EXPECT_EQ(second.observationsPosted, static_cast<int>(mm::ObservationRing::kCapacity));
  EXPECT_EQ(unit.loop->ring().size(), 0u);
  EXPECT_EQ(unit.loop->ring().dropped(), 5u) << "and the five the ring dropped are counted once";
}

TEST_F(LoopTest, AnImageThatCannotHoldEveryAdvertOfThePendingBatchKeepsNoBatch) {
  // Three of the five is not that batch: an id over three adverts would have the server
  // de-duplicate the whole of the batch away and store none of them.
  fake::FakeRetained small(mm::kKeptImageHeaderLen + 3 * mm::kKeptAdvertLen + mm::kKeptBatchIdLen);
  Boot unit = boot(small);
  server.answerHeartbeat(60, 1, 3600, false, platform.clock().now());
  for (uint8_t i = 0; i < 5; i++) unit.loop->ring().push(advert(i, platform.millis()));
  server.loseTheAnswerToObservations(1);

  const mm::WakeReport first = unit.loop->wake(hourly(), mm::Budget());

  ASSERT_EQ(server.observations().size(), 1u);
  const std::string id = memberOf(server.observations()[0], "clientId");
  ASSERT_EQ(unit.loop->pendingBatchCount(), 5u) << "in RAM it is still pending; the image is what cannot hold it";
  EXPECT_EQ(first.observationsNotKept, 2);
  EXPECT_TRUE(fake::LogCapture::the().holds("did not fit the image whole"));
  mm::KeptImageReader image;
  ASSERT_EQ(image.check(small.image().data(), small.image().size()), nullptr);
  EXPECT_EQ(image.advertCount(), 3u);
  EXPECT_EQ(image.batchCount(), 0u);
  EXPECT_STREQ(image.batchId(), "");
  EXPECT_EQ(small.image().size(), mm::kKeptImageHeaderLen + 3 * mm::kKeptAdvertLen)
      << "and the block held back for the id is not written";
  EXPECT_EQ(small.text().find(id), std::string::npos) << "the id is nowhere in the store";

  // After the sleep nothing is pending, and the three that came back go out as a new batch.
  Boot woken = boot(small, &unit);
  ASSERT_TRUE(woken.restored);
  EXPECT_EQ(woken.loop->pendingBatchCount(), 0u);
  EXPECT_EQ(woken.loop->ring().size(), 3u);
  server.forgetCalls();
  server.answerHeartbeat(60, 1, 3600, false, platform.clock().now());
  platform.advanceSeconds(3600);

  const mm::WakeReport second = woken.loop->wake(hourly(), mm::Budget());

  EXPECT_EQ(second.observationsPosted, 3);
  ASSERT_EQ(server.observations().size(), 1u);
  EXPECT_NE(memberOf(server.observations()[0], "clientId"), id);
  EXPECT_EQ(itemsIn(server.observations()[0]), 3);
}

TEST_F(LoopTest, AVersionOneImageIsStillReadAndHasNoBatchPending) {
  // The first boot after an update: what is in the store was written by the code as it was, and
  // it is taken rather than refused - the unit loses neither the result it kept nor the adverts
  // it heard, and there is no batch pending in it because that version could not keep one.
  fake::FakeRetained store;
  const std::string body = "{\"jobId\":16051,\"clientId\":\"job-16051\",\"outcome\":\"ok\"}";
  std::vector<mm::HeardAdvert> adverts{advert(7, 0), advert(8, 0)};
  store.set(versionOneImage(16051, body, adverts, kNow - 60));

  Boot unit = boot(store);

  EXPECT_TRUE(unit.restored);
  EXPECT_EQ(unit.loop->keptImagesRefused(), 0u) << "an image written before the update is not refused";
  EXPECT_EQ(unit.jobs->queueDepth(), 1);
  EXPECT_EQ(unit.loop->ring().size(), 2u);
  EXPECT_EQ(unit.loop->pendingBatchCount(), 0u);
  EXPECT_STREQ(unit.loop->pendingBatchId(), "");
  mm::KeptImageReader image;
  ASSERT_EQ(image.check(store.image().data(), store.image().size()), nullptr);
  EXPECT_EQ(image.version(), mm::kKeptImageVersionWithoutBatch);
  EXPECT_EQ(image.batchCount(), 0u);
  EXPECT_STREQ(image.batchId(), "");

  // And the wake posts both, under a batch id of its own, and writes a version 2 image over it.
  server.answerHeartbeat(60, 1, 3600, false, platform.clock().now());
  const mm::WakeReport first = unit.loop->wake(hourly(), mm::Budget());

  EXPECT_EQ(first.resultsFlushed, 1);
  ASSERT_EQ(server.results().size(), 1u);
  EXPECT_EQ(server.results()[0].jobId, 16051);
  EXPECT_EQ(server.results()[0].body, body) << "byte for byte what the older firmware kept";
  EXPECT_EQ(first.observationsPosted, 2);
  ASSERT_EQ(server.observations().size(), 1u);
  EXPECT_EQ(itemsIn(server.observations()[0]), 2);
  mm::KeptImageReader after;
  ASSERT_EQ(after.check(store.image().data(), store.image().size()), nullptr);
  EXPECT_EQ(after.version(), mm::kKeptImageVersion) << "and what it writes from here is version 2";
}

TEST(WhatASleepKeeps, TheLargestImageTheLibraryCanWriteIsTheConstant) {
  // The figure a consumer sizes its scratch and its flash region by, against what the writer
  // actually produces for the most it can ever be asked to hold: a full result buffer, a full
  // ring, and a pending batch's id (task p1.13-55).
  std::vector<uint8_t> scratch(mm::kMaxKeptImageLen);
  mm::KeptImageWriter image(scratch.data(), scratch.size());
  image.setPendingBatch("obs-0102030405060708090a0b0c0d0e0f10", mm::kObservationBatchSize);
  const size_t bodyLen = mm::ResultBuffer::kCapacityBytes / mm::ResultBuffer::kMaxResults;
  const std::string body(bodyLen, 'x');
  for (size_t i = 0; i < mm::ResultBuffer::kMaxResults; i++) {
    ASSERT_TRUE(image.addResult(static_cast<long long>(i), body.data(), body.size())) << i;
  }
  mm::HeardAdvert a;
  for (size_t i = 0; i < mm::ObservationRing::kCapacity; i++) ASSERT_TRUE(image.addAdvert(a, kNow)) << i;
  EXPECT_FALSE(image.addAdvert(a, kNow)) << "the ring's capacity is the most there can be";

  const size_t len = image.finish(0, 0, 0);

  EXPECT_EQ(len, mm::kMaxKeptImageLen) << "the constant and what the writer produces are one figure";
  EXPECT_EQ(image.length(), mm::kMaxKeptImageLen);
  EXPECT_EQ(image.batchCount(), mm::kObservationBatchSize);
  mm::KeptImageReader back;
  ASSERT_EQ(back.check(scratch.data(), len), nullptr);
  EXPECT_EQ(back.resultCount(), mm::ResultBuffer::kMaxResults);
  EXPECT_EQ(back.advertCount(), mm::ObservationRing::kCapacity);
  EXPECT_EQ(back.batchCount(), mm::kObservationBatchSize);
  EXPECT_STREQ(back.batchId(), "obs-0102030405060708090a0b0c0d0e0f10");
}

TEST(WhatASleepKeeps, TheCrcIsTheOneZlibAndTheEspRomCompute) {
  // CRC-32/ISO-HDLC's check value, so a consumer may verify an image with the CRC it has.
  const char* check = "123456789";
  EXPECT_EQ(mm::crc32Of(reinterpret_cast<const uint8_t*>(check), 9), 0xCBF43926u);
  EXPECT_EQ(mm::crc32Of(nullptr, 0), 0u);
}

TEST(WhatASleepKeeps, TheHeltecsLoopNeverTouchesTheStore) {
  // `loop()` is the Heltec, and the store is a sleeping consumer's: the loop's text holds that
  // every use of the store is inside the two functions only `wake()` and a consumer reach.
  const std::string loop = readFile(fs::path(PROJECT_DIR) / "lib/agent-core/src/AgentLoop.cpp");
  ASSERT_FALSE(loop.empty());
  const auto bodyOf = [&loop](const char* signature) {
    const size_t at = loop.find(signature);
    EXPECT_NE(at, std::string::npos) << signature;
    if (at == std::string::npos) return std::string();
    const size_t end = loop.find("\n}", at);
    EXPECT_NE(end, std::string::npos) << signature;
    return loop.substr(at, end - at);
  };
  const std::string heltec = bodyOf("void AgentLoop::loop() {");
  EXPECT_EQ(heltec.find("retained_"), std::string::npos) << "loop() reaches the store";
  EXPECT_EQ(heltec.find("keepAcrossSleep("), std::string::npos) << "loop() writes an image";
  EXPECT_EQ(heltec.find("restoreKept("), std::string::npos) << "loop() reads an image";

  // Every call on the store is inside keepAcrossSleep, restoreKept, setRetained or the one
  // helper that asks the store's capacity for them.
  const std::string keep = bodyOf("void AgentLoop::keepAcrossSleep(WakeReport& report) {");
  const std::string read = bodyOf("bool AgentLoop::restoreKept() {");
  const std::string set = bodyOf("void AgentLoop::setRetained(IRetained* store, uint8_t* scratch, size_t scratchLen) {");
  const std::string cap = bodyOf("size_t AgentLoop::imageCap() const {");
  size_t uses = 0;
  for (const char* call : {"retained_->", "store->"}) {
    size_t at = 0;
    while ((at = loop.find(call, at)) != std::string::npos) {
      uses++;
      at += std::strlen(call);
    }
  }
  size_t inside = 0;
  for (const std::string* body : {&keep, &read, &set, &cap}) {
    for (const char* call : {"retained_->", "store->"}) {
      size_t at = 0;
      while ((at = body->find(call, at)) != std::string::npos) {
        inside++;
        at += std::strlen(call);
      }
    }
  }
  EXPECT_GE(uses, 3u) << "no use of the store was found at all: this test has stopped checking anything";
  EXPECT_EQ(uses, inside) << "the store is used somewhere other than the functions a sleeping consumer reaches";
  // And the one write is at the end of wake(), after every step, once.
  const std::string wake = bodyOf("WakeReport AgentLoop::wake(const WakeIntent& intent, const Budget& budget) {");
  const size_t written = wake.find("keepAcrossSleep(report);");
  ASSERT_NE(written, std::string::npos);
  EXPECT_EQ(wake.find("keepAcrossSleep(", written + 1), std::string::npos) << "written twice in one wake";
  EXPECT_GT(written, wake.find("wakeObservations(report);")) << "the image goes after the last step";
}

// ---------------------------------------------------------------------------------------------
// The rule the fakes cannot reach: there is one place a call to the server is made from
//
// Every case above holds what a wake spends. These two hold that it *cannot* spend anything
// uncounted: the library's own text, read for the seven calls `IUplink` has and for where they
// are made. A call added to a step tomorrow and counted nowhere is a red build here, which is
// what "through one place" has to mean to be worth saying.

// The calls of IUplink: its virtual methods that are not `const`. The seven of API §3 cost a
// request each; the accessors beside them (`configured`, `link`, `lastCall`, ...) are reads of
// what the last one left and cost nothing. The list comes out of the header rather than being
// typed here, so a call added to the interface is a call this test looks for.
std::vector<std::string> uplinkCalls() {
  const std::string header = readFile(fs::path(PROJECT_DIR) / "lib/agent-core/include/agent/IUplink.h");
  std::vector<std::string> names;
  size_t at = 0;
  while ((at = header.find("virtual ", at)) != std::string::npos) {
    const size_t eol = header.find('\n', at);
    const size_t open = header.find('(', at);
    at += 8;
    if (open == std::string::npos || eol == std::string::npos || open > eol) continue;
    const size_t close = header.find(')', open);
    if (close == std::string::npos) continue;
    if (header.compare(close, 7, ") const") == 0) continue;  // an accessor: no request, no time
    size_t start = open;
    while (start > 0) {
      const char c = header[start - 1];
      if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '~')) break;
      start--;
    }
    const std::string name = header.substr(start, open - start);
    if (name.empty() || name[0] == '~') continue;
    names.push_back(name);
  }
  return names;
}

TEST(TheWakesLedger, EveryCallToTheServerInTheLibraryIsMadeThroughIt) {
  const std::vector<std::string> calls = uplinkCalls();
  ASSERT_GE(calls.size(), 7u) << "IUplink's calls could not be read out of the header";
  for (const char* expected : {"fetchConfig", "postHeartbeat", "postObservations", "claimJobs", "postJobResult",
                               "extendLease", "postProgress"}) {
    EXPECT_NE(std::find(calls.begin(), calls.end(), std::string(expected)), calls.end())
        << expected << " is not in the list this test checks";
  }

  int found = 0;
  for (const char* file : {"lib/agent-core/src/AgentLoop.cpp", "lib/agent-core/src/JobRunner.cpp"}) {
    const std::string text = readFile(fs::path(PROJECT_DIR) / file);
    ASSERT_FALSE(text.empty()) << file;
    size_t from = 0;
    int line = 1;
    while (from < text.size()) {
      size_t eol = text.find('\n', from);
      if (eol == std::string::npos) eol = text.size();
      const std::string one = text.substr(from, eol - from);
      for (const std::string& call : calls) {
        if (one.find("server_->" + call + "(") == std::string::npos) continue;
        found++;
        EXPECT_NE(one.find("spend("), std::string::npos)
            << file << ":" << line << " calls the server outside the wake's ledger:" << one;
      }
      from = eol + 1;
      line++;
    }
  }
  EXPECT_GE(found, 5) << "no call site was found at all: this test has stopped checking anything";
}

TEST(TheWakesLedger, TheRunnerHasNoUnboundedFlushAndAsksBeforeEveryPost) {
  const std::string runner = readFile(fs::path(PROJECT_DIR) / "lib/agent-core/src/JobRunner.cpp");
  ASSERT_FALSE(runner.empty());

  // One flush, and it asks the budget about every body before it goes. The pair of overloads 18
  // left - one bounded, one not - is what let the job step flush a day of results under no cap.
  EXPECT_EQ(runner.find("flushResults(size_t"), std::string::npos) << "the unbounded flush is back";
  const size_t flush = runner.find("int JobRunner::flushResults() {");
  ASSERT_NE(flush, std::string::npos);
  const size_t flushEnd = runner.find("\n}", flush);
  ASSERT_NE(flushEnd, std::string::npos);
  const std::string flushBody = runner.substr(flush, flushEnd - flush);
  EXPECT_NE(flushBody.find("if (!mayPost(len))"), std::string::npos) << "the flush does not ask the budget";

  // And `post()` - which every job's result goes through - flushes the queue first, asks before
  // its own body goes out, and keeps it when the answer is no.
  const size_t post = runner.find("bool JobRunner::post(long long jobId, const char* body, size_t len) {");
  ASSERT_NE(post, std::string::npos);
  const size_t postEnd = runner.find("\n}", post);
  ASSERT_NE(postEnd, std::string::npos);
  const std::string postBody = runner.substr(post, postEnd - post);
  const size_t queueFirst = postBody.find("flushResults();");
  const size_t asks = postBody.find("mayPost(len)");
  const size_t sends = postBody.find("server_->postJobResult(");
  const size_t keeps = postBody.find("results_.push(");
  ASSERT_NE(queueFirst, std::string::npos) << "post() no longer posts the queue ahead of this result first";
  ASSERT_NE(asks, std::string::npos) << "post() does not ask the budget";
  ASSERT_NE(sends, std::string::npos);
  ASSERT_NE(keeps, std::string::npos);
  EXPECT_LT(queueFirst, sends) << "the queue goes first, or the server sees results out of order";
  EXPECT_LT(asks, sends) << "the budget is asked before the body goes out";
  EXPECT_NE(postBody.find("kept: budget"), std::string::npos) << "and a result the budget kept says so";
}

}  // namespace

// PlatformIO's googletest integration links no gtest_main, so every test file brings its own.
int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
