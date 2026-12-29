// The job runner, end to end, on a host (task p1.5-17).
//
// `JobRunner` is driven here exactly as the board drives it - `claimAndRun()` against the three
// seams - with a scripted repeater behind the mesh (support/FakeMesh.h), a scripted server behind
// the uplink (support/FakeUplink.h) and a clock that only moves when the library asks it to
// (support/FakePlatform.h). Nothing sleeps: the airtime budget's twenty-second gap is twenty
// thousand turns of arithmetic, so eleven minutes of a config read is milliseconds here.
//
// What each test is for is EXIT-NODES §5's *Behaviour that matters*, §6's outcomes and §7's
// table: one transaction at a time, the gap and the per-minute cap, a bounded retry inside a
// transaction, sessions reused, credentials that never outlive their job, and the thirteen types
// with the transaction count §7 prices each of them at. The result of every job is held against
// the **shape** of its contract fixture - the members ContractsJson writes, in its order;
// test/test_job_results holds the same writers to those fixtures byte for byte for one sample
// each, and this says a *run* of the runner produces that shape.
//
// The suite's first test is the one that keeps the fake honest: every answer `FakeMesh` gives
// cites a companion fixture or a function of the pinned firmware, and the manifest at the top of
// that file is walked against its own body.

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include <agent/ConfigRead.h>
#include <agent/Iso8601.h>
#include <agent/JobEnvelopes.h>
#include <agent/JobResults.h>
#include <agent/JobRunner.h>
#include <agent/LoginSequence.h>

#include <support/FakeMesh.h>
#include <support/FakePlatform.h>
#include <support/FakeUplink.h>
#include <support/Fixtures.h>
#include <support/Jobs.h>

#ifndef PROJECT_DIR
#error "PROJECT_DIR must be defined; platformio.ini's [env:native] does it"
#endif

namespace {

namespace fs = std::filesystem;

// A Thursday in September 2026, as every fixture's timestamps are.
constexpr uint32_t kNow = 1790000000;
constexpr uint32_t kLease = kNow + 1800;

const std::string& repeater() { return fake::repeaterKey(); }
const std::string& self() { return fake::selfKey(); }
const std::string& stranger() { return fake::strangerKey(); }

// One member of a JSON object, by name, with its braces: how a test reads the `data` out of a
// result envelope without a parser. Good enough for the envelopes this firmware writes, in which
// no nested object repeats a member name of the envelope itself.
std::string memberOf(const std::string& json, const std::string& key) {
  const std::string needle = "\"" + key + "\":";
  const size_t found = json.find(needle);
  if (found == std::string::npos) return "";
  size_t at = found + needle.size();
  while (at < json.size() && json[at] == ' ') at++;
  if (at >= json.size()) return "";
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
  if (json[at] == '"') {
    // The value, unescaped. ContractsJson escapes more than JSON insists on - an apostrophe is
    // `'` and a `<` is `<`, as System.Text.Json's encoder writes them - so a test that
    // read the raw bytes could not look for a sentence with an apostrophe in it.
    std::string text;
    for (size_t i = at + 1; i < json.size(); i++) {
      if (json[i] == '"') return text;
      if (json[i] != '\\') {
        text.push_back(json[i]);
        continue;
      }
      if (++i >= json.size()) break;
      switch (json[i]) {
        case 'n': text.push_back('\n'); break;
        case 'r': text.push_back('\r'); break;
        case 't': text.push_back('\t'); break;
        case 'b': text.push_back('\b'); break;
        case 'f': text.push_back('\f'); break;
        case 'u': {
          if (i + 4 >= json.size()) return text;
          const int code = std::stoi(json.substr(i + 1, 4), nullptr, 16);
          i += 4;
          if (code < 0x80) text.push_back(static_cast<char>(code));
          break;
        }
        default: text.push_back(json[i]); break;
      }
    }
    return "";
  }
  size_t end = at;
  while (end < json.size() && json[end] != ',' && json[end] != '}') end++;
  return json.substr(at, end - at);
}

// A repeater with `count` neighbours: different keys, newest first, which is the order the
// firmware answers in and all these tests read of them.
std::vector<fake::NeighbourEntry> neighbourList(int count) {
  std::vector<fake::NeighbourEntry> list;
  for (int i = 0; i < count; i++) {
    char prefix[17];
    std::snprintf(prefix, sizeof prefix, "%016d", i);
    list.push_back(fake::NeighbourEntry{std::string(prefix) + std::string(48, '1'),
                                        60u * static_cast<uint32_t>(i + 1), 24});
  }
  return list;
}

// The frames of a job, in order, with the ways back among them - `mesh.frames()` as a sentence,
// so a failure prints what went on the air rather than an index.
std::string framesOf(const fake::FakeMesh& mesh) {
  std::string out;
  for (const std::string& frame : mesh.frames()) {
    if (!out.empty()) out += " ";
    out += frame;
  }
  return out;
}

// Two invented job types compiled in beside the fourteen: what a consumer of the library does
// with `IJobExtension` (agent/IJobExtension.h).
class FakeExtension : public mm::IJobExtension {
 public:
  int typeCount() const override { return 2; }
  const char* type(int i) const override { return i == 0 ? "walter.sleep" : "walter.firmware"; }

  bool run(const mm::ClaimedJob& job, mm::JobContext& ctx, mm::ResultWriter& out) override {
    ran.emplace_back(job.type);
    if (std::strcmp(job.type, "walter.sleep") != 0 && std::strcmp(job.type, "walter.firmware") != 0) return false;
    ctx.log("the extension ran this type");
    waited = ctx.replyWaitMs();
    if (!ctx.spend()) {
      out.outcome(mm::Outcome::Timeout);
      return true;
    }
    uint32_t tag = 0;
    const mm::SendResult sent = ctx.mesh().sendRequest(mm::kReqTypeGetStatus, nullptr, 0, tag);
    answered = sent != mm::SendResult::Failed && ctx.mesh().awaitReply(tag, ctx.replyWaitMs(), nullptr);
    const std::string data = std::string("{\"slept\":true,\"heardTheRepeater\":") + (answered ? "true" : "false") + "}";
    out.data(data.c_str(), data.size());
    out.outcome(mm::Outcome::Ok);
    return true;
  }

  std::vector<std::string> ran;
  uint32_t waited = 0;
  bool answered = false;
};

// ---------------------------------------------------------------------------------------------
// The harness

class RunnerTest : public ::testing::Test {
 protected:
  void SetUp() override {
    fake::LogCapture::the().begin();
    platform.fakeClock().setFromNetwork(kNow);
    mesh.setKey(repeater());
    mesh.setSelfKey(self());
    mesh.setAdminPassword("adm1n-pass");
    mesh.setRepeaterClock(kNow - 600);
    server.setLinkUp(true);
    server.setServerTime(kNow);
    runner.begin(mesh, server, platform, nullptr);
    runner.setIdentity(self().c_str());
    // A budget wide enough that most tests measure behaviour and not the gate; the gate's own
    // test sets the conservative default of §8 instead.
    setBudget(60, 1);
  }

  void setBudget(int perMinute, int gapSeconds) {
    mm::AgentBudget budget;
    budget.maxTransactionsPerMinute = perMinute;
    budget.minGapSeconds = gapSeconds;
    runner.setBudget(budget);
  }

  // One claim with one job, run to the end. Returns the result body the server was handed.
  std::string run(const fake::Job& job) {
    server.queue(job.json());
    const int ran = runner.claimAndRun();
    EXPECT_EQ(ran, 1) << "the claim did not hand over the job";
    EXPECT_FALSE(server.results().empty()) << "no result was posted";
    return server.results().empty() ? std::string() : server.results().back().body;
  }

  // The payload of the daily `config.read` of meshmaster.dk's key table: **thirty** keys, of
  // which `regions` is two commands and `acl` the binary access-list request, so the read is
  // 30 + the two extras + 1 = 33 transactions and `kThirtyKeyRead` **34** with its login -
  // EXIT-NODES §7's `config.read` row, and the shape of job 22032, the read that reset a Walter
  // on 7 November 2026. Every key the fake's repeater does not already hold is given a value
  // here, so that what these tests measure is the pacing and nothing else.
  std::string thirtyKeyPayload() {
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
  static constexpr int kThirtyKeyRead = 34;

  std::string outcomeOf(const std::string& body) const { return memberOf(body, "outcome"); }

  // What `sessions` prints, for a test that asks whether a session was kept at all (task
  // p1.29-86): `0 live of 4 slots` or `1 live of 4 slots`, and the keys under it.
  std::string sessionsReport() const {
    class Out : public mm::TextOut {
     public:
      void write(const char* text, size_t len) override { out.append(text, len); }
      std::string out;
    };
    Out sink;
    runner.reportSessions(sink);
    return sink.out;
  }
  // Where a failed job failed (task p1.7-28), or "" when the result carries no such member -
  // which is what `memberOf` gives for an absent one, and an absent one is the point of half the
  // tests below.
  std::string failedAtOf(const std::string& body) const { return memberOf(body, "failedAt"); }
  // The tier a job that ran **below** the class it asked for ran at (meshmaster.dk's task
  // p4.30-180), or "" when the envelope carries no such member - which is every job that ran at
  // the class it asked for, and is half of what the tests below assert.
  //
  // **The envelope's own member, not the one in `data`.** `LoginBelowClassResult` is the one
  // result record that repeats a member name of the envelope (`{"loggedInAs","needed"}`), which
  // is exactly the case these tests have to tell apart: a refusal says the tier in its data and
  // nothing on the envelope. So the top-level keys decide whether it is there at all, and the
  // value is read with `data` cut out.
  std::string loggedInAsOf(const std::string& body) const {
    const std::vector<std::string> keys = fake::keysOf(body);
    if (std::find(keys.begin(), keys.end(), "loggedInAs") == keys.end()) return "";
    std::string envelope = body;
    const std::string data = dataOf(body);
    const size_t at = data.empty() ? std::string::npos : envelope.find(data);
    if (at != std::string::npos) envelope.erase(at, data.size());
    return memberOf(envelope, "loggedInAs");
  }
  // The clock the last answered login of the job showed, and this board's own at that moment
  // (meshmaster.dk's task p4.37-210), or "" when the envelope carries no such member - which is
  // every job that made no login of its own, every job the mesh answered without the air, and
  // every result of a board whose own clock is not set. Neither name appears in any result
  // record, so the top-level member is the only one there is to find.
  // **What the line that ends a region load came to** (task p1.33-96), as the envelope's own
  // object - `{"state":...,"tries":...}` with `regions` only where a load really was open - or ""
  // when the result carries no such member, which is every job that sent no such line. No result
  // record of any type carries a member of that name, so the top-level one is the only one there
  // is to find.
  std::string regionLoadOf(const std::string& body) const { return memberOf(body, "regionLoad"); }
  // **What the job did about logging in** (task p1.33-97), as the envelope's own member: `none`,
  // `afterSilence`, or "" when the result carries no such member - which is every job that logged
  // in as before. No result record of any type carries a member of that name, so the top-level one
  // is the only one there is to find.
  std::string loginOf(const std::string& body) const { return memberOf(body, "login"); }
  // **The way back the job told, as the envelope's own members** (task p1.34-99): `pathHome`, the
  // hops in the order travelled, and `pathHomeFrom`, which of the three the hops came from - or ""
  // for a job that told no way back at all, which is what `memberOf` gives for an absent member.
  // Neither name appears in any result record: a discover's `path` record carries `home`, and that
  // is a different member of a different envelope.
  std::string pathHomeOf(const std::string& body) const { return memberOf(body, "pathHome"); }
  std::string pathHomeFromOf(const std::string& body) const { return memberOf(body, "pathHomeFrom"); }
  // **What the job heard of its own packets** (task p1.34-99): the `air` record, or "" for a job
  // that sent nothing through a hop - which includes every job on a mesh that does not listen for
  // a relay, and that is every mesh until a test turns the listening on.
  std::string airOf(const std::string& body) const { return memberOf(body, "air"); }
  std::string repeaterClockOf(const std::string& body) const { return memberOf(body, "repeaterClockS"); }
  std::string agentClockOf(const std::string& body) const { return memberOf(body, "agentClockS"); }
  // **The level this job's own answered login carried** (task p1.37-104), as the envelope's own
  // last member - or "" where the result carries none, which is every job that made no login of
  // its own, every login nobody answered, and every answer that named no level. No result record
  // of any type carries a member of that name, so the top-level one is the only one there is to
  // find.
  std::string firmwareLevelOf(const std::string& body) const { return memberOf(body, "firmwareLevel"); }

  // **The envelope of a job that carries `loggedInAs` *and* the clock pair**, which no single
  // fixture has: `JobResultReportAtGuest.json` ends at `loggedInAs` and
  // `JobResultReportWithClock.json` never carries one. `JobResultReport`'s own parameter order
  // ends `… log, failedAt, loggedInAs, repeaterClockS, agentClockS`, and each fixture proves
  // half of it - so a body that follows **both**, with the other half cut out, follows the
  // record. An `acl`-class read a guest login served and which made that login itself is the one
  // result with both halves at once.
  ::testing::AssertionResult followsBothFixtures(const std::string& body) const {
    const std::size_t clockAt = body.find(",\"repeaterClockS\":");
    if (clockAt == std::string::npos) return ::testing::AssertionFailure() << "no clock members: " << body;
    const ::testing::AssertionResult tierLast =
        fake::followsShapeOf(body.substr(0, clockAt) + "}", fake::contract("JobResultReportAtGuest"));
    if (!tierLast) return tierLast;
    const std::size_t tierAt = body.find(",\"loggedInAs\":\"");
    if (tierAt == std::string::npos) return ::testing::AssertionFailure() << "no loggedInAs: " << body;
    std::string withoutTheTier = body;
    withoutTheTier.erase(tierAt, body.find(',', tierAt + 1) - tierAt);
    return fake::followsShapeOf(withoutTheTier, fake::withTheLastMembers(fake::contract("JobResultReportWithClock")));
  }
  std::string dataOf(const std::string& body) const { return memberOf(body, "data"); }
  // How many `time <unix>` lines went on the air: the one line that sets a repeater's clock.
  int timeLinesSent() const {
    int n = 0;
    for (const fake::Send& s : mesh.sends()) {
      if (s.kind == fake::Send::Kind::Cli && s.text.rfind("time ", 0) == 0) n++;
    }
    return n;
  }
  std::string logOf(const std::string& body) const { return memberOf(body, "log"); }
  int transactionsOf(const std::string& body) const { return std::atoi(memberOf(body, "transactions").c_str()); }
  // Every `prefix` of a result's hops, in order: a trace's round trip, or a neighbours page.
  std::vector<std::string> prefixesOf(const std::string& data) const {
    std::vector<std::string> out;
    const std::string needle = "\"prefix\":\"";
    size_t at = 0;
    while ((at = data.find(needle, at)) != std::string::npos) {
      at += needle.size();
      const size_t end = data.find('"', at);
      if (end == std::string::npos) break;
      out.push_back(data.substr(at, end - at));
      at = end;
    }
    return out;
  }

  // The repeater's own neighbour count out of a neighbours result (task p1.15-56), or -1 when
  // the result does not carry one - which after this task is only a job that wrote no result.
  int totalOf(const std::string& data) const {
    const std::string said = memberOf(data, "total");
    return said.empty() ? -1 : std::atoi(said.c_str());
  }

  fake::FakePlatform platform;
  fake::FakeMesh mesh{platform};
  fake::FakeUplink server{platform};
  mm::JobRunner runner;
};

// ---------------------------------------------------------------------------------------------
// The fake's citations

// Every answer of FakeMesh names a companion fixture or a function of the firmware at the pin,
// and the manifest at the top of that file is the list - walked against the body, both ways, the
// way test_contract_fixtures walks its own manifest. A fake nobody can check is a fake that
// drifts; this is what makes a MeshCore bump re-read it (tasks/sync/TEMPLATE.md).
TEST(Citations, EveryAnswerOfTheFakeCitesAFixtureOrAFirmwareFunction) {
  const fs::path root(PROJECT_DIR);
  const std::string text = fake::readWholeFile(root / "test" / "support" / "FakeMesh.h");
  ASSERT_FALSE(text.empty());

  // The pin and the tag platformio.ini names, which every `fw` citation must agree with.
  const std::string ini = fake::readWholeFile(root / "platformio.ini");
  std::string pin;
  std::string tag;
  {
    std::istringstream lines(ini);
    std::string line;
    while (std::getline(lines, line)) {
      if (line.rfind("pin = ", 0) == 0 && pin.empty()) pin = line.substr(6);
      if (line.rfind("tag = ", 0) == 0 && tag.empty()) tag = line.substr(6);
      while (!pin.empty() && (pin.back() == '\r' || pin.back() == ' ')) pin.pop_back();
      while (!tag.empty() && (tag.back() == '\r' || tag.back() == ' ')) tag.pop_back();
    }
  }
  ASSERT_EQ(pin.size(), 40u) << "platformio.ini's [meshcore].pin";
  ASSERT_FALSE(tag.empty());
  // The fixtures cite the same commit under two names - the repeater build and the companion
  // build - and so does this file.
  std::set<std::string> tags = {tag};
  if (tag.rfind("companion-", 0) == 0) tags.insert("repeater-" + tag.substr(10));

  // The manifest: `// answer: <name>  cite: <citation>`, between its two markers.
  const size_t from = text.find("---- answers (the manifest) ---");
  const size_t to = text.find("---- end of the manifest ---");
  ASSERT_NE(from, std::string::npos) << "FakeMesh.h has no answer manifest";
  ASSERT_NE(to, std::string::npos);
  ASSERT_LT(from, to);

  std::set<std::string> declared;
  int citations = 0;
  const bool haveMeshCore = fs::is_directory(root / ".pio" / "libdeps" / "heltec_v3" / "MeshCore");
  std::istringstream manifest(text.substr(from, to - from));
  std::string line;
  while (std::getline(manifest, line)) {
    const size_t answer = line.find("answer: ");
    if (answer == std::string::npos) continue;
    const size_t cite = line.find("cite: ");
    ASSERT_NE(cite, std::string::npos) << "the manifest line names an answer and no citation: " << line;
    std::string name = line.substr(answer + 8, cite - answer - 8);
    while (!name.empty() && name.back() == ' ') name.pop_back();
    ASSERT_FALSE(name.empty()) << line;
    declared.insert(name);
    citations++;

    std::istringstream words(line.substr(cite + 6));
    std::string kind;
    words >> kind;
    if (kind == "fixture") {
      std::string file;
      words >> file;
      EXPECT_TRUE(fs::is_regular_file(root / "tests" / "fixtures" / "companion" / file))
          << name << " cites a fixture that is not in the tree: " << file;
      continue;
    }
    ASSERT_EQ(kind, "fw") << "a citation is a `fixture` or a `fw` and nothing else: " << line;
    std::string citedTag;
    std::string citedPin;
    std::string where;
    std::string function;
    words >> citedTag >> citedPin >> where >> function;
    EXPECT_TRUE(tags.count(citedTag) > 0) << name << " cites the tag " << citedTag << ", and the pin is " << tag;
    EXPECT_EQ(pin.rfind(citedPin, 0), 0u) << name << " cites the commit " << citedPin << ", and the pin is " << pin;
    const size_t colon = where.rfind(':');
    ASSERT_NE(colon, std::string::npos) << "a `fw` citation names a file and a line range: " << line;
    const std::string file = where.substr(0, colon);
    const std::string range = where.substr(colon + 1);
    const size_t dash = range.find('-');
    ASSERT_NE(dash, std::string::npos) << "a `fw` citation names a line range: " << line;
    const int firstLine = std::atoi(range.substr(0, dash).c_str());
    const int lastLine = std::atoi(range.substr(dash + 1).c_str());
    EXPECT_GT(firstLine, 0) << line;
    EXPECT_GE(lastLine, firstLine) << line;
    EXPECT_FALSE(function.empty()) << line;

    if (!haveMeshCore) continue;
    // The source is on disk after a build, so the citation is checked against it: the file is
    // there, it is long enough for the lines claimed, and the function the citation names is
    // **defined at or above** the first of them - a citation names a range inside a function, so
    // the name itself is usually a few lines above it. That is what catches a function upstream
    // renamed or moved, which is the mistake a bump makes. CI's native job has no MeshCore (it
    // installs the host dependencies alone), which is why this half is conditional and the form
    // above is not.
    const fs::path source = root / ".pio" / "libdeps" / "heltec_v3" / "MeshCore" / file;
    ASSERT_TRUE(fs::is_regular_file(source)) << name << " cites " << file << ", which the pinned MeshCore has not got";
    const std::string signature = function + "(";
    std::ifstream in(source);
    std::string sourceLine;
    int n = 0;
    int definedAt = 0;
    while (std::getline(in, sourceLine)) {
      n++;
      if (n <= firstLine && sourceLine.find(signature) != std::string::npos) definedAt = n;
    }
    EXPECT_GE(n, lastLine) << name << " cites " << where << ", and that file has " << n << " lines";
    EXPECT_GT(definedAt, 0) << name << " cites " << where << " for " << function
                            << ", and nothing at or above line " << firstLine << " of the pinned source defines it";
  }
  EXPECT_GE(citations, 30) << "the manifest is shorter than the answers this fake gives";

  // And the body: every `// answer: <name>` in the code is declared, and every declared answer
  // is produced somewhere in the code. A citation for an answer nobody gives is as wrong as an
  // answer nobody cited.
  std::set<std::string> produced;
  size_t at = to;
  while ((at = text.find("// answer: ", at)) != std::string::npos) {
    at += 11;
    size_t end = at;
    while (end < text.size() && text[end] != ' ' && text[end] != '\n' && text[end] != '\r') end++;
    produced.insert(text.substr(at, end - at));
  }
  for (const std::string& name : produced) {
    EXPECT_TRUE(declared.count(name) > 0) << "FakeMesh.h gives the answer '" << name << "' and the manifest has no citation for it";
  }
  for (const std::string& name : declared) {
    EXPECT_TRUE(produced.count(name) > 0) << "the manifest cites '" << name << "' and no answer of the fake is marked with it";
  }
}

// The login bytes the fake builds are the bytes `login-success.hex` carries, inverted through the
// companion's own composition (the table in test/test_reply_codec): if the two ever part, one of
// the two readings of handleLoginReq is wrong.
TEST(Citations, TheFakesLoginReplyIsTheFixturesBytes) {
  const auto fixture = fake::body("login-success");  // is_admin(1), prefix(6), ts(4), acl(1), level(1)
  ASSERT_GE(fixture.size(), 13u);

  fake::FakePlatform platform;
  fake::FakeMesh mesh(platform);
  platform.fakeClock().setFromNetwork(kNow);
  mesh.setKey(repeater());
  mesh.setSelfKey(self());
  mesh.setAdminPassword("adm1n-pass");
  ASSERT_TRUE(mesh.beginJob(repeater().c_str(), nullptr, 0, 0));
  uint32_t tag = 0;
  ASSERT_NE(mesh.sendLogin("adm1n-pass", tag), mm::SendResult::Failed);
  ASSERT_TRUE(mesh.awaitReply(tag, 16000, nullptr));

  const mm::MeshReply& reply = mesh.reply();
  ASSERT_GE(reply.len, 9);
  EXPECT_EQ(reply.data[0], 0x00) << "RESP_SERVER_LOGIN_OK";
  EXPECT_EQ(reply.data[1], 0x00) << "the legacy keep-alive field";
  EXPECT_EQ(reply.data[2], fixture[0]) << "is_admin, which the companion puts in byte 1 of its frame";
  EXPECT_EQ(reply.data[3], fixture[11]) << "the ACL permission byte, byte 12 of the companion's frame";
  EXPECT_EQ(reply.data[8], fixture[12]) << "FIRMWARE_VER_LEVEL, byte 13 of the companion's frame";

  mm::LoginReply login;
  ASSERT_TRUE(mm::parseLoginReply(reply.data, reply.len, login));
  EXPECT_STREQ(mm::permissionName(login.role()), "admin");
  EXPECT_TRUE(login.hasFirmwareLevel);
  EXPECT_EQ(login.firmwareLevel, 2);
}

// ---------------------------------------------------------------------------------------------
// The four reads

// A guest-class read asks for the owner-info reply too since meshmaster.dk's task p4.30-181:
// `handleRequest` checks no permission at all for `REQ_TYPE_GET_OWNER_INFO`, and the node name
// and the owner info are wanted for every repeater a person can see - somebody else's above all,
// which is exactly the repeater a guest-door pair reads.
TEST_F(RunnerTest, AStatusReadAtGuestAsksForTheOwnerInfoToo) {
  mesh.setGuestPassword("gu3st-pass");
  const std::string body = run(fake::Job(12345, "status")
                                   .atClass("guest")
                                   .leasedUntil(kLease)
                                   .withGuestPassword("gu3st-pass"));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(transactionsOf(body), 3) << "the login, the status request and the owner-info request (EXIT-NODES §7)";
  EXPECT_EQ(mesh.logins(), 1);
  EXPECT_EQ(mesh.requestsOf(mm::kReqTypeGetStatus), 1);
  EXPECT_EQ(mesh.requestsOf(mm::kReqTypeGetOwnerInfo), 1) << "at every class since task p4.30-181";

  // The envelope and the data, against the shapes ContractsJson writes. The envelope's fixture is
  // `JobResultReportWithClock.json` since meshmaster.dk's task p4.37-210: this job made a login
  // of its own, so it carries the two clock members, and that file is `JobResultReport.json`'s
  // members plus those two, in the record's order.
  EXPECT_TRUE(fake::followsShapeOf(body, fake::withTheLastMembers(fake::contract("JobResultReportWithClock"))));
  const std::string data = dataOf(body);
  EXPECT_TRUE(fake::followsShapeOf(data, fake::contract("StatusResult")));
  // The values are status-response.hex's, which test/test_reply_codec asserts for the same bytes.
  EXPECT_NE(data.find("\"batteryMv\":4012"), std::string::npos) << data;
  EXPECT_NE(data.find("\"uptimeS\":864000"), std::string::npos) << data;
  EXPECT_NE(data.find("\"lastSnr\":6.25"), std::string::npos) << data;
  // And the owner-info reply's three lines, from binary-response-owner-info.hex.
  EXPECT_NE(data.find("\"firmware\":\"v1.17.1\""), std::string::npos) << data;
  EXPECT_NE(data.find("\"nodeName\":\"Grenaa Chimney #1\""), std::string::npos) << data;
  EXPECT_NE(data.find("\"ownerInfo\":\"TwinOak\""), std::string::npos) << data;
  EXPECT_EQ(memberOf(body, "pathUsed"), "[\"a1\",\"7f\"]") << "the path the claim carried, reported back";
  EXPECT_EQ(memberOf(body, "hops"), "2");
}

TEST_F(RunnerTest, AStatusReadAtAclAlsoFetchesTheOwnerInfo) {
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body =
      run(fake::Job(12345, "status").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(transactionsOf(body), 3) << "the login, the status request and the owner-info request (§7)";
  EXPECT_EQ(mesh.requestsOf(mm::kReqTypeGetOwnerInfo), 1);
  EXPECT_NE(dataOf(body).find("\"firmware\":\"v1.17.1\""), std::string::npos) << dataOf(body);
  // A blank login against an entry at read-only is answered read-only, and that is enough for
  // class acl: no restore, because the session is not admin.
  EXPECT_EQ(mesh.timesSent("setperm " + self() + " 1"), 0);
}

TEST_F(RunnerTest, AStatusReadTheClaimSaysNeedsNoOwnerInfoSpendsNothingOnIt) {
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body = run(fake::Job(12345, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withPayload("{\"version\":false}"));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(transactionsOf(body), 2);
  EXPECT_EQ(mesh.requestsOf(mm::kReqTypeGetOwnerInfo), 0);
  const std::string data = dataOf(body);
  EXPECT_EQ(data.find("\"firmware\""), std::string::npos) << data;
  EXPECT_EQ(data.find("\"nodeName\""), std::string::npos) << data;
  EXPECT_EQ(data.find("\"ownerInfo\""), std::string::npos) << data;
}

// And the same at guest: the payload is the whole of the claim's say, at every class.
TEST_F(RunnerTest, AGuestStatusReadTheClaimSaysNeedsNoOwnerInfoDoesNotAsk) {
  mesh.setGuestPassword("gu3st-pass");
  const std::string body = run(fake::Job(12345, "status")
                                   .atClass("guest")
                                   .leasedUntil(kLease)
                                   .withGuestPassword("gu3st-pass")
                                   .withPayload("{\"version\":false}"));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(transactionsOf(body), 2);
  EXPECT_EQ(mesh.requestsOf(mm::kReqTypeGetOwnerInfo), 0);
  EXPECT_EQ(dataOf(body).find("\"ownerInfo\""), std::string::npos) << dataOf(body);
}

// **Not below level 2.** `REQ_TYPE_GET_OWNER_INFO` is commented `FIRMWARE_VER_LEVEL >= 2`, and a
// repeater that does not know a request type answers it with silence - so asking an older one
// buys a timeout and nothing else. The level the login reply carried is what says so, and the
// log says why, which is the difference between a request that was skipped and one that failed.
TEST_F(RunnerTest, ARepeaterWhoseLoginSaidFirmwareLevelOneIsNotAskedForTheOwnerInfo) {
  mesh.setFirmwareVerLevel(1);
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body =
      run(fake::Job(12345, "status").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(transactionsOf(body), 2) << "the login and the status request; the owner info was never asked for";
  EXPECT_EQ(mesh.requestsOf(mm::kReqTypeGetOwnerInfo), 0);
  const std::string data = dataOf(body);
  EXPECT_EQ(data.find("\"firmware\""), std::string::npos) << data;
  EXPECT_EQ(data.find("\"nodeName\""), std::string::npos) << data;
  EXPECT_EQ(data.find("\"ownerInfo\""), std::string::npos) << data;
  EXPECT_NE(memberOf(body, "log").find("owner info not asked for: the login said firmware level 1"),
            std::string::npos)
      << memberOf(body, "log");
}

// An owner info of two lines - `set owner.info a|b`, which the firmware stores with a newline -
// reaches the server as one value with its newline kept and escaped. And an empty one is `""`
// and not left out: *the owner has written nothing* is not *nobody has asked*.
TEST_F(RunnerTest, TheOwnerInfosOwnNewlinesTravelAndAnEmptyOneIsStillAValue) {
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.setOwnerInfoReply("v1.18.0\nGrenaa Chimney #1\nTwinOak\nthomas@twinoak.dk");
  const std::string twoLines =
      run(fake::Job(12345, "status").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));
  EXPECT_EQ(outcomeOf(twoLines), "ok");
  EXPECT_NE(dataOf(twoLines).find("\"ownerInfo\":\"TwinOak\\nthomas@twinoak.dk\""), std::string::npos)
      << dataOf(twoLines);

  mesh.setOwnerInfoReply("v1.18.0\nGrenaa Chimney #1\n");
  const std::string empty =
      run(fake::Job(12346, "status").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));
  EXPECT_EQ(outcomeOf(empty), "ok");
  EXPECT_NE(dataOf(empty).find("\"nodeName\":\"Grenaa Chimney #1\",\"ownerInfo\":\"\"}"), std::string::npos)
      << dataOf(empty);

  mesh.setOwnerInfoReply("v1.18.0");
  const std::string versionOnly =
      run(fake::Job(12347, "status").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));
  EXPECT_EQ(outcomeOf(versionOnly), "ok");
  EXPECT_NE(dataOf(versionOnly).find("\"firmware\":\"v1.18.0\"}"), std::string::npos) << dataOf(versionOnly);
  EXPECT_EQ(dataOf(versionOnly).find("\"nodeName\""), std::string::npos) << dataOf(versionOnly);
}

// A value longer than the firmware's own field is kept, cut, and the job's log says it was.
//
// **No stock repeater can send one.** `node_name[32]` and `owner_info[120]` bound the reply at
// 8 + 31 + 1 + 119 = 159 bytes and `Mesh::createDatagram` refuses a plaintext past 167, so the
// two cannot even be over-long at once - which is why the two cases are two reads here. A
// firmware with wider fields is what this guards against, and neither its name nor its note is
// dropped for being long: it arrives cut, and the log says so rather than the server guessing.
TEST_F(RunnerTest, ACutNameOrOwnerInfoSaysSoInTheLog) {
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.setOwnerInfoReply("v1.18.0\n" + std::string(mm::kMaxNodeNameLen + 3, 'n') + "\nTwinOak");
  const std::string name =
      run(fake::Job(12345, "status").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(name), "ok");
  EXPECT_NE(dataOf(name).find("\"nodeName\":\"" + std::string(mm::kMaxNodeNameLen, 'n') + "\",\"ownerInfo\":\"TwinOak\""),
            std::string::npos)
      << dataOf(name);
  EXPECT_NE(memberOf(name, "log").find("the node name was longer than the 31 characters"), std::string::npos)
      << memberOf(name, "log");

  mesh.setOwnerInfoReply("v1.18.0\nGrenaa\n" + std::string(mm::kMaxOwnerInfoLen + 5, 'o'));
  const std::string info =
      run(fake::Job(12346, "status").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(info), "ok");
  EXPECT_NE(dataOf(info).find("\"ownerInfo\":\"" + std::string(mm::kMaxOwnerInfoLen, 'o') + "\""), std::string::npos)
      << dataOf(info);
  EXPECT_NE(memberOf(info, "log").find("the owner info was longer than the 119 characters"), std::string::npos)
      << memberOf(info, "log");
}

// **The mail of 2 December, through a whole status job** (task p1.23-75). An observer build's
// version is 26 characters and this library kept 24 of them, so the server was told one firmware
// in two spellings and opened *Firmware changed* four times in twenty days. The version reaches
// the result whole now - it is kept at the width the nightly `ver` reply already has - and a line
// longer than even that is kept cut with the job's log saying so, in the words the node name's
// and the owner info's cuts use.
//
// **No stock repeater can send a cut one.** The reply is `FIRMWARE_VERSION\nnode_name\nowner_info`
// and `Mesh::createDatagram` refuses a plaintext past 167 bytes, so a version line of 65 leaves
// the two other fields almost no room - which is why the long case here carries a short name and
// a short owner info. A firmware whose version line is wider than this library's field is what
// the log line guards against.
TEST_F(RunnerTest, TheObserverBuildsVersionTravelsWholeAndALongerOneSaysSoInTheLog) {
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.setOwnerInfoReply("v1.17.1.2-observer-8998409\nSkyMesh Tinghoej MQTT\nSkyMeshMaster");
  const std::string whole =
      run(fake::Job(12345, "status").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(whole), "ok");
  EXPECT_NE(dataOf(whole).find("\"firmware\":\"v1.17.1.2-observer-8998409\""), std::string::npos) << dataOf(whole);
  EXPECT_EQ(memberOf(whole, "log").find("the firmware version was longer"), std::string::npos)
      << memberOf(whole, "log");

  mesh.setOwnerInfoReply(std::string(mm::kMaxFirmwareVersionLen + 1, 'v') + "\nGrenaa\nTwinOak");
  const std::string cut =
      run(fake::Job(12346, "status").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(cut), "ok");
  EXPECT_NE(dataOf(cut).find("\"firmware\":\"" + std::string(mm::kMaxFirmwareVersionLen, 'v') + "\""),
            std::string::npos)
      << dataOf(cut);
  EXPECT_NE(memberOf(cut, "log").find("the firmware version was longer than the 64 characters"), std::string::npos)
      << memberOf(cut, "log");
  EXPECT_NE(dataOf(cut).find("\"nodeName\":\"Grenaa\",\"ownerInfo\":\"TwinOak\""), std::string::npos) << dataOf(cut);
}

// A job the mesh answers **without the air** (tasks p1.10-40 and 41) follows the same rule: the
// claim's payload decides, the request is made through the door, and it costs the airtime budget
// nothing - which is the point of the door and not an exception to this rule.
TEST_F(RunnerTest, ALocalJobAsksForTheOwnerInfoOnTheSameRuleAndSpendsNoAirtime) {
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.setLocalDoorKey(repeater());
  const std::string body =
      run(fake::Job(12345, "status").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(transactionsOf(body), 0) << "none of it was on the air";
  EXPECT_EQ(mesh.requestsOf(mm::kReqTypeGetOwnerInfo), 1);
  const std::string data = dataOf(body);
  EXPECT_NE(data.find("\"nodeName\":\"Grenaa Chimney #1\""), std::string::npos) << data;
  EXPECT_NE(data.find("\"ownerInfo\":\"TwinOak\""), std::string::npos) << data;

  // And the claim still has the last word on a local job as on one on the air.
  mesh.forgetSends();
  const std::string quiet = run(fake::Job(12346, "status")
                                    .atClass("acl")
                                    .leasedUntil(kLease)
                                    .withAclLevel(mm::kPermReadOnly)
                                    .withPayload("{\"version\":false}"));
  EXPECT_EQ(outcomeOf(quiet), "ok");
  EXPECT_EQ(mesh.requestsOf(mm::kReqTypeGetOwnerInfo), 0);
}

TEST_F(RunnerTest, ATelemetryReadDecodesTheChannelsTheRepeaterSent) {
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body =
      run(fake::Job(12346, "telemetry").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(transactionsOf(body), 2);
  const std::string data = dataOf(body);
  EXPECT_TRUE(fake::followsShapeOf(data, fake::contract("TelemetryResult")));
  // telemetry-response.hex's four channels, in the firmware's own order.
  EXPECT_NE(data.find("\"type\":\"voltage\""), std::string::npos) << data;
  EXPECT_NE(data.find("\"type\":\"humidity\""), std::string::npos) << data;
  EXPECT_NE(data.find("\"type\":\"pressure\""), std::string::npos) << data;
  EXPECT_NE(data.find("\"type\":\"temperature\""), std::string::npos) << data;
}

TEST_F(RunnerTest, NeighboursAtGuestPagesByNine) {
  mesh.setGuestPassword("gu3st-pass");
  mesh.setNeighbours(neighbourList(12));

  const std::string body = run(fake::Job(12347, "neighbours")
                                   .atClass("guest")
                                   .leasedUntil(kLease)
                                   .withGuestPassword("gu3st-pass"));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(mesh.requestsOf(mm::kReqTypeGetNeighbours), 2) << "nine a page, so twelve is two pages (§7)";
  EXPECT_EQ(transactionsOf(body), 3) << "the login and two pages";
  const std::string data = dataOf(body);
  EXPECT_TRUE(fake::followsShapeOf(data, fake::contract("NeighboursResultTotal")));
  EXPECT_EQ(prefixesOf(data).size(), 12u);
  EXPECT_EQ(totalOf(data), 12) << "a whole list: as many entries as the repeater said it has";
}

// ------------------------------------------------------------- a listing says how many there were
//
// **The result carries the repeater's own count** (task p1.15-56). A list is read nine to a
// page, and a page that goes unanswered after an earlier one came back ends the reading rather
// than the job: the server gets what was heard rather than nothing at all. Until now it got
// nothing to tell that from a whole list, so it took the nine for all there were, counted the
// other eight as gone and found them again as new at the next listing. `total` is the figure
// every page of the reply carries, as the last page that was read gave it; meshmaster.dk's task
// 239 is what reads it. The pages asked for, the tries, the order, the log's lines and the
// outcome of every case are what they were.

TEST_F(RunnerTest, AWholeListIsAsManyEntriesAsTheRepeatersOwnCount) {
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.setNeighbours(neighbourList(17));
  const std::string body =
      run(fake::Job(25601, "neighbours").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(mesh.requestsOf(mm::kReqTypeGetNeighbours), 2) << "nine a page: seventeen is two";
  const std::string data = dataOf(body);
  EXPECT_EQ(prefixesOf(data).size(), 17u);
  EXPECT_EQ(totalOf(data), 17);
  EXPECT_EQ(logOf(body).find("the list stops at"), std::string::npos) << "nothing stopped: " << body;
}

TEST_F(RunnerTest, AListThatStopsAtAPageSaysHowManyThereWereAndItsLogIsWhatItWas) {
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.setNeighbours(neighbourList(17));
  mesh.silenceTheNeighboursPageFrom(2);
  const std::string body =
      run(fake::Job(25602, "neighbours").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(body), "ok") << "a page that never came back after one did is still a reading";
  EXPECT_EQ(failedAtOf(body), "") << "the job did not fail";
  const std::string data = dataOf(body);
  EXPECT_EQ(prefixesOf(data).size(), 9u);
  EXPECT_EQ(totalOf(data), 17) << "nine of seventeen, and the result says so: " << data;
  // The log's two lines are the ones it wrote before this task, word for word.
  EXPECT_NE(logOf(body).find("the list stops at 9 of 17"), std::string::npos) << body;
  EXPECT_NE(logOf(body).find("9 of the repeater's 17 neighbour(s) reported"), std::string::npos) << body;
}

TEST_F(RunnerTest, APageThatDoesNotParseAfterOneThatDidStopsTheListAndKeepsTheCount) {
  // A reply with fewer than the four bytes of `total(i16)`, `returned(i16)`, which is the only
  // neighbours page `parseNeighboursPage` refuses. The repeater's padding is what makes a reply
  // that short impossible on the air, so it goes off for this one (FakeMesh's own note).
  mesh.setPadding(false);
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.setNeighbours(neighbourList(17));
  mesh.truncateTheNeighboursPage(2);
  const std::string body =
      run(fake::Job(25603, "neighbours").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(body), "ok");
  const std::string data = dataOf(body);
  EXPECT_EQ(prefixesOf(data).size(), 9u);
  EXPECT_EQ(totalOf(data), 17) << data;
  EXPECT_NE(logOf(body).find("a neighbours page did not parse"), std::string::npos) << body;
}

TEST_F(RunnerTest, AListCutAtTheCapSaysTheRepeatersWholeCount) {
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.setNeighbours(neighbourList(60));
  const std::string body =
      run(fake::Job(25604, "neighbours").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(mesh.requestsOf(mm::kReqTypeGetNeighbours), 6) << "six pages of nine is kMaxNeighbours";
  const std::string data = dataOf(body);
  EXPECT_EQ(prefixesOf(data).size(), static_cast<std::size_t>(mm::kMaxNeighbours));
  EXPECT_EQ(totalOf(data), 60) << "fifty-four of sixty, and the result says which: " << data;
  EXPECT_NE(logOf(body).find("54 of the repeater's 60 neighbour(s) reported"), std::string::npos) << body;
}

TEST_F(RunnerTest, ARepeaterWithNoNeighboursIsAnEmptyListAndACountOfNought) {
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.setNeighbours({});
  const std::string body =
      run(fake::Job(25605, "neighbours").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(dataOf(body), "{\"neighbours\":[],\"total\":0}") << body;
}

TEST_F(RunnerTest, TheCountIsTheOneTheLastPageReadGave) {
  // A neighbour heard between the two pages: the repeater says seventeen on the first page and
  // eighteen on every page after it, and the newer figure is the one the result carries.
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.setNeighbours(neighbourList(17));
  mesh.sayTheNeighbourTotalFromPage(2, 18);
  const std::string body =
      run(fake::Job(25606, "neighbours").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(body), "ok");
  const std::string data = dataOf(body);
  EXPECT_EQ(prefixesOf(data).size(), 17u);
  EXPECT_EQ(totalOf(data), 18) << data;
}

TEST_F(RunnerTest, AFirstPageThatNeverComesBackIsTheJobItAlwaysWasAndCarriesNoResult) {
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.setNeighbours(neighbourList(17));
  mesh.silenceTheNeighboursPageFrom(1);
  const std::string body =
      run(fake::Job(25607, "neighbours").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(body), "unreachable") << body;
  EXPECT_EQ(failedAtOf(body), "request") << body;
  EXPECT_EQ(dataOf(body), "") << "nothing was heard, so there is no reading to report: " << body;
  EXPECT_EQ(mesh.requestsOf(mm::kReqTypeGetNeighbours), 3) << "the three tries every request has (task p1.38-105)";
  EXPECT_EQ(logOf(body).find("the list stops at"), std::string::npos) << body;
}

TEST_F(RunnerTest, ATraceReportsTheRoundTripAndThisBoardsOwnHopLast) {
  const std::string body = run(fake::Job(12348, "trace").atClass("none").leasedUntil(kLease));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(transactionsOf(body), 1) << "a trace asks nobody for a session (§7)";
  EXPECT_EQ(mesh.logins(), 0);
  const std::string data = dataOf(body);
  EXPECT_TRUE(fake::followsShapeOf(data, fake::contract("TraceResult")));
  // Out along a1, 7f, the repeater's own first byte, and back: five hops, and this board's own
  // hash appended with the SNR it measured coming home.
  int hops = 0;
  size_t at = 0;
  while ((at = data.find("\"prefix\":", at)) != std::string::npos) {
    hops++;
    at += 9;
  }
  EXPECT_EQ(hops, 6);
  EXPECT_NE(data.find("\"prefix\":\"a1\""), std::string::npos) << data;
  EXPECT_NE(data.find("\"prefix\":\"7f\""), std::string::npos) << data;
}

// The one width the library chooses for itself (task p1.10-39): a direct neighbour has no learned
// hop to take a width from, and until now `runTrace` filled in one byte - which is how job 20005
// of 5 November 2026 reported an `86` that any of three repeaters within earshot could have sent.
// The width is the board's own, which the mesh answers with (IMesh::floodPathHashSize).
TEST_F(RunnerTest, ATraceToADirectNeighbourGoesAtTheBoardsWidth) {
  const std::string body = run(fake::Job(12352, "trace").atClass("none").leasedUntil(kLease).asDirectNeighbour());

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(transactionsOf(body), 1) << "a trace asks nobody for a session (§7)";
  const std::string data = dataOf(body);
  EXPECT_TRUE(fake::followsShapeOf(data, fake::contract("TraceResult")));
  // The round trip of a direct neighbour is one hash out - the repeater's own, computed from its
  // key - and this board's own appended on the way home. Two bytes each: four hex digits, not two.
  const std::vector<std::string> hops = prefixesOf(data);
  ASSERT_EQ(hops.size(), 2u) << data;
  EXPECT_EQ(hops[0], repeater().substr(0, 4)) << data;
  EXPECT_EQ(hops[1], self().substr(0, 4)) << data;
}

// And that width is the **mesh's** answer, not a number in the library: a mesh that floods wider
// traces wider, which is what the method is for.
TEST_F(RunnerTest, TheWidthOfADirectNeighboursTraceIsTheMeshsOwnAnswer) {
  mesh.setFloodPathHashSize(4);
  const std::string body = run(fake::Job(12353, "trace").atClass("none").leasedUntil(kLease).asDirectNeighbour());

  EXPECT_EQ(outcomeOf(body), "ok");
  const std::vector<std::string> hops = prefixesOf(dataOf(body));
  ASSERT_EQ(hops.size(), 2u) << body;
  EXPECT_EQ(hops[0], repeater().substr(0, 8)) << body;
  EXPECT_EQ(hops[1], self().substr(0, 8)) << body;
}

// A path the claim carried keeps its own width, as it always did: the library never widens one,
// because the extra byte of a narrow hop belongs to no node.
TEST_F(RunnerTest, ATraceAlongAClaimedPathKeepsThatPathsWidth) {
  const std::vector<std::string> one =
      prefixesOf(dataOf(run(fake::Job(12354, "trace").atClass("none").leasedUntil(kLease).alongPath({"a1", "7f"}))));
  ASSERT_EQ(one.size(), 6u);
  for (const std::string& hop : one) EXPECT_EQ(hop.size(), 2u) << hop;
  EXPECT_EQ(one[0], "a1");
  EXPECT_EQ(one[2], repeater().substr(0, 2));
  EXPECT_EQ(one[5], self().substr(0, 2));

  const std::vector<std::string> two = prefixesOf(
      dataOf(run(fake::Job(12355, "trace").atClass("none").leasedUntil(kLease).alongPath({"a1b2", "7f80"}))));
  ASSERT_EQ(two.size(), 6u);
  for (const std::string& hop : two) EXPECT_EQ(hop.size(), 4u) << hop;
  EXPECT_EQ(two[0], "a1b2");
  EXPECT_EQ(two[2], repeater().substr(0, 4));
  EXPECT_EQ(two[5], self().substr(0, 4));
}

TEST_F(RunnerTest, ATraceAlongThreeByteHashesIsUnsupportedAtNoTransaction) {
  const std::string body = run(
      fake::Job(12349, "trace").atClass("none").leasedUntil(kLease).alongPath({"a1b2c3", "d4e5f6"}));

  EXPECT_EQ(outcomeOf(body), "unsupported") << "a trace packet states its hash size as an exponent: no three";
  EXPECT_EQ(transactionsOf(body), 0);
  EXPECT_EQ(mesh.sendCount(), 0);
  EXPECT_NE(logOf(body).find("1, 2, 4 or 8"), std::string::npos) << body;
}

// ---------------------------------------------------------------------------------------------
// discover, and the guest door of pile 1.4

TEST_F(RunnerTest, DiscoverAtGuestWithThePasswordLearnsThePathFromTheLoginsReply) {
  mesh.setGuestPassword("gu3st-pass");
  mesh.setReturnPath({0x11, 0x22, 0x33, 0x44}, 2);  // two hops of two-byte hashes
  const std::string body = run(fake::Job(12350, "discover")
                                   .atClass("guest")
                                   .leasedUntil(kLease)
                                   .withGuestPassword("gu3st-pass")
                                   .withNoPath());

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(transactionsOf(body), 1) << "the flooded login and nothing else (§7)";
  EXPECT_EQ(mesh.logins(), 1);
  const std::string data = dataOf(body);
  EXPECT_TRUE(fake::followsShapeOf(data, fake::contract("DiscoverResult")));
  EXPECT_NE(data.find("\"hops\":[\"1122\",\"3344\"]"), std::string::npos) << data;
  EXPECT_NE(data.find("\"source\":\"login\""), std::string::npos) << data;
  EXPECT_NE(data.find("\"loggedInAs\":\"guest\""), std::string::npos) << data;
}

TEST_F(RunnerTest, DiscoverAtGuestWithNoPasswordIsTheBlankLoginOfTheEmptyDoor) {
  // A repeater whose owner never set a guest password answers the blank login *at guest*, and
  // the door's pairing step runs on it (task p1.4-14; EXIT-NODES §7's guest row).
  mesh.setGuestPassword("");
  mesh.setReturnPath({0x11, 0x22}, 2);
  const std::string body =
      run(fake::Job(12351, "discover").atClass("guest").leasedUntil(kLease).withNoPath());

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(mesh.logins(), 1);
  EXPECT_NE(dataOf(body).find("\"loggedInAs\":\"guest\""), std::string::npos) << dataOf(body);
  EXPECT_EQ(mesh.levelOf(self()), mm::kPermGuest) << "the blank login wrote a guest entry for our key";
}

TEST_F(RunnerTest, DiscoverAtGuestWithNoPasswordOnARepeaterThatHasOneIsTheSilenceItIsMeantToBe) {
  mesh.setGuestPassword("something-else");
  const std::string body =
      run(fake::Job(12352, "discover").atClass("guest").leasedUntil(kLease).withNoPath());

  EXPECT_EQ(outcomeOf(body), "unreachable") << "silence, by design on both sides (EXIT-NODES §4.1 step 2)";
  // A discover with no path held is one flooded login and then the path-discovery request, tried
  // once and last - §7's "1, at worst 3", of which the direct login is the one a known path buys.
  EXPECT_EQ(mesh.logins(), 1);
  EXPECT_EQ(transactionsOf(body), 2);
  ASSERT_EQ(mesh.sendCount(), 2);
  EXPECT_EQ(mesh.sends()[1].kindName(), std::string("discovery")) << "the last resort, once";
  EXPECT_NE(logOf(body).find("the last resort"), std::string::npos) << body;
}


// ---------------------------------------------------------------------------------------------
// route.flood (task p1.29-86; meshmaster.dk's task p4.58-282, the same contract text)
//
// One flooded login and nothing else on the air. What these hold is each clause of that: how many
// packets went out and of what kind, that the claim's path is ignored, that the result is a
// discover's, that nothing is kept and that nothing is counted. The **scope** is held in
// test/test_flood_scope, where the arithmetic a scope is made of lives.

TEST_F(RunnerTest, ARouteFloodIsOneFloodedLoginAndReportsTheRouteItsReplyCameBackBy) {
  mesh.setGuestPassword("gu3st-pass");
  mesh.setReturnPath({0x86, 0x23, 0x86, 0x26}, 2);  // the two hops of 9 December, two bytes each
  const std::string body = run(fake::Job(12700, "route.flood")
                                   .atClass("guest")
                                   .leasedUntil(kLease)
                                   .withGuestPassword("gu3st-pass")
                                   .withNoPath());

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(framesOf(mesh), "login") << "one packet, and it is the login: " << logOf(body);
  EXPECT_EQ(mesh.logins(), 1);
  EXPECT_EQ(mesh.requests(), 0) << "no path-discovery request and no read";
  EXPECT_EQ(mesh.waysBackCount(), 0) << "a flooded login is preceded by nothing";
  EXPECT_EQ(transactionsOf(body), 1) << "the login, and nothing to pay for after it";
  ASSERT_EQ(mesh.sendCount(), 1);
  EXPECT_FALSE(mesh.sends()[0].direct) << "it floods, whatever anybody holds";

  const std::string data = dataOf(body);
  EXPECT_TRUE(fake::followsShapeOf(data, fake::contract("DiscoverResult"))) << data;
  EXPECT_NE(data.find("\"hops\":[\"8623\",\"8626\"]"), std::string::npos) << data;
  EXPECT_NE(data.find("\"source\":\"login\""), std::string::npos) << data;
  EXPECT_NE(data.find("\"loggedInAs\":\"guest\""), std::string::npos) << data;
  EXPECT_NE(logOf(body).find("flooded login, for the route its reply comes back along"), std::string::npos) << body;
}

TEST_F(RunnerTest, ARouteFloodNobodyAnsweredIsOneLoginAndUnreachableAndNothingFollowsIt) {
  mesh.setGuestPassword("something-else");  // the blank login is the silence it is meant to be
  const std::string body = run(fake::Job(12701, "route.flood").atClass("guest").leasedUntil(kLease).withNoPath());

  EXPECT_EQ(outcomeOf(body), "unreachable");
  EXPECT_EQ(failedAtOf(body), "login");
  EXPECT_EQ(framesOf(mesh), "login") << "one login and no second try of any shape: " << logOf(body);
  EXPECT_EQ(mesh.logins(), 1);
  EXPECT_EQ(mesh.requests(), 0) << "the path-discovery request is a discover's last resort, not this job's";
  EXPECT_EQ(transactionsOf(body), 1);
  EXPECT_EQ(dataOf(body), "{}") << "a result with no route is a discover's empty one";
  EXPECT_EQ(logOf(body).find("the last resort"), std::string::npos) << body;
}

// `flood.unscoped never` is the day unscoped floods stop being forwarded at all, and it has
// nothing to say here either way: there is no second flood for it to unscope, so the same one
// packet goes out and the job ends the same.
TEST_F(RunnerTest, UnderFloodUnscopedNeverARouteFloodIsStillTheSameOnePacket) {
  runner.setFloodRetry(mm::UnscopedRetry::Never);
  mesh.setGuestPassword("something-else");
  const std::string body = run(fake::Job(12712, "route.flood").atClass("guest").leasedUntil(kLease).withNoPath());

  EXPECT_EQ(outcomeOf(body), "unreachable");
  EXPECT_EQ(framesOf(mesh), "login") << logOf(body);
  EXPECT_EQ(mesh.logins(), 1);
  EXPECT_EQ(transactionsOf(body), 1);
}

TEST_F(RunnerTest, ARouteFloodWhoseClaimCarriedAPathFloodsAllTheSameAndTheLogSaysThePathWasIgnored) {
  mesh.setGuestPassword("gu3st-pass");
  mesh.setReturnPath({0x11, 0x22}, 2);
  const std::string body = run(fake::Job(12702, "route.flood")
                                   .atClass("guest")
                                   .leasedUntil(kLease)
                                   .withGuestPassword("gu3st-pass")
                                   .alongPath({"ef15", "f77b"}));

  EXPECT_EQ(outcomeOf(body), "ok");
  ASSERT_EQ(mesh.sendCount(), 1);
  EXPECT_FALSE(mesh.sends()[0].direct) << "the claim's path is not used: a login along it answers another question";
  EXPECT_EQ(framesOf(mesh), "login") << "and no way back, because there are no hops to tell one along";
  EXPECT_NE(logOf(body).find("the claim carried a path and it is ignored"), std::string::npos) << body;
  EXPECT_NE(dataOf(body).find("\"hops\":[\"1122\"]"), std::string::npos) << dataOf(body);
}

TEST_F(RunnerTest, ASessionHeldForTheRepeaterIsGoneAfterARouteFloodAndTheNextJobLogsInAgain) {
  // A read opens a session; the route.flood that follows drops it - the one it was handed and the
  // one its own login opened - so the job after it logs in afresh along its claim's path, with
  // the way back told before that login.
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string read = run(fake::Job(12703, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .alongPath({"ef15", "f77b"}));
  ASSERT_EQ(outcomeOf(read), "ok");
  EXPECT_NE(sessionsReport().find("1 live of"), std::string::npos) << "the read left a session: " << sessionsReport();

  mesh.forgetSends();
  mesh.setReturnPath({0x11, 0x22}, 2);
  const std::string flood = run(fake::Job(12704, "route.flood")
                                    .atClass("acl")
                                    .leasedUntil(kLease)
                                    .withAclLevel(mm::kPermReadOnly)
                                    .withNoPath());
  EXPECT_EQ(outcomeOf(flood), "ok");
  EXPECT_EQ(framesOf(mesh), "login") << "it reused nothing and sent nothing else: " << logOf(flood);
  EXPECT_NE(sessionsReport().find("0 live of"), std::string::npos)
      << "and kept nothing, so nothing is left for the next job: " << sessionsReport();
  EXPECT_NE(logOf(flood).find("the session is dropped"), std::string::npos) << flood;

  mesh.forgetSends();
  const std::string next = run(fake::Job(12705, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .alongPath({"ef15", "f77b"}));
  EXPECT_EQ(outcomeOf(next), "ok");
  EXPECT_EQ(framesOf(mesh), "wayback login request request")
      << "the way back along its claim's path, then the login along it: " << logOf(next);
}

TEST_F(RunnerTest, ARouteFloodNobodyAnsweredLeavesNoSessionEither) {
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string read = run(fake::Job(12706, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .alongPath({"ef15", "f77b"}));
  ASSERT_EQ(outcomeOf(read), "ok");
  ASSERT_NE(sessionsReport().find("1 live of"), std::string::npos) << sessionsReport();

  mesh.forgetSends();
  mesh.beSilentAlways();
  const std::string body = run(fake::Job(12707, "route.flood")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withNoPath());
  EXPECT_EQ(outcomeOf(body), "unreachable");
  EXPECT_EQ(mesh.logins(), 1) << "one login, and no second try on a silence";
  EXPECT_NE(sessionsReport().find("0 live of"), std::string::npos)
      << "the session it was handed is gone whether the login was answered or not: " << sessionsReport();
}

TEST_F(RunnerTest, TheThreeFloodCountsAreTheSameBeforeAndAfterARouteFloodAnsweredOrNot) {
  // The counts say whether **this board's own** unscoped try still earns its airtime
  // (agent/FloodScope.h). A flood a survey asked for says nothing about that, so it is in none of
  // them: the handler opens no transaction, and only a transaction's end moves a count.
  mesh.setFloodScope("dk");
  mesh.setGuestPassword("gu3st-pass");
  mesh.setReturnPath({0x11, 0x22}, 2);
  const mm::FloodCounts before = runner.floodCounts();
  ASSERT_EQ(before.answeredScoped + before.answeredUnscoped + before.unanswered, 0u);

  const std::string ok = run(fake::Job(12708, "route.flood")
                                 .atClass("guest")
                                 .leasedUntil(kLease)
                                 .withGuestPassword("gu3st-pass")
                                 .withNoPath());
  EXPECT_EQ(outcomeOf(ok), "ok");
  EXPECT_EQ(runner.floodCounts().answeredScoped, 0u) << "not even an answered one";
  EXPECT_EQ(runner.floodCounts().answeredUnscoped, 0u);
  EXPECT_EQ(runner.floodCounts().unanswered, 0u);

  mesh.beSilentAlways();
  const std::string lost = run(fake::Job(12709, "route.flood")
                                   .atClass("guest")
                                   .leasedUntil(kLease)
                                   .withGuestPassword("gu3st-pass")
                                   .withNoPath());
  EXPECT_EQ(outcomeOf(lost), "unreachable");
  EXPECT_EQ(runner.floodCounts().answeredScoped, 0u);
  EXPECT_EQ(runner.floodCounts().answeredUnscoped, 0u);
  EXPECT_EQ(runner.floodCounts().unanswered, 0u) << "and not the silence either";
}

TEST_F(RunnerTest, ARouteFloodAnsweredBelowItsClassReportsTheRouteAndIsUnauthorized) {
  // The rest as a discover's (the contract): an `acl`-class login answered at guest says the ACL
  // entry this exit node's key had is gone or demoted, the route is real and is reported, and the
  // job is `unauthorized` because an admin job that followed would fail at this same login.
  mesh.setGuestPassword("");
  mesh.setReturnPath({0x11, 0x22}, 2);
  const std::string body =
      run(fake::Job(12710, "route.flood").atClass("acl").leasedUntil(kLease).withNoPath());

  EXPECT_EQ(outcomeOf(body), "unauthorized");
  EXPECT_EQ(mesh.logins(), 1);
  EXPECT_EQ(framesOf(mesh), "login") << logOf(body);
  const std::string data = dataOf(body);
  EXPECT_TRUE(fake::followsShapeOf(data, fake::contract("DiscoverResult"))) << data;
  EXPECT_NE(data.find("\"hops\":[\"1122\"]"), std::string::npos) << data;
  EXPECT_NE(data.find("\"loggedInAs\":\"guest\""), std::string::npos) << data;
}

TEST_F(RunnerTest, ARouteFloodAnsweredWithNoRouteAtAllIsOkWithNoPathInItsResult) {
  // A reply that taught no route: `ok` is what the contract calls an answered login, and
  // `DiscoverResult.Path` is nullable - so the result is the tier and no `path` object at all.
  mesh.setGuestPassword("gu3st-pass");
  mesh.setReturnPath({}, 2);  // answered, and the reply came home with no hops to teach
  const std::string body = run(fake::Job(12711, "route.flood")
                                   .atClass("guest")
                                   .leasedUntil(kLease)
                                   .withGuestPassword("gu3st-pass")
                                   .withNoPath());

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(mesh.logins(), 1);
  const std::string data = dataOf(body);
  EXPECT_TRUE(fake::followsShapeOf(data, fake::contract("DiscoverResult"))) << data;
  EXPECT_EQ(data.find("\"path\""), std::string::npos) << data;
  EXPECT_NE(data.find("\"loggedInAs\":\"guest\""), std::string::npos) << data;
  EXPECT_NE(logOf(body).find("no route came back with its reply"), std::string::npos) << body;
}

// ---------------------------------------------------------------------------------------------
// The three that carry a password, and the restore

TEST_F(RunnerTest, AnAclSetWritesTheEntryAndSendsNoRestoreOfItsOwn) {
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body = run(fake::Job(12360, "acl.set")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withPayload("{\"publicKey\":\"" + stranger() + "\",\"level\":1}"));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(transactionsOf(body), 2) << "the login and the setperm (§7)";
  EXPECT_EQ(mesh.timesSent("setperm " + stranger() + " 1"), 1);
  EXPECT_EQ(mesh.timesSent("setperm " + self() + " 1"), 0)
      << "an acl.set sends no second setperm: the command is the level (task p4.1-60)";
  EXPECT_EQ(mesh.levelOf(stranger()), mm::kPermReadOnly);
  const std::string data = dataOf(body);
  EXPECT_TRUE(fake::followsShapeOf(data, fake::contract("AclSetResult")));
  EXPECT_NE(data.find("\"confirmed\":true"), std::string::npos) << data;
}

TEST_F(RunnerTest, AnAclSetOnOurOwnKeyIsSentOnceAndKeepsNoSession) {
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body = run(fake::Job(12361, "acl.set")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withPayload("{\"publicKey\":\"" + self() + "\",\"level\":1}"));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(mesh.timesSent("setperm " + self() + " 1"), 1) << "once, and it is the restore as well";
  EXPECT_EQ(mesh.levelOf(self()), mm::kPermReadOnly);
  EXPECT_NE(logOf(body).find("the entry set is this exit node's own"), std::string::npos) << body;
  EXPECT_NE(logOf(body).find("the session is not kept, so the next job for this repeater logs in by key"),
            std::string::npos)
      << "a confirmed grant keeps no session (task p1.10-48)";
}

// ---------------------------------------------------------------------------------------------
// A line that cannot be asked twice (task p1.10-48; meshmaster.dk's p4.32-188 and p4.32-189)
//
// `setperm <own key> <level>` is the session's own level, so a repeater that ran it drops the
// retry without a word: the line is sent **once** and its silence read back with a blank login,
// whose reply carries the entry's permission byte. Four readings, and the second round.

TEST_F(RunnerTest, AGrantWhoseOkWasLostIsConfirmedByTheBlankLogin) {
  // The field case: job 4558 of meshmaster.dk's association 14 and nineteen others of 12
  // November 2026. The admin login was answered, the line ran, and its "OK" never came home.
  const std::string line = "setperm " + self() + " 1";
  mesh.loseTheNextLineReplies(line, 1);

  const std::string body = run(fake::Job(12365, "acl.set")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withPayload("{\"publicKey\":\"" + self() + "\",\"level\":1}"));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(transactionsOf(body), 3) << "the login, the line and the one blank login that checked it";
  EXPECT_EQ(mesh.timesSent(line), 1) << "sent once: the retry could not have been answered";
  EXPECT_EQ(mesh.logins(), 2);
  EXPECT_EQ(mesh.loginsWithMaterial(), 1) << "the check is a blank login: this board's own key and no secret";
  EXPECT_EQ(mesh.levelOf(self()), mm::kPermReadOnly) << "the line did run";

  const std::string data = dataOf(body);
  EXPECT_TRUE(fake::followsShapeOf(data, fake::contract("AclSetResult")));
  EXPECT_NE(data.find("\"confirmed\":true"), std::string::npos) << data;
  EXPECT_EQ(data.find("\"reply\""), std::string::npos) << "there was no reply to record: the login is the evidence";
  const std::string log = logOf(body);
  EXPECT_NE(log.find("no answer, and this line cannot be asked twice"), std::string::npos) << log;
  EXPECT_NE(log.find("the entry check (blank login): answered at read-only"), std::string::npos) << log;
  EXPECT_NE(log.find("confirmed by the login and not by an \"OK\""), std::string::npos) << log;
}

TEST_F(RunnerTest, AGrantWhoseLineNeverArrivedIsSentOnceMoreAndThenConfirmed) {
  // The other reading of a silence: the line was lost on the way out, so the entry - and with it
  // the session - is still admin, and a second line can be answered.
  const std::string line = "setperm " + self() + " 1";
  mesh.loseTheNextLines(line, 1);

  const std::string body = run(fake::Job(12366, "acl.set")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withPayload("{\"publicKey\":\"" + self() + "\",\"level\":1}"));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(transactionsOf(body), 4) << "the login, the lost line, the check and the line again";
  EXPECT_EQ(mesh.timesSent(line), 2) << "the check found the key still at admin, so the line went once more";
  EXPECT_EQ(mesh.levelOf(self()), mm::kPermReadOnly);
  const std::string data = dataOf(body);
  EXPECT_NE(data.find("\"confirmed\":true"), std::string::npos) << data;
  EXPECT_NE(data.find("\"reply\":\"OK\""), std::string::npos) << "this one was confirmed by an \"OK\"";
  const std::string log = logOf(body);
  EXPECT_NE(log.find("the entry check (blank login): answered at admin"), std::string::npos) << log;
  EXPECT_NE(log.find("the line did not arrive, and the session is admin again - sending it once more"),
            std::string::npos)
      << log;
}

TEST_F(RunnerTest, AGrantLostTwiceIsNotConfirmedAndTheSessionIsDropped) {
  class Out : public mm::TextOut {
   public:
    void write(const char* text, size_t len) override { out.append(text, len); }
    std::string out;
  };
  const std::string line = "setperm " + self() + " 1";
  mesh.loseTheNextLines(line, 2);

  const std::string body = run(fake::Job(12367, "acl.set")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withPayload("{\"publicKey\":\"" + self() + "\",\"level\":1}"));

  EXPECT_EQ(outcomeOf(body), "unreachable") << body;
  EXPECT_EQ(transactionsOf(body), 5) << "the login, two lines and the two checks between and after them";
  EXPECT_EQ(mesh.timesSent(line), 2) << "two rounds at most";
  EXPECT_EQ(mesh.levelOf(self()), mm::kPermAdmin) << "neither line arrived: the entry is where the login left it";
  const std::string data = dataOf(body);
  EXPECT_TRUE(fake::followsShapeOf(data, fake::contract("AclSetResult")));
  EXPECT_NE(data.find("\"confirmed\":false"), std::string::npos) << data;
  EXPECT_NE(logOf(body).find("the line did not arrive twice, so it is not confirmed"), std::string::npos) << body;

  // The session is dropped whatever the line came to, so no later job spends an admin session
  // this board cannot know the repeater still honours.
  Out sessions;
  runner.reportSessions(sessions);
  EXPECT_NE(sessions.out.find("live      none"), std::string::npos) << sessions.out;
}

TEST_F(RunnerTest, ARestoreWhoseOkWasLostIsConfirmedByTheBlankLoginAndTheReadSaysSo) {
  // The same line at the other end of an admin session, which is where meshmaster.dk's
  // *elevated* came from: association 3 seven times in 39 days.
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string line = "setperm " + self() + " 1";
  mesh.loseTheNextLineReplies(line, 1);

  const std::string body = run(fake::Job(12368, "config.read")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(transactionsOf(body), 22) << "the twenty-one of task p4.1-60 and the blank login that checked the restore";
  EXPECT_EQ(mesh.timesSent(line), 1);
  EXPECT_EQ(mesh.logins(), 2);
  EXPECT_EQ(mesh.levelOf(self()), mm::kPermReadOnly) << "the restore did run";
  EXPECT_NE(dataOf(body).find("\"aclRestored\":true"), std::string::npos) << dataOf(body);
  EXPECT_NE(logOf(body).find("as granted, which the blank login confirmed and no \"OK\" did"), std::string::npos)
      << logOf(body);
}

TEST_F(RunnerTest, ARevokeIsConfirmedByABlankLoginAnsweredAtGuest) {
  // Level 0 cannot be answered at all unless our own entry was the last one in the table:
  // `applyPermissions` deletes it and moves the later entries down, and `onPeerDataRecv`
  // addresses the "OK" to whichever client sits in that slot afterwards. Here ours is the first
  // of two, so nothing comes back - and the blank login that follows is answered **at guest**,
  // because the key it carries is no longer in the access list and this repeater has no guest
  // password. That is the confirmation.
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.grant(stranger(), mm::kPermReadWrite);
  const std::string line = "setperm " + self() + " 0";

  const std::string body = run(fake::Job(12369, "acl.set")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"publicKey\":\"" + self() + "\",\"level\":0}"));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(transactionsOf(body), 3) << "the login, the line and the blank login that checked it";
  EXPECT_EQ(mesh.timesSent(line), 1);
  EXPECT_EQ(mesh.levelOf(self()), mm::kPermGuest) << "the entry is off the repeater";
  const std::string data = dataOf(body);
  EXPECT_NE(data.find("\"confirmed\":true"), std::string::npos) << data;
  EXPECT_NE(data.find("\"level\":0"), std::string::npos) << data;
  const std::string log = logOf(body);
  EXPECT_NE(log.find("the entry check (blank login): answered at guest"), std::string::npos) << log;
  EXPECT_NE(log.find("this exit node's key is off it, so the line ran"), std::string::npos) << log;
  // The last sentence of this job's log - *the session is gone with the entry* - is cut by the
  // kilobyte since task p1.21-71 put the way back and each reply's route in it. What it says is
  // asserted of the store itself rather than of the log: the next `acl` job for this repeater
  // logs in again (`AfterAConfirmedGrantTheNextAclJobLogsIn`), and the entry really is off.
  EXPECT_NE(log.find("the entry set is this exit node's own"), std::string::npos) << log;
}

TEST_F(RunnerTest, ARevokeOnARepeaterWithAGuestPasswordCannotBeConfirmed) {
  // The same revoke on a repeater that **has** a guest password: a key it does not hold is
  // answered with silence, exactly as a repeater off the air answers, so nothing is known. The
  // result says the line went out and could not be confirmed, and the log has the line.
  mesh.setGuestPassword("gu3st-pass");
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.grant(stranger(), mm::kPermReadWrite);
  const std::string line = "setperm " + self() + " 0";

  const std::string body = run(fake::Job(12370, "acl.set")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"publicKey\":\"" + self() + "\",\"level\":0}"));

  EXPECT_EQ(outcomeOf(body), "unreachable") << body;
  EXPECT_EQ(transactionsOf(body), 3);
  EXPECT_EQ(mesh.timesSent(line), 1) << "sent once, and not asked again";
  const std::string data = dataOf(body);
  EXPECT_TRUE(fake::followsShapeOf(data, fake::contract("AclSetResult")));
  EXPECT_NE(data.find("\"confirmed\":false"), std::string::npos) << data;
  const std::string log = logOf(body);
  EXPECT_NE(log.find("cli 'setperm " + self().substr(0, 12) + "... 0'"), std::string::npos)
      << "the line that went out is in the log: " << log;
  EXPECT_NE(log.find("the blank login was not answered either"), std::string::npos) << log;
  EXPECT_NE(log.find("could not be confirmed"), std::string::npos) << log;
}

TEST_F(RunnerTest, AfterAConfirmedGrantTheNextAclJobLogsIn) {
  // The verify of EXIT-NODES §4.1 step 4 proves the repeater honours the ACL entry for this
  // board's own key, and it can prove nothing on the session the grant opened with a password.
  // meshmaster.dk's job 26077: *session reused (acl, read-only, 146 s old)*, and the pair went
  // active as *acl login ok* with no login made.
  run(fake::Job(12371, "acl.set")
          .atClass("admin")
          .leasedUntil(kLease)
          .withAdminPassword("adm1n-pass")
          .withAclLevel(mm::kPermReadOnly)
          .withPayload("{\"publicKey\":\"" + self() + "\",\"level\":1}"));
  ASSERT_EQ(mesh.logins(), 1);
  ASSERT_EQ(mesh.levelOf(self()), mm::kPermReadOnly);

  const std::string verify = run(fake::Job(12372, "status")
                                     .atClass("acl")
                                     .leasedUntil(kLease)
                                     .withAclLevel(mm::kPermReadOnly)
                                     .withPayload("{\"version\":false}"));

  EXPECT_EQ(outcomeOf(verify), "ok") << verify;
  EXPECT_EQ(mesh.logins(), 2) << "the grant kept no session, so the verify logged in by key";
  EXPECT_EQ(mesh.loginsWithMaterial(), 1) << "and it carried no password doing it";
  EXPECT_NE(logOf(verify).find("logged in as read-only"), std::string::npos) << verify;
  EXPECT_EQ(logOf(verify).find("session reused"), std::string::npos) << verify;
}

TEST_F(RunnerTest, AConfigReadOfTheDefaultListEndsWithTheRestoreAndSaysSo) {
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.grant(stranger(), mm::kPermReadWrite);
  const std::string body = run(fake::Job(12362, "config.read")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(body), "ok");
  // §7's `n + 2 + r` and a login, plus the restore of task p4.1-60: sixteen keys of which two
  // are not a `get`, the two extras, the two region commands, the access list, the login and
  // the restore.
  EXPECT_EQ(transactionsOf(body), 21);
  EXPECT_EQ(mesh.logins(), 1);
  EXPECT_EQ(mesh.timesSent("region"), 1);
  EXPECT_EQ(mesh.timesSent("region default"), 1);
  EXPECT_EQ(mesh.timesSent("get name"), 1);
  EXPECT_EQ(mesh.timesSent("ver"), 1);
  EXPECT_EQ(mesh.timesSent("board"), 1);
  EXPECT_EQ(mesh.requestsOf(mm::kReqTypeGetAccessList), 1);
  EXPECT_EQ(mesh.timesSent("setperm " + self() + " 1"), 1) << "the session's last command (task p4.1-60)";

  const std::string data = dataOf(body);
  EXPECT_TRUE(fake::followsShapeOf(data, fake::contract("ConfigReadResult")));
  EXPECT_NE(data.find("\"name\":\"Grenaa Chimney #1\""), std::string::npos) << data;
  EXPECT_NE(data.find("\"regions\":\"* F\\n dk F\\ndefault dk\""), std::string::npos) << data;
  EXPECT_NE(data.find("\"firmware\":\"v1.17.1 (Build: 27 Sep 2025)\""), std::string::npos) << data;
  EXPECT_NE(data.find("\"aclRestored\":true"), std::string::npos) << data;
  // The ACL as the server's AclEvidence reads it: `<prefix>:<role>` tokens. **Our own key is in
  // it at admin**, because this read's own login put it there and the access-list request comes
  // before the restore - which is exactly why `aclRestored` is in the same result, and why the
  // server must not read that entry as a session that died (task p4.1-60).
  EXPECT_NE(memberOf(data, "acl").find(self().substr(0, 12) + ":3"), std::string::npos) << data;
  EXPECT_NE(memberOf(data, "acl").find(stranger().substr(0, 12) + ":2"), std::string::npos) << data;
  EXPECT_EQ(mesh.levelOf(self()), mm::kPermReadOnly) << "and after the restore the repeater holds us at the grant";
}

TEST_F(RunnerTest, AnAdminJobThroughAPairWithAGrantEndsWithTheRestore) {
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body = run(fake::Job(12363, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withPayload("{\"command\":\"set tx 20\"}"));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(transactionsOf(body), 3) << "the login, the line and the restore";
  const std::vector<std::string> lines = mesh.lines();
  ASSERT_EQ(lines.size(), 2u);
  EXPECT_EQ(lines[0], "set tx 20");
  EXPECT_EQ(lines[1], "setperm " + self() + " 1") << "the restore is the session's last command";
  EXPECT_EQ(mesh.levelOf(self()), mm::kPermReadOnly);
  EXPECT_TRUE(fake::followsShapeOf(dataOf(body), fake::contract("CliResult")));
}

TEST_F(RunnerTest, AnAdminJobWithNoGrantOnThePairSendsNoRestore) {
  const std::string body = run(fake::Job(12364, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"command\":\"set tx 20\"}"));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(transactionsOf(body), 2);
  EXPECT_EQ(mesh.cliLines(), 1) << "nothing to restore: the claim carried no grant";
}

// ---------------------------------------------------------------------------------------------
// Nothing of ours left behind (task p1.10-50; meshmaster.dk's p4.33-191)
//
// An admin-password login writes this board's key into the repeater's access list **at admin**
// and saves it to flash, so where no grant of ours is there to be put back nothing has ever taken
// that entry off. The claim says so with `acl: 0` - *you should hold nothing here* - and the
// session's last command is then `setperm <own key> 0` rather than a restore, checked the same
// way (task p1.10-48), after which the session is gone with the entry.

TEST_F(RunnerTest, AnAdminJobThroughAPairThatHoldsNothingEndsByTakingTheKeyOff) {
  class Out : public mm::TextOut {
   public:
    void write(const char* text, size_t len) override { out.append(text, len); }
    std::string out;
  };
  // The one-off admin job of EXIT-NODES §4.3: no association at all, so nothing of ours should be
  // on this repeater once the job is over - and the entry the line takes off is the one this
  // job's own login made.
  const std::string body = run(fake::Job(12373, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withAclLevel(0)
                                   .withPayload("{\"command\":\"set tx 20\"}"));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(transactionsOf(body), 3) << "the login, the line and the removal - priced where the restore is (§7)";
  const std::vector<std::string> lines = mesh.lines();
  ASSERT_EQ(lines.size(), 2u);
  EXPECT_EQ(lines[0], "set tx 20");
  EXPECT_EQ(lines[1], "setperm " + self() + " 0") << "the removal is the session's last command";
  EXPECT_EQ(mesh.levelOf(self()), mm::kPermGuest) << "this board's key is off the access list";
  const std::string log = logOf(body);
  EXPECT_NE(log.find("removal: cli 'setperm <own key> 0'"), std::string::npos) << log;
  EXPECT_NE(log.find("this exit node's key is off the repeater's access list"), std::string::npos) << log;
  EXPECT_NE(log.find("nothing of ours is left behind"), std::string::npos) << log;
  EXPECT_NE(log.find("the session is gone with the entry"), std::string::npos) << log;

  // The entry *is* the session on stock firmware, so taking it off takes the session with it: no
  // later job may spend one on this repeater.
  Out sessions;
  runner.reportSessions(sessions);
  EXPECT_NE(sessions.out.find("live      none"), std::string::npos) << sessions.out;
}

TEST_F(RunnerTest, AConfigReadThatHoldsNoGrantTakesTheKeyOffAndTheReadSaysSo) {
  // The daily configuration read of a **guest** association's primary, which is the case that
  // leaves an entry behind every single day: the probe is planned at admin through a pair that
  // holds nothing. Our key is already in the table at admin - the leftover of an earlier admin
  // login, which is how meshmaster.dk's associations 14 and 6 stood on 12 November 2026 - and
  // another key sits after it, so the deletion's "OK" is addressed to that other key and never
  // comes home (task p1.10-48). The blank login is the confirmation, and no fault knob is needed
  // for any of it.
  mesh.grant(self(), mm::kPermAdmin);
  mesh.grant(stranger(), mm::kPermReadWrite);
  const std::string body = run(fake::Job(12374, "config.read")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withAclLevel(0));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(transactionsOf(body), 22) << "the twenty-one of task p4.1-60 and the blank login that checked the removal";
  EXPECT_EQ(mesh.timesSent("setperm " + self() + " 0"), 1) << "sent once: this line cannot be asked twice";
  EXPECT_EQ(mesh.logins(), 2);
  EXPECT_EQ(mesh.loginsWithMaterial(), 1) << "the check is a blank login: this board's own key and no secret";
  EXPECT_EQ(mesh.levelOf(self()), mm::kPermGuest) << "the key is off the access list";
  EXPECT_EQ(mesh.levelOf(stranger()), mm::kPermReadWrite) << "and nobody else's entry moved";

  const std::string data = dataOf(body);
  EXPECT_TRUE(fake::followsShapeOf(data, fake::contract("ConfigReadResult")));
  EXPECT_NE(data.find("\"aclRestored\":true"), std::string::npos)
      << "what became of this exit node's own entry after the read: it came off. " << data;
  // The access list was read **before** the removal, so it lists our key at the admin this read's
  // own login put it at - which is why the result has to say what the last command did.
  EXPECT_NE(memberOf(data, "acl").find(self().substr(0, 12) + ":3"), std::string::npos) << data;
  const std::string log = logOf(body);
  EXPECT_NE(log.find("the entry check (blank login): answered at guest"), std::string::npos) << log;
  EXPECT_NE(log.find("which the blank login answered at guest confirmed and no \"OK\" did"), std::string::npos) << log;
}

TEST_F(RunnerTest, TheSameReadWithNoLevelInTheClaimSendsNothingAfterIt) {
  // The difference between *hold nothing here* and *nothing was said*: a claim with no `acl`
  // member at all is an admin **fallback** pair, whose probes carry the password every time, or a
  // job over a unit's box link - and such a session ends with neither a restore nor a removal.
  mesh.grant(self(), mm::kPermAdmin);
  mesh.grant(stranger(), mm::kPermReadWrite);
  const std::string body = run(fake::Job(12375, "config.read")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass"));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(transactionsOf(body), 20) << "the nineteen of the read and its login, and nothing after them";
  EXPECT_EQ(mesh.cliLines(), 18) << "the read's own lines and no setperm";
  EXPECT_EQ(mesh.timesSent("setperm " + self() + " 0"), 0);
  EXPECT_EQ(mesh.levelOf(self()), mm::kPermAdmin) << "the entry is where this read's own login left it";
  EXPECT_EQ(dataOf(body).find("aclRestored"), std::string::npos)
      << "there was nothing to say about it: " << dataOf(body);
}

TEST_F(RunnerTest, ALevelOfZeroOnAJobOfAnotherClassChangesNothing) {
  // A blank login answered **above** the grant is put back by the job that made it (§7, the third
  // rule), and that is the one job whose session is admin with no admin password behind it. A
  // claim of another class that says 0 is no evidence that this key should hold nothing, so
  // nothing is sent: meshmaster.dk sends no such claim - `acl: 0` rides beside an admin password,
  // and an `acl`-class claim carries the level its own login expects - and this is the firmware
  // refusing to act on one if it ever arrived.
  mesh.grant(self(), mm::kPermAdmin);
  const std::string body = run(fake::Job(12376, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(0)
                                   .withPayload("{\"version\":false}"));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(transactionsOf(body), 2) << "the blank login and the status request";
  EXPECT_EQ(mesh.cliLines(), 0) << "no console line at all";
  EXPECT_EQ(mesh.levelOf(self()), mm::kPermAdmin) << "the entry is untouched";
  EXPECT_NE(logOf(body).find("but this job's class is acl and not admin"), std::string::npos) << logOf(body);
}

TEST_F(RunnerTest, ARevokeCarryingALevelOfZeroBesideItSendsNoSecondLine) {
  // meshmaster.dk's revoke is an `acl.set` of `(own key, 0)`, and since its task p4.33-191 the
  // claim beside it carries `acl: 0` as every admin claim through a pair that holds nothing does
  // (its own decision 4: the claim says what the key should be at, and which types send the
  // command is the agent's rule). The command **is** the level: one line, and no removal after it.
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body = run(fake::Job(12377, "acl.set")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withAclLevel(0)
                                   .withPayload("{\"publicKey\":\"" + self() + "\",\"level\":0}"));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.cliLines(), 1) << "one line in all";
  EXPECT_EQ(mesh.timesSent("setperm " + self() + " 0"), 1) << "once, and the command is the level";
  EXPECT_EQ(mesh.levelOf(self()), mm::kPermGuest);
  EXPECT_EQ(logOf(body).find("removal: cli"), std::string::npos) << "no second line followed it: " << logOf(body);
}

TEST_F(RunnerTest, ARebootWithALevelOfZeroSendsNoRemovalAndSaysWhy) {
  // For the reason the restore gives there: there is no session after a reboot to send a line on,
  // and a line before it would leave a session the repeater answers no console line on. The key
  // waits at admin - no login takes an entry off - and the log says so.
  mesh.grant(self(), mm::kPermAdmin);
  const std::string body = run(fake::Job(12378, "reboot")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withAclLevel(0));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.timesSent("setperm " + self() + " 0"), 0);
  EXPECT_EQ(mesh.cliLines(), 1) << "the reboot and nothing else";
  EXPECT_EQ(mesh.levelOf(self()), mm::kPermAdmin) << "the key waits at admin for the next admin job";
  const std::string log = logOf(body);
  EXPECT_NE(log.find("no restore and no removal on this session"), std::string::npos) << log;
  EXPECT_NE(log.find("until the next admin job here takes it off"), std::string::npos) << log;
}

TEST_F(RunnerTest, ALocalJobNeverTakesItsOwnRepeatersKeyOff) {
  // A unit logs in to its own repeater as the repeater it **is** (EXIT-NODES §4.1 step 3), so
  // `setperm <own key> 0` over the box link is the repeater asked to forget itself - the job
  // meshmaster.dk's p4.25-170 refuses to queue - and there is nothing on the other side of that
  // line to put it back. No claim over that link carries a level at all; this is the firmware
  // refusing to act on one that did.
  mesh.setAnswersLocally(true);
  mesh.grant(self(), mm::kPermAdmin);
  const std::string body = run(fake::Job(12379, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAclLevel(0)
                                   .withPayload("{\"command\":\"set tx 20\"}"));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.cliLines(), 1) << "the job's own line and nothing after it";
  EXPECT_EQ(mesh.levelOf(self()), mm::kPermAdmin) << "the ACL is as it was";
  EXPECT_NE(logOf(body).find("no removal over the local door"), std::string::npos) << logOf(body);
}

TEST_F(RunnerTest, AJobThatEndedInSilenceSendsNoRemovalAndSaysTheKeyMayBeAtAdmin) {
  // As the restore is not sent there either: a line sent now would go into the same silence. What
  // differs is the remedy, because there is none of the restore's kind - no login takes an entry
  // off - so the log says what is true and names the job that will take it.
  mesh.silenceLine("set tx 20");
  const std::string body = run(fake::Job(12380, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withAclLevel(0)
                                   .withPayload("{\"command\":\"set tx 20\"}"));

  EXPECT_EQ(outcomeOf(body), "unreachable") << body;
  EXPECT_EQ(mesh.timesSent("setperm " + self() + " 0"), 0) << "nothing is sent into a silence";
  EXPECT_EQ(mesh.levelOf(self()), mm::kPermAdmin) << "where this job's own login put it";
  const std::string log = logOf(body);
  EXPECT_NE(log.find("the job ended unreachable, so the removal is not sent"), std::string::npos) << log;
  EXPECT_NE(log.find("no login takes an entry off"), std::string::npos) << log;
  EXPECT_NE(log.find("the next admin job here is what takes it"), std::string::npos) << log;
}

// ---------------------------------------------------------------------------------------------
// A console reply belongs to its line (task p1.10-49)
//
// A CLI reply carries no tag, so until this task the first text of CLI data from the peer while
// one was awaited was the answer - whatever it answered. `handleCommand` reflects a two-character
// prefix and a `|`, so every console line of a job now carries one and only a reply that starts
// with it is its answer. The rule is `agent/CliReplies.h`'s and the wait is `awaitCliReply`.

TEST_F(RunnerTest, AConsoleReplyThatCameTooLateIsNotStoredAsTheNextLinesValue) {
  // The swap the task exists for, which nobody has seen because nothing would show it: a `get`
  // answers a value and not the key it belongs to. `get name` is answered too late for its own
  // wait **and** too late for its retry, so the reply the repeater sent to the first try turns up
  // while `get tx` is awaited. Without the prefix that text - the node's name - is stored as the
  // transmit power.
  mesh.deliverTheNextLineRepliesLate("get name", 1, /*waits=*/2);

  const std::string body = run(fake::Job(12390, "config.read")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"keys\":[\"name\",\"tx\",\"repeat\"]}"));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  const std::string data = dataOf(body);
  EXPECT_NE(data.find("\"tx\":\"22\""), std::string::npos)
      << "the reply to `get tx` is the one `get tx` is read from: " << data;
  EXPECT_EQ(data.find("\"tx\":\"Grenaa Chimney #1\""), std::string::npos)
      << "the late reply to the line before was stored as this line's value: " << data;
  EXPECT_NE(data.find("\"name\":\"Grenaa Chimney #1\""), std::string::npos)
      << "and the retry's own reply is the name: " << data;
  EXPECT_NE(data.find("\"repeat\":\"on\""), std::string::npos) << data;

  // One send per line still, and the retry of the line that was not answered in time.
  EXPECT_EQ(mesh.timesSent("get name"), 2) << "no reply once is retried once (EXIT-NODES §5)";
  EXPECT_EQ(mesh.timesSent("get tx"), 1);
  EXPECT_EQ(transactionsOf(body), 7)
      << "the login, two tries of `get name`, `get tx`, `get repeat`, `ver` and `board`";

  // `JobLog` is 2 048 bytes since task p1.34-99 and drops whole entries off the front when it
  // fills, and since task p1.21-71 every answered exchange says how its reply came home as well as
  // how the request went - with the hops by name since this task. A read this long is the one that
  // came closest to the old kilobyte; what the test is about either way is the entry at the drop,
  // and both it and the retry's *ok* are asserted here whether or not the front was cut. The
  // prefixes themselves are read out of the fake below, and
  // `EveryConsoleLineOfAJobCarriesItsOwnPrefixAndNoTwoAreTheSame` holds that sentence on a
  // shorter job.
  const std::string log = logOf(body);
  EXPECT_NE(log.find("cli 'get tx' try 1 of 3: a console reply that does not carry this line's prefix arrived instead"),
            std::string::npos)
      << "the drop is in the job's log, with no byte of the dropped reply in it: " << log;
  EXPECT_NE(log.find("cli 'get name' try 2 of 3: ok"), std::string::npos) << log;
  // The prefix changes with every **line**, and since task p1.36-103 the tries of one line share
  // it: a reply to try 1 arriving while try 2 is awaited is that line's answer, because a line only
  // goes out again where running it twice leaves the repeater as running it once does. What is
  // dropped here is the reply to another **line**, which is the swap this suite exists for - and
  // this one came too late even for its own line's second try.
  EXPECT_EQ(mesh.prefixOf("get name", 0), mesh.prefixOf("get name", 1))
      << "the tries of one line carry one prefix (task p1.36-103)";
  EXPECT_NE(mesh.prefixOf("get name", 1), mesh.prefixOf("get tx"));
  // And no line's reply is read with a prefix still on it.
  EXPECT_EQ(data.find("|"), std::string::npos) << data;
}

TEST_F(RunnerTest, EveryConsoleLineOfAJobCarriesItsOwnPrefixAndNoTwoAreTheSame) {
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body = run(fake::Job(12391, "config.read")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  const std::vector<std::string> lines = mesh.lines();
  const std::vector<std::string> prefixes = mesh.linePrefixes();
  ASSERT_EQ(lines.size(), prefixes.size());
  ASSERT_GT(lines.size(), 15u) << "the default list is sixteen keys and the extras";

  std::set<std::string> seen;
  for (size_t i = 0; i < lines.size(); i++) {
    // `region` is the one line of this read that goes bare: its reply is
    // RegionMap::exportTo(reply, 160), the whole of the repeater's reply window, and the three
    // characters of a prefix are three the map has not got.
    if (lines[i] == "region") {
      EXPECT_EQ(prefixes[i], "") << "the region listing must not lose three characters of its window";
      continue;
    }
    EXPECT_EQ(prefixes[i].size(), mm::kCliPrefixLen) << lines[i];
    EXPECT_EQ(prefixes[i][2], '|') << lines[i];
    EXPECT_TRUE(seen.insert(prefixes[i]).second) << "two lines of one job share a prefix: " << lines[i];
  }
  // The read is exactly the read it was: the values, the regions and the restore.
  const std::string data = dataOf(body);
  EXPECT_TRUE(fake::followsShapeOf(data, fake::contract("ConfigReadResult")));
  EXPECT_NE(data.find("\"name\":\"Grenaa Chimney #1\""), std::string::npos) << data;
  EXPECT_NE(data.find("\"regions\":\"* F\\n dk F\\ndefault dk\""), std::string::npos) << data;
  EXPECT_NE(data.find("\"firmware\":\"v1.17.1 (Build: 27 Sep 2025)\""), std::string::npos) << data;
  EXPECT_NE(data.find("\"aclRestored\":true"), std::string::npos) << data;
  EXPECT_EQ(transactionsOf(body), 21) << "the price did not move: a prefix is bytes of a line, not a transaction";
}

TEST_F(RunnerTest, ARepeaterThatDoesNotSayItReflectsThePrefixIsReadExactlyAsBefore) {
  // Nothing looser than the login's own FIRMWARE_VER_LEVEL tells the two apart. A repeater that
  // names a level below 1 - or none at all, which is the same branch - gets its lines as it got
  // them before this task, because a prefix a repeater does not strip is run as part of the
  // command: `rep-v6` of February 2025 answers `a7|get name` with
  // `Unknown: a7|get name (commands: ...)`.
  mesh.setFirmwareVerLevel(0);
  const std::string body = run(fake::Job(12392, "config.read")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"keys\":[\"name\",\"tx\"]}"));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  for (const std::string& prefix : mesh.linePrefixes()) {
    EXPECT_EQ(prefix, "") << "a line went out with a prefix this repeater would not have stripped";
  }
  const std::string data = dataOf(body);
  EXPECT_NE(data.find("\"name\":\"Grenaa Chimney #1\""), std::string::npos) << data;
  EXPECT_NE(data.find("\"tx\":\"22\""), std::string::npos) << data;
  EXPECT_EQ(transactionsOf(body), 5) << "the login, two gets, ver and board";
  // The level is **told** here and told as 0, which since task p1.36-103 is its own sentence: a
  // job whose claim says a level has not been left in the dark about it, and the sentence that
  // says it has is kept for a job nothing told at all.
  EXPECT_NE(logOf(body).find("this repeater's firmware is level 0, below 1, so this job's console lines carry no "
                             "prefix"),
            std::string::npos)
      << logOf(body);
}

TEST_F(RunnerTest, AnApplysLinesCarryThePrefixAndTheRegionLoadersDoNot) {
  // The loader is the one sequence of this firmware whose lines must go bare, and for two
  // reasons: `handleCommand` returns from its region-load branch **before** it reads a prefix,
  // so a prefixed region line would be loaded as a region named `a7|...`; and a line nobody
  // awaits a reply for must not be given one, because the reflected prefix alone is a non-empty
  // reply and would put a packet on the air for every region in the map.
  const std::string payload =
      "{\"commands\":["
      "{\"key\":\"advert.interval\",\"command\":\"set advert.interval 180\"},"
      "{\"key\":\"regions\",\"command\":\"region load\",\"lines\":["
      "{\"line\":\"region load\",\"expect\":null,\"escape\":false},"
      "{\"line\":\" dk F\",\"expect\":null,\"escape\":false},"
      "{\"line\":\" \",\"expect\":\"OK - loaded\",\"escape\":true},"
      "{\"line\":\"region default dk\",\"expect\":\"default scope is now\"},"
      "{\"line\":\"region save\",\"expect\":\"OK\"}]}"
      "],\"planHash\":\"deadbeef\"}";
  const std::string body = run(fake::Job(12393, "config.apply")
                                   .atClass("admin")
                                   .leasedUntil(kNow + 3600)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload(payload));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  const std::vector<std::string> lines = mesh.lines();
  const std::vector<std::string> prefixes = mesh.linePrefixes();
  ASSERT_EQ(lines.size(), prefixes.size());
  // The lines that must go bare: the loader's own three, and the `region` of the re-read.
  const std::set<std::string> bare = {"region load", " dk F", " ", "region"};
  int bareSeen = 0;
  for (size_t i = 0; i < lines.size(); i++) {
    if (bare.count(lines[i]) > 0) {
      EXPECT_EQ(prefixes[i], "") << lines[i];
      bareSeen++;
    } else {
      EXPECT_EQ(prefixes[i].size(), mm::kCliPrefixLen) << lines[i];
    }
  }
  EXPECT_EQ(bareSeen, 4) << "the loader's three lines and the region listing of the re-read";
  // The load really loaded, which it could not have done through a prefix, and the apply is the
  // apply it was.
  EXPECT_EQ(mesh.regionsLoaded(), 1);
  const std::string data = dataOf(body);
  EXPECT_TRUE(fake::followsShapeOf(data, fake::contract("ConfigApplyResult")));
  EXPECT_NE(data.find("OK - loaded 1 regions"), std::string::npos) << data;
  EXPECT_NE(data.find("default scope is now dk"), std::string::npos) << data;
  EXPECT_EQ(data.find("a7|"), std::string::npos) << data;
}

TEST_F(RunnerTest, ALateReplyDuringAnApplysReReadIsNotTheNextKeysValue) {
  // The apply's re-read is `get`s with the same bounded retry a config read's are (§5 step 5),
  // so it is the same swap: `get advert.interval` answered too late for both its tries, and the
  // reply turning up while `get repeat` is awaited. Without the prefix the re-read would carry
  // `repeat: 180`, and meshmaster.dk would fold that into the repeater's configuration.
  mesh.deliverTheNextLineRepliesLate("get advert.interval", 1, /*waits=*/2);
  const std::string payload =
      "{\"commands\":["
      "{\"key\":\"advert.interval\",\"command\":\"set advert.interval 180\"},"
      "{\"key\":\"repeat\",\"command\":\"set repeat off\",\"expect\":\"OK - repeat is now OFF\"}"
      "],\"planHash\":\"deadbeef\"}";
  const std::string body = run(fake::Job(12394, "config.apply")
                                   .atClass("admin")
                                   .leasedUntil(kNow + 3600)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload(payload));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  const std::string reRead = memberOf(dataOf(body), "reRead");
  EXPECT_NE(reRead.find("\"advert.interval\":\"180\""), std::string::npos) << reRead;
  EXPECT_NE(reRead.find("\"repeat\":\"off\""), std::string::npos)
      << "the key's own reply is what it is read from: " << reRead;
  EXPECT_EQ(reRead.find("\"repeat\":\"180\""), std::string::npos)
      << "the late reply to the key before was stored as this key's value: " << reRead;
  EXPECT_NE(logOf(body).find("a console reply that does not carry this line's prefix arrived instead"),
            std::string::npos)
      << logOf(body);
}

TEST_F(RunnerTest, TheTwoRoundsOfTheLineThatCannotBeAskedTwiceCarryDifferentPrefixes) {
  // Task p1.10-48's second round sends the **same text** again, and that is exactly where a
  // prefix per try earns its keep: a late "OK" from round one must not confirm round two of a
  // line whose first attempt may already have run.
  const std::string line = "setperm " + self() + " 1";
  mesh.loseTheNextLines(line, 1);

  const std::string body = run(fake::Job(12395, "acl.set")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withPayload("{\"publicKey\":\"" + self() + "\",\"level\":1}"));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  ASSERT_EQ(mesh.timesSent(line), 2) << "two rounds (task p1.10-48)";
  EXPECT_EQ(mesh.prefixOf(line, 0).size(), mm::kCliPrefixLen);
  EXPECT_NE(mesh.prefixOf(line, 0), mesh.prefixOf(line, 1))
      << "the same text twice, and the second round answerable only by its own reply";
  EXPECT_NE(dataOf(body).find("\"reply\":\"OK\""), std::string::npos)
      << "the reply is recorded with its prefix taken off: " << dataOf(body);
}

TEST_F(RunnerTest, ThePasswordLineCarriesItsPrefixAndNeitherTheValueNorItsEchoIsLogged) {
  // A password never leaves differently: the line is sensitive in the frame log with a prefix on
  // it exactly as it was without one, the echo is compared and recorded redacted, and the buffer
  // the prefixed line was built in is wiped with the one the secret was built in.
  const std::string secret = "n3w-adm1n-pass";
  const std::string body = run(fake::Job(12396, "password.set")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withNewPassword(secret)
                                   .withPayload("{\"field\":\"adminPassword\"}"));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.timesSent("password " + secret), 1) << "sent once (§7), and recorded as the repeater ran it";
  EXPECT_EQ(mesh.prefixOf("password " + secret).size(), mm::kCliPrefixLen) << "the line carried a prefix";
  EXPECT_EQ(mesh.adminPassword(), secret) << "the repeater stored it";
  EXPECT_EQ(memberOf(dataOf(body), "reply"), "password now: <set>")
      << "the echo arrived behind the prefix, was compared and was recorded redacted: " << dataOf(body);

  // **The rail**, with the prefix in the way: neither the result nor one captured log line holds
  // the value.
  EXPECT_EQ(body.find(secret), std::string::npos) << "the result carries the new password";
  EXPECT_FALSE(fake::LogCapture::the().holds(secret)) << "a log line carries the new password";
  EXPECT_FALSE(fake::LogCapture::the().holds("adm1n-pass")) << "a log line carries the admin password";
}

// ---------------------------------------------------------------------------------------------
// The six that write

TEST_F(RunnerTest, AConfigApplySendsEachCommandOnceAndReadsBackWhatItTouched) {
  const std::string payload =
      "{\"commands\":["
      "{\"key\":\"advert.interval\",\"command\":\"set advert.interval 180\"},"
      "{\"key\":\"flood.max\",\"command\":\"set flood.max 32\"}"
      "],\"planHash\":\"deadbeef\"}";
  const std::string body = run(fake::Job(12370, "config.apply")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload(payload));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(transactionsOf(body), 6) << "§7's n + m + 1 and a login: two sets, two gets, ver";
  EXPECT_EQ(mesh.timesSent("set advert.interval 180"), 1) << "a set sent twice is a change made twice";
  EXPECT_EQ(mesh.timesSent("set flood.max 32"), 1);
  EXPECT_EQ(mesh.timesSent("get advert.interval"), 1);
  EXPECT_EQ(mesh.timesSent("get flood.max"), 1);
  EXPECT_EQ(mesh.timesSent("ver"), 1);
  EXPECT_EQ(mesh.config().at("advert.interval"), "180") << "the repeater took the value";

  const std::string data = dataOf(body);
  EXPECT_TRUE(fake::followsShapeOf(data, fake::contract("ConfigApplyResult")));
  EXPECT_NE(data.find("\"allOk\":true"), std::string::npos) << data;
  EXPECT_NE(data.find("\"reRead\":{\"advert.interval\":\"180\",\"flood.max\":\"32\"}"), std::string::npos) << data;

  // The sender timestamps of an apply and its re-read are strictly increasing: equal is a retry
  // the firmware runs nothing for.
  const std::vector<uint32_t> stamps = mesh.cliTimestamps();
  ASSERT_GE(stamps.size(), 5u);
  for (size_t i = 1; i < stamps.size(); i++) EXPECT_GT(stamps[i], stamps[i - 1]) << "at " << i;
}

TEST_F(RunnerTest, AConfigApplyStopsAtTheFirstReplyThatIsNotWhatTheLineWanted) {
  mesh.answerLine("set flood.max 32", "ERROR: flood.max must be 1-64");
  const std::string payload =
      "{\"commands\":["
      "{\"key\":\"flood.max\",\"command\":\"set flood.max 32\"},"
      "{\"key\":\"tx\",\"command\":\"set tx 20\"}"
      "],\"planHash\":\"deadbeef\"}";
  const std::string body = run(fake::Job(12371, "config.apply")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload(payload));

  EXPECT_EQ(outcomeOf(body), "failed");
  EXPECT_EQ(mesh.timesSent("set tx 20"), 0) << "nothing after the refusal is sent";
  const std::string data = dataOf(body);
  EXPECT_NE(data.find("\"outcome\":\"error\""), std::string::npos) << data;
  EXPECT_NE(data.find("\"outcome\":\"not-sent\""), std::string::npos) << data;
  EXPECT_NE(data.find("\"allOk\":false"), std::string::npos) << data;
}

TEST_F(RunnerTest, ACliLineIsSentOnceAndNeverRetried) {
  mesh.silenceLine("set tx 20");  // the login is answered; the line's reply is eaten
  const std::string body = run(fake::Job(12372, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"command\":\"set tx 20\"}"));

  // The line goes once and nothing comes back: `unreachable` with the command in the result, for
  // the server to settle against the next configuration read (§5a, §7's `cli` row).
  EXPECT_EQ(outcomeOf(body), "unreachable");
  EXPECT_EQ(mesh.timesSent("set tx 20"), 1) << "sent once, never retried";
  EXPECT_NE(logOf(body).find("not sent again"), std::string::npos) << body;
  EXPECT_NE(dataOf(body).find("\"command\":\"set tx 20\""), std::string::npos) << dataOf(body);
}

TEST_F(RunnerTest, ACliLineTheRepeaterRefusesIsFailedAndRecorded) {
  const std::string body = run(fake::Job(12373, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"command\":\"nonsense\"}"));

  EXPECT_EQ(outcomeOf(body), "failed");
  EXPECT_NE(dataOf(body).find("\"reply\":\"Unknown command\""), std::string::npos) << dataOf(body);
}

TEST_F(RunnerTest, AnAdvertRequestFloodsAndIsConfirmed) {
  const std::string body = run(fake::Job(12374, "advert.request")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass"));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(transactionsOf(body), 2);
  EXPECT_EQ(mesh.timesSent("advert"), 1);
  EXPECT_EQ(mesh.floodAdverts(), 1) << "`advert` is the flood that refreshes everyone's paths";
  const std::string data = dataOf(body);
  EXPECT_TRUE(fake::followsShapeOf(data, fake::contract("AdvertRequestResult")));
  EXPECT_NE(data.find("\"reply\":\"OK - Advert sent\""), std::string::npos) << data;
}

TEST_F(RunnerTest, AZeroHopAdvertRequestAsksForTheOtherCommand) {
  const std::string body = run(fake::Job(12375, "advert.request")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"flood\":false}"));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(mesh.timesSent("advert.zerohop"), 1);
  EXPECT_EQ(mesh.floodAdverts(), 0);
}

TEST_F(RunnerTest, AClockSyncSetsTheRepeatersClockFromThisBoards) {
  const std::string body = run(fake::Job(12376, "clock.sync")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass"));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(transactionsOf(body), 2);
  EXPECT_GE(mesh.repeaterClock(), kNow) << "the repeater's clock moved to this board's";
  const std::string data = dataOf(body);
  EXPECT_TRUE(fake::followsShapeOf(data, fake::contract("ClockSyncResult")));
  EXPECT_NE(data.find("\"confirmed\":true"), std::string::npos) << data;
}

// **`clock.sync` sets from the network's time and from no other** (task p1.39-108). MeshCore's
// `time` refuses to go backwards (CommonCLI.cpp:229-241 at the pin), so a repeater set ahead from
// a clock nothing had checked cannot be set back by the same line. The four sources, one test
// each: the two that are the network's set as before and say which in the job's log; the two
// that are not send nothing at all, and end alike.
TEST_F(RunnerTest, ABoardOnSntpsTimeSetsTheRepeatersClock) {
  platform.fakeClock().setFromNetwork(kNow);
  const std::string body = run(fake::Job(12480, "clock.sync")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass"));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(timeLinesSent(), 1);
  EXPECT_GE(mesh.repeaterClock(), kNow) << "the repeater's clock moved to this board's";
  EXPECT_NE(dataOf(body).find("\"confirmed\":true"), std::string::npos) << body;
  EXPECT_NE(body.find("' (sntp): OK - clock set"), std::string::npos) << "the source, beside the value: " << body;
}

TEST_F(RunnerTest, ABoardOnTheServersTimeSetsTheRepeatersClock) {
  // No SNTP: the clock is unset until the server's own time is offered and taken, which is what
  // every config reply, heartbeat reply and claim does on a board.
  platform.fakeClock().unset();
  int32_t difference = 0;
  ASSERT_TRUE(platform.fakeClock().takeServerTime(kNow, difference));
  ASSERT_STREQ(platform.clock().sourceName(), "server");
  const std::string body = run(fake::Job(12481, "clock.sync")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass"));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(timeLinesSent(), 1);
  EXPECT_GE(mesh.repeaterClock(), kNow) << "the repeater's clock moved to this board's";
  EXPECT_NE(dataOf(body).find("\"confirmed\":true"), std::string::npos) << body;
  EXPECT_NE(body.find("' (server): OK - clock set"), std::string::npos) << "the source, beside the value: " << body;
}

TEST_F(RunnerTest, ABoardWithNoTimeSendsNoTimeLineAndFailsTheClockSync) {
  platform.fakeClock().unset();
  const std::string body = run(fake::Job(12482, "clock.sync")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass"));

  EXPECT_EQ(outcomeOf(body), "failed");
  EXPECT_EQ(transactionsOf(body), 0);
  EXPECT_EQ(mesh.logins(), 0);
  EXPECT_EQ(timeLinesSent(), 0);
  EXPECT_EQ(mesh.repeaterClock(), kNow - 600) << "the repeater's clock is where it was";
  EXPECT_NE(body.find("this board's time is not the network's yet (none)"), std::string::npos) << body;
}

TEST_F(RunnerTest, ABoardWhoseTimeIsKeptAcrossAResetAndNotYetFromTheNetworkSendsNoTimeLineAndEndsAsABoardWithNoTimeDoes) {
  // An hour ahead, which is the harm: a repeater set to this could not be set back.
  platform.fakeClock().setFromRtc(kNow + 3600);
  const std::string kept = run(fake::Job(12483, "clock.sync")
                                   .atClass("admin")
                                   .leasedUntil(kLease + 7200)
                                   .withAdminPassword("adm1n-pass"));

  EXPECT_EQ(outcomeOf(kept), "failed");
  EXPECT_EQ(transactionsOf(kept), 0) << "nothing went on the air, the login included";
  EXPECT_EQ(mesh.logins(), 0);
  EXPECT_EQ(timeLinesSent(), 0);
  EXPECT_EQ(mesh.repeaterClock(), kNow - 600) << "the repeater's clock is where it was";
  EXPECT_NE(kept.find("this board's time is not the network's yet (rtc)"), std::string::npos)
      << "the log says where the board's time came from: " << kept;

  // As a board with no time ends it: the same outcome, the same nothing sent, the same data.
  platform.fakeClock().unset();
  const std::string none = run(fake::Job(12484, "clock.sync")
                                   .atClass("admin")
                                   .leasedUntil(kLease + 7200)
                                   .withAdminPassword("adm1n-pass"));
  EXPECT_EQ(outcomeOf(none), outcomeOf(kept));
  EXPECT_EQ(transactionsOf(none), transactionsOf(kept));
  EXPECT_EQ(dataOf(none), dataOf(kept));
  EXPECT_EQ(timeLinesSent(), 0);

  // And once the time is the network's, the same board sets it.
  platform.fakeClock().setFromNetwork(kNow);
  const std::string after = run(fake::Job(12485, "clock.sync")
                                    .atClass("admin")
                                    .leasedUntil(kLease)
                                    .withAdminPassword("adm1n-pass"));
  EXPECT_EQ(outcomeOf(after), "ok");
  EXPECT_EQ(timeLinesSent(), 1);
}

TEST_F(RunnerTest, AClockSyncTheRepeaterRefusesIsRecordedAsTheRefusalItIs) {
  mesh.setRepeaterClock(kNow + 3600);  // the repeater's clock is an hour ahead
  const std::string body = run(fake::Job(12377, "clock.sync")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass"));

  EXPECT_EQ(outcomeOf(body), "failed");
  EXPECT_NE(dataOf(body).find("clock cannot go backwards"), std::string::npos) << dataOf(body);
}

TEST_F(RunnerTest, APasswordSetSendsTheLineOnceAndRecordsNoValueAnywhere) {
  const std::string secret = "n3w-adm1n-pass";
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body = run(fake::Job(12378, "password.set")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withNewPassword(secret)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withPayload("{\"field\":\"adminPassword\"}"));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(mesh.timesSent("password " + secret), 1) << "sent once (§7)";
  EXPECT_EQ(mesh.adminPassword(), secret) << "the repeater stored it";

  const std::string data = dataOf(body);
  EXPECT_TRUE(fake::followsShapeOf(data, fake::contract("PasswordSetResult")));
  EXPECT_NE(data.find("\"confirmed\":true"), std::string::npos) << data;
  EXPECT_EQ(memberOf(data, "reply"), "password now: <set>")
      << "the echo is compared and recorded redacted: " << data;

  // **The rail.** Neither the result the server is handed nor one line of the captured log holds
  // the value, and the echo that carried it back is redacted before it is recorded.
  EXPECT_EQ(body.find(secret), std::string::npos) << "the result carries the new password";
  EXPECT_FALSE(fake::LogCapture::the().holds(secret)) << "a log line carries the new password";
  EXPECT_FALSE(fake::LogCapture::the().holds("adm1n-pass")) << "a log line carries the admin password";

  // The restore after the password line, and only then the session dropped (task p4.1-60).
  const std::vector<std::string> lines = mesh.lines();
  ASSERT_EQ(lines.size(), 2u);
  EXPECT_EQ(lines[0], "password " + secret);
  EXPECT_EQ(lines[1], "setperm " + self() + " 1");
  EXPECT_NE(logOf(body).find("the session is dropped"), std::string::npos) << body;
}

TEST_F(RunnerTest, APasswordSetLongerThanTheFirmwareKeepsIsNeverSent) {
  const std::string body = run(fake::Job(12379, "password.set")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withNewPassword("sixteen-chars-xx")
                                   .withPayload("{\"field\":\"adminPassword\"}"));

  EXPECT_EQ(outcomeOf(body), "failed");
  EXPECT_EQ(mesh.sendCount(), 0) << "a cut-off password is a lock-out: nothing goes on the air";
  EXPECT_NE(logOf(body).find("lock-out"), std::string::npos) << body;
}

TEST_F(RunnerTest, ARebootIsOkAsSentOnSilenceAndRestoresNothing) {
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body = run(fake::Job(12380, "reboot")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(body), "ok") << "the firmware never answers a reboot: the silence is the answer";
  EXPECT_EQ(transactionsOf(body), 2) << "the login and the command (§7)";
  EXPECT_TRUE(mesh.repeaterRebooted());
  EXPECT_EQ(mesh.timesSent("setperm " + self() + " 1"), 0)
      << "a restore before the reboot would make the command unanswerable (task p4.1-60)";
  EXPECT_NE(logOf(body).find("no restore on this session"), std::string::npos) << body;
  const std::string data = dataOf(body);
  EXPECT_TRUE(fake::followsShapeOf(data, fake::contract("RebootResult")));
  EXPECT_NE(data.find("\"sent\":true"), std::string::npos) << data;
}

// ---------------------------------------------------------------------------------------------
// The rules of §5 and §7

TEST_F(RunnerTest, AStatusAndTelemetryPairForOneRepeaterCostsOneLogin) {
  mesh.grant(self(), mm::kPermReadOnly);
  server.queue({fake::Job(12390, "status")
                    .atClass("acl")
                    .leasedUntil(kLease)
                    .withAclLevel(mm::kPermReadOnly)
                    .withPayload("{\"version\":false}")
                    .groupedWith(12391)
                    .json(),
                fake::Job(12391, "telemetry")
                    .atClass("acl")
                    .leasedUntil(kLease)
                    .withAclLevel(mm::kPermReadOnly)
                    .groupedWith(12390)
                    .json()});

  EXPECT_EQ(runner.claimAndRun(), 2);
  EXPECT_EQ(mesh.logins(), 1) << "the session is reused inside its lifetime (EXIT-NODES §5)";
  EXPECT_EQ(mesh.requestsOf(mm::kReqTypeGetStatus), 1);
  EXPECT_EQ(mesh.requestsOf(mm::kReqTypeGetTelemetry), 1);
  ASSERT_EQ(server.results().size(), 2u);
  EXPECT_EQ(outcomeOf(server.results()[0].body), "ok");
  EXPECT_EQ(outcomeOf(server.results()[1].body), "ok");
  EXPECT_NE(logOf(server.results()[0].body).find("grouped with job 12391"), std::string::npos);
  EXPECT_NE(logOf(server.results()[1].body).find("session reused"), std::string::npos);
}

TEST_F(RunnerTest, ALostReplyOnAReusedSessionIsRetriedOnceWithAFreshLogin) {
  mesh.grant(self(), mm::kPermReadOnly);
  // The first job opens the session.
  run(fake::Job(12392, "status")
          .atClass("acl")
          .leasedUntil(kLease)
          .withAclLevel(mm::kPermReadOnly)
          .withPayload("{\"version\":false}"));
  ASSERT_EQ(mesh.logins(), 1);
  mesh.forgetSends();

  // The second finds the session live, and the repeater has forgotten us: the request goes
  // unanswered once, and the retry logs in again first (EXIT-NODES §5).
  mesh.forgetTheSession();
  const std::string body = run(fake::Job(12393, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withPayload("{\"version\":false}"));

  EXPECT_EQ(outcomeOf(body), "ok");
  const std::vector<fake::Send>& sends = mesh.sends();
  ASSERT_EQ(sends.size(), 3u);
  EXPECT_EQ(sends[0].kindName(), std::string("request")) << "the first try, on the reused session";
  EXPECT_FALSE(sends[0].answered);
  EXPECT_EQ(sends[1].kindName(), std::string("login")) << "no reply on a reused session: log in again once";
  EXPECT_EQ(sends[2].kindName(), std::string("request"));
  EXPECT_TRUE(sends[2].answered);
  EXPECT_NE(logOf(body).find("no reply on a reused session: logging in again once"), std::string::npos) << body;
}

// The criterion's second half (task p1.38-105): a login nobody answers ends as it ended before -
// `unreachable`, at the login, with no data - after **three** tries where it was two, and this
// test was `SilenceTwiceIsUnreachable`.
TEST_F(RunnerTest, ALoginUnansweredThreeTimesEndsUnreachableAsItDidAfterTwo) {
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.beSilentAlways();
  const std::string body =
      run(fake::Job(12394, "status").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(body), "unreachable");
  EXPECT_EQ(mesh.logins(), 3) << "the three tries of the login sequence, and nothing after them";
  EXPECT_EQ(mesh.requests(), 0);
  EXPECT_EQ(transactionsOf(body), 3);
  EXPECT_EQ(failedAtOf(body), "login") << body;
  EXPECT_EQ(dataOf(body), "") << "an unreachable carries no data";
  const std::string log = logOf(body);
  EXPECT_NE(log.find("login (acl) try 1 of 3: no reply"), std::string::npos) << log;
  EXPECT_NE(log.find("login (acl) try 3 of 3: no reply"), std::string::npos) << log;
}

// The criterion's first half: two tries nobody answers and a third that is. One job, one session,
// the request after it answered at its first try - and the log says which try of how many.
TEST_F(RunnerTest, ALoginUnansweredTwiceAndAnsweredAtTheThirdTryIsOneJobThatLoggedIn) {
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.beSilentToTheNextLogins(2);
  const std::string body = run(fake::Job(12501, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withPayload("{\"version\":false}"));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.logins(), 3) << "lost twice, answered at the third try";
  EXPECT_EQ(mesh.requests(), 1) << "and the job's own request, once";
  EXPECT_EQ(transactionsOf(body), 4);
  EXPECT_EQ(failedAtOf(body), "") << body;
  EXPECT_EQ(loginOf(body), "") << "a job that logged in says no `login` word: " << body;
  const std::string log = logOf(body);
  EXPECT_NE(log.find("login (acl) try 1 of 3: no reply"), std::string::npos) << log;
  EXPECT_NE(log.find("login (acl) try 2 of 3: no reply"), std::string::npos) << log;
  EXPECT_NE(log.find("login (acl) try 3 of 3: logged in as read-only"), std::string::npos) << log;
  EXPECT_NE(log.find("status request try 1 of 3: ok"), std::string::npos) << log;
}

// A response that is not a login reply is not an answer to the login (task p1.10-47). It used to
// be `unauthorized` at one login, with the job's own command never sent; it is now dropped, the
// wait goes on, and the second try - which the repeater answers - runs the job.
TEST_F(RunnerTest, AResponseThatIsNotALoginReplyIsDroppedAndTheSecondTryRunsTheJob) {
  mesh.answerTheNextLoginWithSomethingElse(1);
  const std::string body = run(fake::Job(12395, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"command\":\"set tx 20\"}"));

  EXPECT_EQ(outcomeOf(body), "ok") << "never `unauthorized`: nothing refused anything";
  EXPECT_EQ(mesh.logins(), 2) << "the dropped reply did not end the wait, so the second try follows as for silence";
  EXPECT_EQ(mesh.cliLines(), 1) << "the line the `unauthorized` used to lose";
  EXPECT_NE(logOf(body).find("a reply that is not a login reply arrived instead"), std::string::npos) << body;
  EXPECT_EQ(logOf(body).find("refused"), std::string::npos) << body;
}

// And the same response with nothing behind it: three tries, `unreachable`, and no verdict about
// any password - which is what stock firmware's silence has always come to.
TEST_F(RunnerTest, ANonLoginResponseAndThenSilenceIsUnreachableAndNeverUnauthorized) {
  mesh.answerTheNextLoginWithSomethingElse(1);
  mesh.beSilentToTheNextLogins(2);
  const std::string body = run(fake::Job(12398, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"command\":\"set tx 20\"}"));

  EXPECT_EQ(outcomeOf(body), "unreachable");
  EXPECT_EQ(mesh.logins(), 3);
  EXPECT_EQ(mesh.cliLines(), 0);
  EXPECT_EQ(dataOf(body), "") << "an unreachable carries no data, and no verdict about the password";
  EXPECT_EQ(failedAtOf(body), "login") << body;
}

TEST_F(RunnerTest, ALoginAnsweredBelowTheClassIsUnauthorizedWithTheTierItGranted) {
  // A wrong admin password on a repeater with a guest password: the guest password matches, the
  // login is answered *guest*, and an admin job cannot run on it (task p3.5-41).
  mesh.setGuestPassword("the-guest-one");
  const std::string body = run(fake::Job(12396, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("the-guest-one")
                                   .withPayload("{\"command\":\"set tx 20\"}"));

  EXPECT_EQ(outcomeOf(body), "unauthorized");
  EXPECT_EQ(mesh.cliLines(), 0) << "nothing is sent on a session below the class";
  const std::string data = dataOf(body);
  EXPECT_NE(data.find("\"loggedInAs\":\"guest\""), std::string::npos) << data;
  EXPECT_NE(data.find("\"needed\":\"admin\""), std::string::npos) << data;
  EXPECT_EQ(loggedInAsOf(body), "") << "the tier is the refusal's data; the envelope says nothing";
}

// ---------------------------------------------------------------------------------------------
// **And guest is enough to read with** (meshmaster.dk's task p4.30-180, EXIT-NODES §7)
//
// AAR_LH, 10 November 2026: a guest-door pair with somebody else's repeater was still being
// proved, the read fell through to class `acl` - a login by our own key, which that repeater held
// no entry for - the repeater answered the blank login *guest*, and jobs 25169 and 25177, both
// *Read the neighbours*, ended `unauthorized` with `{"needed": "read-only", "loggedInAs":
// "guest"}` without the request the firmware would have answered ever going out.
//
// So for the two types a guest login serves **whole** - `status` and `neighbours`, which
// `handleRequest` checks no permission at all for - an `acl` login answered below `read-only`
// keeps its session at the tier granted, runs, and reports `ok` with the data and the tier on the
// envelope's `loggedInAs`. The login is still the evidence it was: the server reads that field
// exactly as it reads the `unauthorized` carrying the same tier, and moves the pair to
// `needs-regrant` either way.

// The scenario of the two lost jobs, run: the repeater holds no entry for our key and has no
// guest password, so the blank login of class `acl` is answered *guest*.
TEST_F(RunnerTest, TheNeighbourReadAnAclLoginAnsweredAtGuestRunsAndSaysWhatItRanAs) {
  mesh.setGuestPassword("");
  mesh.setNeighbours({fake::NeighbourEntry{repeater(), 342u, 29}});
  const std::string body = run(fake::Job(25169, "neighbours").atClass("acl").leasedUntil(kLease));

  EXPECT_EQ(outcomeOf(body), "ok") << "the reading is not lost with the login";
  EXPECT_EQ(loggedInAsOf(body), "guest") << "and the login is still the evidence it was";
  EXPECT_EQ(failedAtOf(body), "") << "nothing failed";
  EXPECT_EQ(transactionsOf(body), 2) << "the login and one page of nine";
  EXPECT_EQ(mesh.requestsOf(mm::kReqTypeGetNeighbours), 1) << "the request the firmware answers was sent";
  // The envelope is `JobResultReportAtGuest.json`'s shape - `loggedInAs` after the log - with the
  // clock the login showed after it (`JobResultReportWithClock.json`, meshmaster.dk's task
  // p4.37-210), and the data is the reading a `neighbours` job always answers.
  EXPECT_TRUE(followsBothFixtures(body)) << body;
  const std::string data = dataOf(body);
  EXPECT_TRUE(fake::followsShapeOf(data, fake::contract("NeighboursResultTotal"))) << data;
  EXPECT_NE(data.find("\"prefix\":\"" + repeater().substr(0, 16) + "\""), std::string::npos) << data;
  EXPECT_EQ(totalOf(data), 1) << "one neighbour, and the repeater says it has one: " << data;
  EXPECT_NE(logOf(body).find("logged in as guest, below the read-only this job asked for"), std::string::npos) << body;
  EXPECT_NE(logOf(body).find("the ACL entry of this exit node's key is gone or demoted"), std::string::npos) << body;
}

// The other of the two types, with the owner-info request beside it: a `status` read at `acl`
// answered at guest reads everything such a read reads, because `handleRequest` checks no
// permission for either request.
TEST_F(RunnerTest, TheStatusReadAnAclLoginAnsweredAtGuestRunsWholeAndSaysWhatItRanAs) {
  mesh.setGuestPassword("");
  const std::string body = run(fake::Job(25177, "status").atClass("acl").leasedUntil(kLease));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(loggedInAsOf(body), "guest");
  EXPECT_EQ(transactionsOf(body), 3) << "the login, the status request and the owner-info request";
  EXPECT_TRUE(followsBothFixtures(body)) << body;
  const std::string data = dataOf(body);
  EXPECT_TRUE(fake::followsShapeOf(data, fake::contract("StatusResult"))) << data;
  EXPECT_NE(data.find("\"batteryMv\":4012"), std::string::npos) << data;
  EXPECT_NE(data.find("\"nodeName\":\"Grenaa Chimney #1\""), std::string::npos) << data;
  EXPECT_EQ(mesh.levelOf(self()), mm::kPermGuest) << "the blank login wrote a guest entry for our key";
}

// `telemetry` is **not** one of the two, although a guest login is answered it: `perm_mask` is
// forced to `0x00` for a guest sender, so the reply is the base channels and none of the sensors,
// and a read that quietly dropped them would look like the sensors had gone. It ends exactly
// where it ended before - the refusal at the login, with the tier and the need in the data and
// nothing on the envelope - and nothing goes on the air after the login.
TEST_F(RunnerTest, ATelemetryReadAfterTheSameLoginIsStillUnauthorized) {
  mesh.setGuestPassword("");
  const std::string body = run(fake::Job(25178, "telemetry").atClass("acl").leasedUntil(kLease));

  EXPECT_EQ(outcomeOf(body), "unauthorized");
  EXPECT_EQ(failedAtOf(body), "login");
  EXPECT_EQ(loggedInAsOf(body), "") << "the envelope's field is for a job that *ran*";
  EXPECT_EQ(dataOf(body), "{\"loggedInAs\":\"guest\",\"needed\":\"read-only\"}");
  EXPECT_EQ(mesh.requestsOf(mm::kReqTypeGetTelemetry), 0) << "nothing is sent on a session below the class";
  EXPECT_EQ(transactionsOf(body), 1) << "the login, and no request after it";
}

// A `get` list is admin's - `onPeerDataRecv` drops a text message from anybody below admin - and
// this board refuses an `acl`-class `config.read` at the claim, before any login, which is what
// `canRun` has done since task p1.2-10 and what the server's `JobTypes.CredentialClasses` agrees
// with (`ConfigRead => [Admin]`). At **admin**, where this type is asked for, a login answered at
// guest is the below-class refusal it always was: a wrong admin password, not a missing entry.
TEST_F(RunnerTest, AConfigReadAfterTheSameLoginIsStillRefusedAtEitherClass) {
  mesh.setGuestPassword("");
  const std::string atAcl = run(fake::Job(25179, "config.read")
                                    .atClass("acl")
                                    .leasedUntil(kLease)
                                    .withPayload("{\"keys\":[\"name\"]}"));
  EXPECT_EQ(outcomeOf(atAcl), "unsupported") << "refused at the claim, before any login";
  EXPECT_EQ(transactionsOf(atAcl), 0);
  EXPECT_EQ(loggedInAsOf(atAcl), "");

  mesh.setGuestPassword("the-guest-one");
  const std::string atAdmin = run(fake::Job(25180, "config.read")
                                      .atClass("admin")
                                      .leasedUntil(kLease)
                                      .withAdminPassword("the-guest-one")
                                      .withPayload("{\"keys\":[\"name\"]}"));
  EXPECT_EQ(outcomeOf(atAdmin), "unauthorized");
  EXPECT_EQ(loggedInAsOf(atAdmin), "");
  EXPECT_EQ(dataOf(atAdmin), "{\"loggedInAs\":\"guest\",\"needed\":\"admin\"}");
  EXPECT_EQ(mesh.cliLines(), 0);
}

// A grouped claim - two jobs, one login - where the second is one that must still be refused.
// The guest session the first job ran on is **invisible** to the second (`SessionStore::get` hands
// out a session only when its role satisfies the class asked for), so the `telemetry` logs in
// afresh and is refused on its own merits. Two logins where a pair at the class it asked for
// costs one: the price of the reading being kept.
TEST_F(RunnerTest, AGroupedPairWhoseLoginWasAnsweredAtGuestRunsTheReadAndRefusesTheRest) {
  mesh.setGuestPassword("");
  mesh.setNeighbours({fake::NeighbourEntry{repeater(), 60u, 24}});
  server.queue({fake::Job(25181, "neighbours").atClass("acl").leasedUntil(kLease).groupedWith(25182).json(),
                fake::Job(25182, "telemetry").atClass("acl").leasedUntil(kLease).groupedWith(25181).json()});

  EXPECT_EQ(runner.claimAndRun(), 2);
  ASSERT_EQ(server.results().size(), 2u);
  const std::string read = server.results()[0].body;
  const std::string refused = server.results()[1].body;

  EXPECT_EQ(outcomeOf(read), "ok");
  EXPECT_EQ(loggedInAsOf(read), "guest");
  EXPECT_EQ(outcomeOf(refused), "unauthorized");
  EXPECT_EQ(loggedInAsOf(refused), "");
  EXPECT_EQ(dataOf(refused), "{\"loggedInAs\":\"guest\",\"needed\":\"read-only\"}");
  EXPECT_EQ(mesh.logins(), 2) << "the session kept at guest is invisible to the class that asked for more";
  EXPECT_EQ(mesh.requestsOf(mm::kReqTypeGetNeighbours), 1);
  EXPECT_EQ(mesh.requestsOf(mm::kReqTypeGetTelemetry), 0);
  EXPECT_EQ(logOf(refused).find("session reused"), std::string::npos) << refused;
}

// And the session is not held above its level for a *later* read either: a second `neighbours`
// job for the same repeater finds no session it may use, logs in again, and is answered guest
// again - which is the rule of task p3.5-41 unchanged, and the one thing this task must not
// loosen. What the guest session *is* good for is a guest-class job.
TEST_F(RunnerTest, TheSessionKeptAtGuestIsNeverHandedToAJobOfTheClassThatAskedForMore) {
  mesh.setGuestPassword("");
  mesh.setNeighbours({fake::NeighbourEntry{repeater(), 60u, 24}});
  const std::string first = run(fake::Job(25183, "neighbours").atClass("acl").leasedUntil(kLease));
  ASSERT_EQ(outcomeOf(first), "ok");
  ASSERT_EQ(mesh.logins(), 1);

  const std::string second = run(fake::Job(25184, "neighbours").atClass("acl").leasedUntil(kLease));
  EXPECT_EQ(outcomeOf(second), "ok");
  EXPECT_EQ(loggedInAsOf(second), "guest");
  EXPECT_EQ(mesh.logins(), 2) << "a fresh login, judged on its own merits";
  EXPECT_EQ(logOf(second).find("session reused"), std::string::npos) << second;

  // The same session serves a guest-class read, which is the class it can carry.
  const std::string atGuest = run(fake::Job(25185, "neighbours").atClass("guest").leasedUntil(kLease));
  EXPECT_EQ(outcomeOf(atGuest), "ok");
  EXPECT_EQ(loggedInAsOf(atGuest), "") << "a guest answer is not below the class a guest job asked for";
  EXPECT_EQ(mesh.logins(), 2) << "the guest session was reused";
  EXPECT_NE(logOf(atGuest).find("session reused"), std::string::npos) << atGuest;
}

TEST_F(RunnerTest, ASilenceRightAfterAnAnsweredBlankLoginIsReportedAsTheRefusalItIs) {
  // The rotation probe (EXIT-NODES §7, "One silence is reported as a refusal all the same"): the
  // `new` candidate is silent, the blank login after the first try is answered because our key is
  // in the ACL, and the second and the third try are silent again.
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body = run(fake::Job(12397, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("not-the-admin-one")
                                   .withCandidate("new")
                                   .withPayload("{\"command\":\"set tx 20\"}"));

  EXPECT_EQ(outcomeOf(body), "unauthorized");
  EXPECT_EQ(transactionsOf(body), 4) << "three tries and the blank login after the first of them";
  EXPECT_EQ(dataOf(body), "{\"reason\":\"silentAfterReachable\",\"probeAnsweredAs\":\"read-only\"}");
  EXPECT_NE(logOf(body).find("answered a blank login at read-only"), std::string::npos) << body;
}

// ---------------------------------------------------------------------------------------------
// Only a login reply answers a login (task p1.10-47; meshmaster.dk's task p4.32-186)
//
// A login reply carries the repeater's own clock and no tag of ours, so a login is awaited with
// tag 0 and - until this task - whatever the peer sent next was its answer. On a job whose
// request had just timed out that is the request's **late** reply, and it is how ten working ACL
// associations were parked on meshmaster.dk on 12 November 2026 as *the ACL entry is gone*. These
// walk the sequence of those job logs with the reply arriving where it arrived: during the
// re-login's wait.

TEST_F(RunnerTest, ALateRequestReplyDuringTheReLoginIsDroppedAndTheJobRunsOn) {
  mesh.grant(self(), mm::kPermReadOnly);
  // The first job opens the session, as the field's job 24142 had one 147 s old.
  run(fake::Job(24141, "status").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));
  ASSERT_EQ(mesh.logins(), 1);
  mesh.forgetSends();

  // The second finds it live, and its request is answered **late**: past its own wait, during the
  // wait of the login that follows it.
  mesh.deliverTheNextReplyLate(1);
  const std::string body =
      run(fake::Job(24142, "status").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(loggedInAsOf(body), "") << "the login was answered at the class the job asked for";
  EXPECT_EQ(mesh.logins(), 1) << "one re-login, answered";
  const std::vector<fake::Send>& sends = mesh.sends();
  ASSERT_EQ(sends.size(), 4u) << "the status request twice, the login between them, and the owner info after";
  EXPECT_EQ(sends[0].kindName(), std::string("request")) << "the first try, on the reused session";
  EXPECT_EQ(sends[1].kindName(), std::string("login"));
  EXPECT_EQ(sends[2].kindName(), std::string("request"));
  EXPECT_TRUE(sends[2].answered);
  EXPECT_EQ(sends[3].reqType, mm::kReqTypeGetOwnerInfo);
  const std::string log = logOf(body);
  EXPECT_NE(log.find("no reply on a reused session: logging in again once"), std::string::npos) << log;
  EXPECT_NE(log.find("the late reply to a request this job sent arrived instead"), std::string::npos) << log;
  EXPECT_NE(log.find("logged in as read-only"), std::string::npos) << log;
  EXPECT_EQ(log.find("refused"), std::string::npos) << "nothing refused anything: " << log;
}

TEST_F(RunnerTest, ALateRequestReplyAndNoLoginReplyAtAllIsWhatASilenceGives) {
  mesh.grant(self(), mm::kPermReadOnly);
  run(fake::Job(21782, "status").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));
  mesh.forgetSends();

  // The late reply arrives during the re-login's wait and is dropped; nothing answers any try.
  mesh.deliverTheNextReplyLate(1);
  mesh.beSilentToTheNextLogins(3);
  const std::string body =
      run(fake::Job(21783, "status").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(body), "unreachable") << "what a silence gives, and never `unauthorized`: " << body;
  EXPECT_EQ(dataOf(body), "") << "no verdict about this exit node's ACL entry";
  EXPECT_EQ(failedAtOf(body), "login") << body;
  EXPECT_EQ(mesh.logins(), 3) << "the three tries of the login sequence, as for any silence";
  const std::string log = logOf(body);
  EXPECT_NE(log.find("the late reply to a request this job sent arrived instead"), std::string::npos) << log;
  EXPECT_EQ(log.find("refused"), std::string::npos) << log;
}

// The reply a parse cannot catch: a neighbour page of a repeater with **no neighbours** is
// `total(i16)` and `returned(i16)`, four zero bytes, which `parseLoginReply` reads as *login ok,
// permissions 0* - and an `acl`-class `neighbours` whose login was answered at guest now runs at
// guest and says so (task p4.30-180). So without the tag this page would arrive as a true-looking
// *logged in as guest*, and the result would tell meshmaster.dk the ACL entry was gone.
TEST_F(RunnerTest, AnEmptyNeighbourPageArrivingLateIsDroppedByItsTagAndNotReadAsGuest) {
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.setNeighbours({});
  run(fake::Job(19064, "status").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));
  mesh.forgetSends();

  mesh.deliverTheNextReplyLate(1);
  const std::string body =
      run(fake::Job(19065, "neighbours").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(loggedInAsOf(body), "") << "the page is not a login reply, so no tier was ever granted by one";
  EXPECT_NE(logOf(body).find("the late reply to a request this job sent arrived instead"), std::string::npos) << body;
  EXPECT_NE(logOf(body).find("logged in as read-only"), std::string::npos) << body;
  EXPECT_EQ(logOf(body).find("logged in as guest"), std::string::npos) << body;
  EXPECT_EQ(dataOf(body), "{\"neighbours\":[],\"total\":0}") << "and the page itself is the reading: " << body;
}

// The rotation probe's blank login (task p1.3-13): a late reply reaching it must not make it
// *answered*, and least of all *refused* - the word is gone, and `probeAnsweredAs` could never be
// one again. Were it taken for an answer, the silence that follows would be reported to
// meshmaster.dk as the new candidate refused, and the row's fallback spent.
TEST_F(RunnerTest, TheReachabilityProbeIsNotAnsweredByALateReplyToSomethingElse) {
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.answerTheNextLoginWithSomethingElse(1);
  mesh.deliverTheNextReplyLate(1);   // and that response arrives during the probe's wait
  mesh.beSilentToTheNextLogins(3);   // the probe, the second try and the third hear nothing
  const std::string body = run(fake::Job(12399, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("not-the-admin-one")
                                   .withCandidate("new")
                                   .withPayload("{\"command\":\"set tx 20\"}"));

  EXPECT_EQ(outcomeOf(body), "unreachable") << "nothing was learned about the candidate: " << body;
  EXPECT_EQ(dataOf(body), "") << "no LoginSilentResult, because the probe was not answered";
  EXPECT_EQ(mesh.logins(), 4) << "the three tries and the blank login after the first of them";
  EXPECT_EQ(transactionsOf(body), 4);
  const std::string log = logOf(body);
  EXPECT_NE(log.find("reachability probe (blank login): a reply that is not a login reply arrived instead"),
            std::string::npos)
      << log;
  EXPECT_EQ(log.find("answered a blank login"), std::string::npos) << log;
  EXPECT_EQ(log.find("refused"), std::string::npos) << log;
}

// The discover's logins (tasks p3.5-39 to 41): a response that is not a login reply used to be
// `Refused`, which the discover reports as a path learned and an admin job that would fail at the
// same login. Now it is dropped, the direct login is a silence, and the flooded one follows.
TEST_F(RunnerTest, TheDiscoversLoginIsNotRefusedByAResponseThatIsNotALoginReply) {
  mesh.setReturnPath({0x11, 0x22}, 2);
  mesh.answerTheNextLoginWithSomethingElse(1);
  const std::string body = run(fake::Job(12353, "discover")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .alongPath({"aabb"}));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.logins(), 2) << "the direct login was not answered, so the flooded one went out";
  const std::string data = dataOf(body);
  EXPECT_TRUE(fake::followsShapeOf(data, fake::contract("DiscoverResult"))) << data;
  EXPECT_NE(data.find("\"loggedInAs\":\"admin\""), std::string::npos)
      << "the session the second login opened, not a refusal: " << data;
  EXPECT_NE(data.find("\"hops\":[\"1122\"]"), std::string::npos) << "the path the flooded reply taught: " << data;
  const std::string log = logOf(body);
  EXPECT_NE(log.find("a reply that is not a login reply arrived instead"), std::string::npos) << log;
  EXPECT_EQ(log.find("refused"), std::string::npos) << log;
}

// ---------------------------------------------------------------------------------------------
// `failedAt`: where a failed job failed (task p1.7-28; meshmaster.dk's task p4.17-136)
//
// `unreachable` is two different things - a login nobody answered, which on stock firmware is
// also a wrong password, and a request lost twice after a login that *was* answered - and the
// page that says *the stored guest password is probably wrong* must say it for the first alone.
// So every failed result names its step, and a result that asked the repeater for nothing names
// none: a trace logs in to nobody, and a job that never went on the air has no step to name.
// One test per credential class, which is what decides whether there is a login at all.

// `none`, the trace's class: it logs in to nobody, so there is no step to name however it ends.
TEST_F(RunnerTest, ATraceCarriesNoFailedAtHoweverItEnds) {
  const std::string ok = run(fake::Job(12420, "trace").atClass("none").leasedUntil(kLease));
  EXPECT_EQ(outcomeOf(ok), "ok");
  EXPECT_EQ(failedAtOf(ok), "") << ok;

  mesh.beSilentAlways();
  const std::string lost = run(fake::Job(12421, "trace").atClass("none").leasedUntil(kLease));
  EXPECT_EQ(outcomeOf(lost), "unreachable");
  EXPECT_EQ(mesh.logins(), 0) << "a trace asks nobody for a session (§7)";
  EXPECT_EQ(failedAtOf(lost), "") << "a job with no login has no step to name: " << lost;
}

// `guest`: the case the field exists for. Two silent logins, nothing after them - and the server
// may tell the owner that the stored guest password is the thing to look at.
TEST_F(RunnerTest, AGuestLoginNobodyAnsweredIsFailedAtTheLogin) {
  mesh.setGuestPassword("the-guest-one");
  mesh.beSilentAlways();
  const std::string body = run(fake::Job(12422, "status")
                                   .atClass("guest")
                                   .leasedUntil(kLease)
                                   .withGuestPassword("the-guest-one")
                                   .withPayload("{\"version\":false}"));

  EXPECT_EQ(outcomeOf(body), "unreachable");
  EXPECT_EQ(mesh.logins(), 3) << "the three tries of the login sequence";
  EXPECT_EQ(failedAtOf(body), "login") << body;
  // And it is the failed fixture's shape: the one field an `ok` result never carries, last.
  EXPECT_TRUE(fake::followsShapeOf(body, fake::withTheLastMembers(fake::contract("JobResultReportFailed")))) << body;
}

// `acl`, the class of this exit node's own key: a response to the login that is not a login reply
// is dropped (task p1.10-47), so the job fails at the login as a silence does - the field says
// where, not why, and the outcome is no longer the `unauthorized` this test asserted before.
TEST_F(RunnerTest, AnAclLoginAnsweredWithSomethingElseIsFailedAtTheLoginAsASilenceIs) {
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.answerTheNextLoginWithSomethingElse(1);
  mesh.beSilentToTheNextLogins(2);  // and nothing behind it, so the job ends at its login
  const std::string body =
      run(fake::Job(12423, "status").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(body), "unreachable");
  EXPECT_EQ(mesh.logins(), 3) << "the drop did not end the wait, so there is a second try and a third";
  EXPECT_EQ(failedAtOf(body), "login") << body;
}

// `admin`: the login was answered and the line after it was not. Nothing about any password, and
// nothing else either: task p1.33-96 sent the line that ends a region load after that silence, in
// case the line nobody answered had been read as a region name, and since task p1.36-102 it does
// not. A job is its own packet: the only lines it sends are the ones it was claimed for, and what
// a silence leaves open is settled by the claim that says `closeRegionLoad`, not by a guess.
TEST_F(RunnerTest, AnAdminRequestLostAfterAnAnsweredLoginIsFailedAtTheRequest) {
  mesh.silenceLine("set tx 20");  // the repeater is on the air and this line is never answered
  const std::string body = run(fake::Job(12424, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"command\":\"set tx 20\"}"));

  EXPECT_EQ(outcomeOf(body), "unreachable");
  EXPECT_EQ(mesh.logins(), 1) << "the login was answered";
  EXPECT_EQ(mesh.cliLines(), 1) << "the job's own line, sent once and never retried, and nothing after it";
  EXPECT_EQ(mesh.timesSent("set tx 20"), 1) << "a CLI line of a job that logs in is sent once and never retried";
  EXPECT_EQ(mesh.timesSent(" "), 0) << "no closing line is guessed at after a silence";
  EXPECT_EQ(regionLoadOf(body), "") << "nothing was claimed about a region load, so nothing is said: " << body;
  EXPECT_EQ(failedAtOf(body), "request") << body;
}

// And the one that is both, in that order: a reused session, a request that got no answer, a
// login again that got none either. The job ended at a login, so that is what it names - which
// is why the stage is set at every attempt and not once at the start of the request.
TEST_F(RunnerTest, ARequestThatCouldNotLogInAgainIsFailedAtTheLoginAfterAll) {
  mesh.grant(self(), mm::kPermReadOnly);
  run(fake::Job(12425, "status")
          .atClass("acl")
          .leasedUntil(kLease)
          .withAclLevel(mm::kPermReadOnly)
          .withPayload("{\"version\":false}"));
  ASSERT_EQ(mesh.logins(), 1);

  mesh.beSilentAlways();  // the repeater goes off the air under the second job
  const std::string body = run(fake::Job(12426, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withPayload("{\"version\":false}"));

  EXPECT_EQ(outcomeOf(body), "unreachable");
  EXPECT_NE(logOf(body).find("no reply on a reused session: logging in again once"), std::string::npos) << body;
  EXPECT_EQ(failedAtOf(body), "login") << body;
}

// A job that never went on the air names no step, whatever its class: there was no login to go
// unanswered, and `failedAt: login` on it would point an owner at a password for a packet nobody
// sent. The lease that had already run out is the case with a class that is not `none`.
TEST_F(RunnerTest, AJobThatSentNothingCarriesNoFailedAt) {
  const std::string body =
      run(fake::Job(12427, "status").atClass("acl").leasedUntil(kNow - 1).withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(body), "timeout");
  EXPECT_EQ(mesh.sendCount(), 0);
  EXPECT_EQ(failedAtOf(body), "") << body;
  EXPECT_TRUE(fake::followsShapeOf(body, fake::withTheLastMembers(fake::contract("JobResultReport")))) << body;
}

// An `ok` result never carries it - the fixtures' own README says so, which is why
// JobResultReport.json is the ok result it always was and the failed one is a file of its own.
TEST_F(RunnerTest, AnOkResultCarriesNoFailedAt) {
  mesh.setGuestPassword("the-guest-one");
  const std::string body = run(fake::Job(12428, "status")
                                   .atClass("guest")
                                   .leasedUntil(kLease)
                                   .withGuestPassword("the-guest-one")
                                   .withPayload("{\"version\":false}"));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(failedAtOf(body), "") << body;
  // The login this job made puts the clock pair on the envelope (meshmaster.dk's task p4.37-210),
  // which is `JobResultReportWithClock.json`'s shape.
  EXPECT_TRUE(fake::followsShapeOf(body, fake::withTheLastMembers(fake::contract("JobResultReportWithClock")))) << body;
}

// The two words are the server's `JobFailedAt`, read out of the fixture rather than typed here:
// a rename in meshmaster.dk moves that file and fails this.
TEST(FailedAt, TheTwoWordsAreTheOnesTheFixtureCarries) {
  const std::string failed = fake::contract("JobResultReportFailed");
  EXPECT_NE(failed.find(std::string("\"failedAt\":\"") + mm::kFailedAtLogin + "\""), std::string::npos) << failed;
  EXPECT_STREQ("login", mm::kFailedAtLogin);
  EXPECT_STREQ("request", mm::kFailedAtRequest);
  // And the ok fixture has neither word: the member is the one an ok result never carries.
  EXPECT_EQ(fake::contract("JobResultReport").find("failedAt"), std::string::npos);
}

// ---------------------------------------------------------------------------------------------
// The clock a login showed (meshmaster.dk's task p4.37-210; API §3, EXIT-NODES §7)
//
// A login reply begins with four bytes of the repeater's own clock - `MeshReply::tag`, which
// this firmware has always read and always thrown away. Since this task a job that made a login
// of its own and was answered reports that number and this board's own time at the same moment,
// as `repeaterClockS` and `agentClockS`, and meshmaster.dk stores the difference. **Two numbers
// and no arithmetic here.** The tests below are the one rule and its three absences, plus the
// one reply that must never be taken for a clock.

TEST_F(RunnerTest, AJobThatLoggedInReportsTheRepeatersClockAndThisBoardsOwn) {
  mesh.setGuestPassword("gu3st-pass");
  mesh.setRepeaterClock(kNow - 600);  // ten minutes behind this board
  const std::string body = run(fake::Job(25190, "status")
                                   .atClass("guest")
                                   .leasedUntil(kLease)
                                   .withGuestPassword("gu3st-pass")
                                   .withPayload("{\"version\":false}"));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(mesh.logins(), 1);
  // The reply's own four bytes, verbatim: `getCurrentTimeUnique` hands out the repeater's second
  // itself for the first reply of a second, and this is the first login of this job.
  EXPECT_EQ(repeaterClockOf(body), std::to_string(kNow - 600)) << body;
  // And this board's clock, read at the moment that reply came back: after the job began and not
  // after it ended.
  const uint32_t ours = static_cast<uint32_t>(std::atoll(agentClockOf(body).c_str()));
  EXPECT_GE(ours, kNow) << body;
  EXPECT_LE(ours, platform.clock().now()) << body;
  // The envelope's shape is the fixture's, with the pair last of all.
  EXPECT_TRUE(fake::followsShapeOf(body, fake::withTheLastMembers(fake::contract("JobResultReportWithClock")))) << body;
  // The difference is said on the **console**, for a bench, and nowhere else: nothing worked out
  // from the two numbers travels in the result, and the job's own log - 2 048 bytes, whole
  // entries falling off the front - is left for what the job did.
  EXPECT_TRUE(fake::LogCapture::the().holds("the repeater's clock says " + std::to_string(kNow - 600)));
  EXPECT_TRUE(fake::LogCapture::the().holds(" s behind; both go in the result"));
  EXPECT_EQ(logOf(body).find("the repeater's clock says"), std::string::npos)
      << "the job's log is not where this goes: " << logOf(body);
}

// Whatever the outcome, as `loggedInAs` is: a login that was answered said what time the
// repeater thought it was, and a request lost after it does not unsay it.
TEST_F(RunnerTest, ARequestLostAfterAnAnsweredLoginStillReportsTheClock) {
  mesh.setRepeaterClock(kNow + 3600);  // an hour ahead, which is the reading this exists to see
  mesh.silenceLine("set tx 20");
  const std::string body = run(fake::Job(25191, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"command\":\"set tx 20\"}"));

  EXPECT_EQ(outcomeOf(body), "unreachable");
  EXPECT_EQ(failedAtOf(body), "request") << body;
  EXPECT_EQ(repeaterClockOf(body), std::to_string(kNow + 3600)) << body;
  EXPECT_FALSE(agentClockOf(body).empty()) << "together or not at all: " << body;
}

// The discover's own login is a login of this job's, and its reply is the one the path is learned
// from - so a discover reports the clock like any other job (deliverable 3).
TEST_F(RunnerTest, TheDiscoversLoginReportsTheClockToo) {
  mesh.setGuestPassword("gu3st-pass");
  mesh.setRepeaterClock(kNow - 99);
  mesh.setReturnPath({0x11, 0x22, 0x33, 0x44}, 2);
  const std::string body = run(fake::Job(25192, "discover")
                                   .atClass("guest")
                                   .leasedUntil(kLease)
                                   .withGuestPassword("gu3st-pass")
                                   .withNoPath());

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(mesh.logins(), 1);
  EXPECT_EQ(repeaterClockOf(body), std::to_string(kNow - 99)) << body;
}

// **A job that made no login of its own reports none.** The second job finds the session the
// first opened, sends its request on it and never asks the repeater what time it is - so there
// is nothing to report, and the first job's reading is not repeated as though it were this
// job's.
TEST_F(RunnerTest, AJobThatReusedASessionReportsNoClock) {
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string first =
      run(fake::Job(25193, "status").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));
  ASSERT_EQ(mesh.logins(), 1);
  ASSERT_FALSE(repeaterClockOf(first).empty()) << first;

  const std::string second =
      run(fake::Job(25194, "status").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(second), "ok");
  EXPECT_EQ(mesh.logins(), 1) << "the session was reused, so no login went out";
  EXPECT_NE(logOf(second).find("session reused"), std::string::npos) << second;
  EXPECT_EQ(repeaterClockOf(second), "") << second;
  EXPECT_EQ(agentClockOf(second), "") << second;
  // And the shape of a result with neither member is still the fixture's.
  EXPECT_TRUE(fake::followsShapeOf(second, fake::withTheLastMembers(fake::contract("JobResultReportWithClock")))) << second;
}

// **A job through the local door reports none.** The door at this end answers the login itself
// (task p1.10-41), so the four bytes are no repeater's clock and the repeater behind the door was
// never asked what time it thinks it is.
TEST_F(RunnerTest, AJobThroughTheLocalDoorReportsNoClock) {
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.setLocalDoorKey(repeater());
  const std::string body = run(fake::Job(25195, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withPayload("{\"version\":false}"));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(transactionsOf(body), 0) << "none of it was on the air";
  EXPECT_EQ(repeaterClockOf(body), "") << body;
  EXPECT_EQ(agentClockOf(body), "") << body;
  EXPECT_TRUE(fake::LogCapture::the().holds("the door at this end answered it"));
}

// **A board whose own clock is not set reports none.** One of the pair alone is a 400 on the
// result (API §3), and a board with no time of its own has no second number: the repeater's
// reading would be worth nothing without something to hold it against.
TEST_F(RunnerTest, ABoardWithNoClockOfItsOwnReportsNeitherNumber) {
  platform.fakeClock().unset();
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body = run(fake::Job(25196, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withPayload("{\"version\":false}"));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(mesh.logins(), 1) << "the login went out and was answered";
  EXPECT_EQ(repeaterClockOf(body), "") << body;
  EXPECT_EQ(agentClockOf(body), "") << body;
  EXPECT_TRUE(fake::LogCapture::the().holds("this board's own clock is not set"));
}

// **Nor does a board whose time is kept across a reset and not yet the network's** (task
// p1.39-108). The server shows the difference of the pair as the repeater's, so an unchecked
// clock on this side would be read as a repeater that is out - the one job still runs.
TEST_F(RunnerTest, ABoardWhoseTimeIsNotYetTheNetworksReportsNeitherNumber) {
  platform.fakeClock().setFromRtc(kNow + 3600);
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body = run(fake::Job(25197, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease + 7200)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withPayload("{\"version\":false}"));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(mesh.logins(), 1) << "the login went out and was answered";
  EXPECT_EQ(repeaterClockOf(body), "") << body;
  EXPECT_EQ(agentClockOf(body), "") << body;
  EXPECT_TRUE(fake::LogCapture::the().holds("this board's own clock is not set from the network (rtc)"));
}

// **The late reply task p1.10-47 drops is never taken for the clock.** The field's job 24142:
// a session 147 s old, a request answered past its own wait, and that answer arriving during the
// wait of the login that follows. A request's reply is stamped with the tag *this board* drew,
// so reading it as a clock would report this board's own number back as the repeater's - which
// would make a repeater that is ten minutes out look perfect.
TEST_F(RunnerTest, ALateRequestReplyIsNotTakenForTheRepeatersClock) {
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.setRepeaterClock(kNow - 600);
  run(fake::Job(25197, "status").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));
  ASSERT_EQ(mesh.logins(), 1);
  mesh.forgetSends();

  mesh.deliverTheNextReplyLate(1);
  const std::string body =
      run(fake::Job(25198, "status").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_NE(logOf(body).find("the late reply to a request this job sent arrived instead"), std::string::npos) << body;
  // The re-login's own reply, which is the repeater's clock one second on from the first job's
  // reading (`getCurrentTimeUnique` never hands the same second out twice) - and never the tag of
  // the request that arrived late, which is a number of this board's own series above `kNow`.
  const uint32_t reported = static_cast<uint32_t>(std::atoll(repeaterClockOf(body).c_str()));
  EXPECT_GE(reported, kNow - 600);
  EXPECT_LT(reported, kNow - 500) << "a reply of this board's own series was read as the clock: " << body;
}

TEST_F(RunnerTest, AnUnknownTypeIsUnsupportedAtNoTransaction) {
  const std::string body = run(fake::Job(12398, "walter.sleep").atClass("none").leasedUntil(kLease));

  EXPECT_EQ(outcomeOf(body), "unsupported");
  EXPECT_EQ(transactionsOf(body), 0);
  EXPECT_EQ(mesh.sendCount(), 0);
  EXPECT_NE(logOf(body).find("no handler for job type 'walter.sleep' in this firmware"), std::string::npos);
}

TEST_F(RunnerTest, TheCredentialBytesAreZeroAfterTheJob) {
  const std::string body = run(fake::Job(12399, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withNewPassword("n3w-adm1n-pass")
                                   .withPayload("{\"command\":\"set tx 20\"}"));
  EXPECT_EQ(outcomeOf(body), "ok");

  // The claim's own buffer, as the runner handed it to the server: read back after the job.
  ASSERT_NE(server.claimed(), nullptr);
  ASSERT_GE(server.claimedCount(), 1);
  for (int i = 0; i < mm::kClaimMax; i++) {
    EXPECT_TRUE(server.claimed()[i].credential.isWiped())
        << "slot " << i << " still holds credential bytes after the job";
  }
}

TEST_F(RunnerTest, OneSendPerCommandTheMinimumGapAndThePerMinuteCapAreHeldByTheClock) {
  // The conservative default of EXIT-NODES §8: two transactions a minute, twenty seconds apart.
  setBudget(mm::kDefaultMaxTransactionsPerMinute, mm::kDefaultMinGapSeconds);
  const std::string body = run(fake::Job(12400, "config.read")
                                   .atClass("admin")
                                   .leasedUntil(kNow + 1800)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"keys\":[\"name\",\"tx\",\"repeat\"]}"));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(transactionsOf(body), 6) << "the login, three gets, ver and board";
  // One send per command, whatever the pace.
  EXPECT_EQ(mesh.timesSent("get name"), 1);
  EXPECT_EQ(mesh.timesSent("get tx"), 1);
  EXPECT_EQ(mesh.timesSent("get repeat"), 1);
  // The gap and the cap, measured on the fake clock's record and not promised.
  for (uint32_t gap : mesh.gapsMs()) {
    EXPECT_GE(gap, mm::kDefaultMinGapSeconds * 1000u) << "two transactions closer than the minimum gap";
  }
  EXPECT_LE(mesh.mostInAnyMinute(), mm::kDefaultMaxTransactionsPerMinute)
      << "more transactions in a minute than the budget allows";
  EXPECT_GE(platform.millis(), 5u * mm::kDefaultMinGapSeconds * 1000u) << "the waits really happened";
  EXPECT_NE(logOf(body).find("waiting 20 s for the airtime budget"), std::string::npos) << body;
}

// ---- the local door (task p1.10-40) ----------------------------------------------------------
//
// A mesh that answers for the repeater **without the air** (IMesh::answersLocally) - the
// repeater-v2 unit's Walter, whose own radio is on a UART - neither waits for the airtime budget
// nor spends it. The three tests below are the pacing, the same job on the air for comparison,
// and the slot accounting between them.

TEST_F(RunnerTest, A34LineReadThroughTheLocalDoorWaitsForNoBudgetAndSpendsNone) {
  // The conservative default of EXIT-NODES §8, which is what the unit's own budget was on
  // 7 November 2026: two transactions a minute, twenty seconds apart.
  setBudget(mm::kDefaultMaxTransactionsPerMinute, mm::kDefaultMinGapSeconds);
  mesh.setAnswersLocally(true);
  // A local job logs in with **no material at any class** (task p1.10-41), so the admin session
  // this read needs comes from the empty login: the real door answers that at admin by itself,
  // and this fake is a stock repeater, which answers it at the level its ACL holds this board's
  // key at. The claim's password is still here, and still goes nowhere.
  mesh.grant(self(), mm::kPermAdmin);
  const std::string body = run(fake::Job(12404, "config.read")
                                   .atClass("admin")
                                   .leasedUntil(kNow + 1800)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload(thirtyKeyPayload()));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(mesh.loginsWithMaterial(), 0) << "the door is answered by the board: nothing was sent to log in with";
  EXPECT_EQ(mesh.sendCount(), kThirtyKeyRead)
      << "the login, twenty-eight gets, the two region commands, ver, board and the access list";
  // A transaction is an exchange with a repeater **over the mesh** (EXIT-NODES §7), and none of
  // these was one, so the figure meshmaster.dk prices the air by counts none of them.
  EXPECT_EQ(transactionsOf(body), 0);
  EXPECT_EQ(runner.gate().transmissions(), 0u) << "and the gate was never told a slot was taken";
  EXPECT_EQ(runner.gate().totalWaitMs(), 0u) << "nor asked for one";
  EXPECT_EQ(logOf(body).find("waiting"), std::string::npos) << body;
  // (The job's own *the air is not used* line is the first entry of a log of thirty-four, which
  // a kilobyte does not hold - task p1.10-38 drops whole entries from the front when it fills -
  // so it is asserted on the short local job of the third test instead.)
  // No idle longer than a reply wait: the longest gap between two sends is the fake's flooded
  // reply latency, which is well under both the reply wait (perHopMs x 4, 16 s at the claim's
  // defaults) and the budget's twenty-second gap. On the Walter it was a 40 s idle here that
  // outlived the 30 s task watchdog.
  for (uint32_t gap : mesh.gapsMs()) {
    EXPECT_LT(gap, 3000u) << "a gap this long is a wait for something, and nothing here waits";
  }
  // The whole read, against the sixteen-odd minutes the next test measures for the same job.
  EXPECT_LT(platform.millis(), 60u * 1000u);
}

TEST_F(RunnerTest, TheSame34LineReadOnAMeshThatIsOnTheAirStillWaitsAsItDid) {
  setBudget(mm::kDefaultMaxTransactionsPerMinute, mm::kDefaultMinGapSeconds);
  const std::string body = run(fake::Job(12405, "config.read")
                                   .atClass("admin")
                                   .leasedUntil(kNow + 1800)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload(thirtyKeyPayload()));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(mesh.sendCount(), kThirtyKeyRead);
  EXPECT_EQ(transactionsOf(body), kThirtyKeyRead);
  EXPECT_EQ(runner.gate().transmissions(), static_cast<uint32_t>(kThirtyKeyRead));
  for (uint32_t gap : mesh.gapsMs()) {
    EXPECT_GE(gap, mm::kDefaultMinGapSeconds * 1000u) << "two transactions closer than the minimum gap";
  }
  EXPECT_LE(mesh.mostInAnyMinute(), mm::kDefaultMaxTransactionsPerMinute);
  // Two a minute for thirty-four of them: sixteen minutes of waiting, which is what the budget
  // is for when the air is really being used.
  EXPECT_GE(platform.millis(), 16u * 60u * 1000u);
  EXPECT_NE(logOf(body).find("waiting 20 s for the airtime budget"), std::string::npos) << body;
}

TEST_F(RunnerTest, ALocalJobLeavesTheNextJobOnTheAirNoFreeSlot) {
  setBudget(mm::kDefaultMaxTransactionsPerMinute, mm::kDefaultMinGapSeconds);
  mesh.grant(self(), mm::kPermReadOnly);

  // One job on the air first: a login and a status request, which fills the minute.
  run(fake::Job(12406, "status")
          .atClass("acl")
          .leasedUntil(kNow + 1800)
          .withAclLevel(mm::kPermReadOnly)
          .withPayload("{\"version\":false}"));
  ASSERT_EQ(runner.gate().transmissions(), 2u);
  const uint32_t airSpentAt = platform.millis();
  // What that job waited for its own second slot: the gate's totals are cumulative, and the
  // local job's share of them must be nothing.
  const uint32_t waitedForTheAir = runner.gate().totalWaitMs();
  ASSERT_GT(waitedForTheAir, 0u);
  mesh.forgetSends();

  // Then a local one. It reuses the session, so on the air it would have been one transaction;
  // through the local door it is none, it waits for nothing, and the gate hears nothing of it.
  mesh.setAnswersLocally(true);
  const std::string local = run(fake::Job(12407, "status")
                                    .atClass("acl")
                                    .leasedUntil(kNow + 1800)
                                    .withAclLevel(mm::kPermReadOnly)
                                    .withPayload("{\"version\":false}"));
  EXPECT_EQ(outcomeOf(local), "ok");
  EXPECT_EQ(transactionsOf(local), 0);
  EXPECT_EQ(runner.gate().transmissions(), 2u) << "a local job takes no slot from the job after it";
  EXPECT_EQ(runner.gate().totalWaitMs(), waitedForTheAir) << "and asks the gate for none of its own";
  EXPECT_LT(platform.millis() - airSpentAt, 10u * 1000u) << "so nothing of it was a wait";
  EXPECT_NE(logOf(local).find("this mesh answers for this repeater without the air"), std::string::npos) << local;
  mesh.forgetSends();

  // And it gave the next job on the air nothing either: the window still holds the two starts of
  // the first job, so this one waits until the oldest of them is a minute old - which is where
  // it would have waited with no local job in between at all.
  mesh.setAnswersLocally(false);
  const std::string body = run(fake::Job(12408, "status")
                                   .atClass("acl")
                                   .leasedUntil(kNow + 1800)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withPayload("{\"version\":false}"));
  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(transactionsOf(body), 1) << "the session is still live; the request is the transaction";
  EXPECT_EQ(runner.gate().transmissions(), 3u);
  ASSERT_FALSE(mesh.sends().empty());
  EXPECT_GE(mesh.sends().front().atMs, 60u * 1000u)
      << "the third transaction of the minute went out before the first was a minute old";
  EXPECT_NE(logOf(body).find("s for the airtime budget"), std::string::npos) << body;
}

// The door is keyed to **one** repeater on the real mesh (`LinkMesh::setOwnKey`), and both of the
// library's questions about it come off that one key (task p1.10-43): `answersLocallyFor(key)`,
// which is what a wake prices a claimed job by, and `answersLocally()`, which is what `spend`
// paces the job by once it has begun. Here they are made to disagree if they can: the same mesh,
// the same job, and the door moved from another repeater's key to this one's. This is the host's
// half of bench item 6 of report p1.10-40 - a door left open for a key that is not its own.
TEST_F(RunnerTest, TheDoorIsKeyedToARepeaterSoAJobForAnotherIsStillOnTheAir) {
  setBudget(mm::kDefaultMaxTransactionsPerMinute, mm::kDefaultMinGapSeconds);
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.setLocalDoorKey(fake::strangerKey());

  const std::string air = run(fake::Job(12420, "status")
                                  .atClass("acl")
                                  .leasedUntil(kNow + 1800)
                                  .withAclLevel(mm::kPermReadOnly)
                                  .withPayload("{\"version\":false}"));

  EXPECT_EQ(outcomeOf(air), "ok");
  EXPECT_EQ(transactionsOf(air), 2) << "a door for somebody else's repeater is no door for this job";
  EXPECT_EQ(runner.gate().transmissions(), 2u);
  EXPECT_EQ(logOf(air).find("without the air"), std::string::npos) << air;
  const uint32_t waitedForTheAir = runner.gate().totalWaitMs();
  mesh.forgetSends();

  // The door moved to this repeater's key. Nothing else about the mesh, the budget or the job
  // changes, and the same exchange is off the air: no transaction, no slot and no wait.
  mesh.setLocalDoorKey(repeater());
  const std::string local = run(fake::Job(12421, "status")
                                    .atClass("acl")
                                    .leasedUntil(kNow + 1800)
                                    .withAclLevel(mm::kPermReadOnly)
                                    .withPayload("{\"version\":false}"));

  EXPECT_EQ(outcomeOf(local), "ok");
  EXPECT_EQ(transactionsOf(local), 0);
  EXPECT_EQ(runner.gate().transmissions(), 2u) << "a local job takes no slot";
  EXPECT_EQ(runner.gate().totalWaitMs(), waitedForTheAir) << "and asks for none";
  EXPECT_NE(logOf(local).find("this mesh answers for this repeater without the air"), std::string::npos) << local;
}

// ---- no password for a local login (task p1.10-41) -------------------------------------------
//
// The same door, at its login: a job it answers needs **no material at any class**, because the
// board at the other end answers the login itself and at admin. What this is for is job 22016 of
// 7 November 2026 - a scheduled `config.read` of a unit's **own** repeater, refused by
// meshmaster.dk with *no admin password stored*, for a radio whose password is a random one
// nobody knows.

TEST_F(RunnerTest, AnAdminJobThroughTheLocalDoorRunsToItsEndWithNoPasswordAnywhere) {
  mesh.setAnswersLocally(true);
  // The real door answers any login at admin; this fake is a stock repeater and answers the
  // **empty** login at the level its ACL holds this board's key at, which is the same answer by
  // the stock route (FakeMesh::setAnswersLocally).
  mesh.grant(self(), mm::kPermAdmin);

  // The claim meshmaster.dk hands a unit for its own repeater: `admin`, and no credential at all.
  const std::string body = run(fake::Job(12409, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kNow + 1800)
                                   .withPayload("{\"command\":\"set tx 20\"}"));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.logins(), 1) << "the login went, and it was the empty one";
  EXPECT_EQ(mesh.loginsWithMaterial(), 0);
  ASSERT_EQ(mesh.lines().size(), 1u);
  EXPECT_EQ(mesh.lines()[0], "set tx 20") << "the line the job is for, once";
  EXPECT_EQ(transactionsOf(body), 0) << "none of it was on the air (task p1.10-40)";
  EXPECT_NE(logOf(body).find("answered by the board, no password needed: the empty material at class admin"),
            std::string::npos)
      << body;
  EXPECT_EQ(logOf(body).find("nothing to log in with"), std::string::npos)
      << "that is the sentence this task ended for a local job: " << body;
  EXPECT_TRUE(fake::followsShapeOf(dataOf(body), fake::contract("CliResult")));
}

TEST_F(RunnerTest, TheSameAdminJobOnTheAirWithNoPasswordIsStillUnauthorizedWithNothingSent) {
  // Not local, and nothing changes: there is no admin login without an admin password, and the
  // job is refused before anything is sent.
  mesh.grant(self(), mm::kPermAdmin);
  const std::string body = run(fake::Job(12410, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kNow + 1800)
                                   .withPayload("{\"command\":\"set tx 20\"}"));

  EXPECT_EQ(outcomeOf(body), "unauthorized") << body;
  EXPECT_EQ(mesh.sendCount(), 0) << "nothing at all went out";
  EXPECT_EQ(transactionsOf(body), 0);
  EXPECT_NE(logOf(body).find("the claim carried no admin material; nothing to log in with"), std::string::npos)
      << body;
}

TEST_F(RunnerTest, ALocalJobSendsNoPasswordTheClaimDidCarryEither) {
  mesh.setAnswersLocally(true);
  mesh.grant(self(), mm::kPermAdmin);

  // A password this repeater does not know - an older server's, or one typed for another job. If
  // it went out, the fake would answer it with the silence stock firmware answers a wrong
  // password with, and the job would come back `unreachable` after two tries. It comes back `ok`,
  // which is the proof that nothing of it was sent.
  const std::string body = run(fake::Job(12411, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kNow + 1800)
                                   .withAdminPassword("not-the-one")
                                   .withPayload("{\"command\":\"set tx 20\"}"));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.logins(), 1);
  EXPECT_EQ(mesh.loginsWithMaterial(), 0) << "the claim's password stayed where it was";
  EXPECT_EQ(body.find("not-the-one"), std::string::npos) << "and is nowhere in the result: " << body;
}

TEST_F(RunnerTest, ALocalJobThatCarriedNoLevelRestoresNothing) {
  mesh.setAnswersLocally(true);
  mesh.grant(self(), mm::kPermAdmin);

  // The restore (task p4.1-60) is gated on the **level the claim carried**, and a unit's own
  // repeater is handed none (meshmaster.dk's task p4.27-173): nothing is put back on a repeater
  // the unit *is*, and no `setperm` goes over its console.
  const std::string first = run(fake::Job(12412, "cli")
                                    .atClass("admin")
                                    .leasedUntil(kNow + 1800)
                                    .withPayload("{\"command\":\"set tx 20\"}"));
  EXPECT_EQ(outcomeOf(first), "ok") << first;
  EXPECT_EQ(mesh.cliLines(), 1) << "the job's own line and no restore after it";
  EXPECT_EQ(mesh.timesSent("setperm " + self() + " 3"), 0);
  EXPECT_EQ(logOf(first).find("the ACL entry"), std::string::npos) << first;
  EXPECT_EQ(mesh.levelOf(self()), mm::kPermAdmin) << "the ACL is as it was";
  mesh.forgetSends();

  // And the gate really is the claim's level and not the door: a local job that *does* carry one
  // is restored exactly as an over-the-air one is, because the level the server granted is the
  // level the server expects to find.
  const std::string second = run(fake::Job(12413, "cli")
                                     .atClass("admin")
                                     .leasedUntil(kNow + 1800)
                                     .withAclLevel(mm::kPermReadOnly)
                                     .withPayload("{\"command\":\"set tx 20\"}"));
  EXPECT_EQ(outcomeOf(second), "ok") << second;
  EXPECT_EQ(mesh.timesSent("setperm " + self() + " 1"), 1) << "the session's last command, as task 60 wrote it";
  EXPECT_EQ(mesh.levelOf(self()), mm::kPermReadOnly);
}

TEST_F(RunnerTest, TheLeaseRunningOutMidJobRefusesTheNextTransaction) {
  setBudget(mm::kDefaultMaxTransactionsPerMinute, mm::kDefaultMinGapSeconds);
  const std::string body = run(fake::Job(12401, "config.read")
                                   .atClass("admin")
                                   .leasedUntil(kNow + 25)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"keys\":[\"regions\",\"name\"]}"));

  EXPECT_EQ(outcomeOf(body), "timeout");
  EXPECT_EQ(transactionsOf(body), 2) << "the login and one command; the next slot was past the lease";
  EXPECT_EQ(mesh.sendCount(), 2);
  EXPECT_EQ(mesh.timesSent("get name"), 0) << "nothing goes on the air for a lease somebody else may hold";
  EXPECT_NE(logOf(body).find("the budget's next slot is past the lease"), std::string::npos) << body;
}

TEST_F(RunnerTest, ALeaseThatHadAlreadyRunOutMeansNothingIsSentAtAll) {
  const std::string body =
      run(fake::Job(12402, "status").atClass("acl").leasedUntil(kNow - 1).withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(body), "timeout");
  EXPECT_EQ(transactionsOf(body), 0);
  EXPECT_EQ(mesh.sendCount(), 0);
  EXPECT_NE(logOf(body).find("the lease ran out before this job started"), std::string::npos) << body;
}

TEST_F(RunnerTest, AResultTheServerWouldNotTakeIsKeptAndPostedWithItsOwnTimestamps) {
  mesh.grant(self(), mm::kPermReadOnly);
  server.failResults(fake::FakeUplink::Fault::Unreachable, 1);  // the server goes away under the job
  server.queue(fake::Job(12403, "status")
                   .atClass("acl")
                   .leasedUntil(kLease)
                   .withAclLevel(mm::kPermReadOnly)
                   .withPayload("{\"version\":false}")
                   .json());
  ASSERT_EQ(runner.claimAndRun(), 1);
  EXPECT_TRUE(server.results().empty()) << "the server would not take it";
  EXPECT_EQ(runner.queueDepth(), 1) << "the result waited";
  ASSERT_NE(runner.newest(), nullptr);
  EXPECT_FALSE(runner.newest()->posted);
  const uint32_t ranAt = platform.clock().now();

  // An hour later, with the server back.
  platform.advanceSeconds(3600);
  runner.flushResults();
  EXPECT_EQ(runner.queueDepth(), 0);
  ASSERT_EQ(server.results().size(), 1u);
  const std::string body = server.results()[0].body;
  EXPECT_EQ(outcomeOf(body), "ok");
  uint32_t finishedAt = 0;
  ASSERT_TRUE(mm::parseUtc(memberOf(body, "finishedAt").c_str(), finishedAt)) << body;
  EXPECT_LE(finishedAt, ranAt) << "a late result carries the timestamps it was made with (EXIT-NODES §5)";
  EXPECT_GE(platform.clock().now() - finishedAt, 3600u) << "and it went an hour after it was made";
  EXPECT_NE(memberOf(body, "clientId").find("12403-"), std::string::npos)
      << "the client id it was made with, which is what the server de-duplicates on";
  EXPECT_TRUE(runner.newest()->posted);
}

// ---------------------------------------------------------------------------------------------
// The extension (agent/IJobExtension.h)

TEST_F(RunnerTest, AnExtensionsOwnTypeIsClaimedRunAndReported) {
  FakeExtension extension;
  runner.setExtension(&extension);
  mesh.grant(self(), mm::kPermReadOnly);

  const std::string body = run(fake::Job(12410, "walter.sleep").atClass("none").leasedUntil(kLease));

  EXPECT_EQ(outcomeOf(body), "ok");
  ASSERT_EQ(extension.ran.size(), 1u);
  EXPECT_EQ(extension.ran[0], "walter.sleep");
  EXPECT_EQ(extension.waited, 4000u * 3u) << "the reply wait is the claim's timeouts and the hop count";
  EXPECT_TRUE(extension.answered) << "the extension reached the repeater through IMesh";
  EXPECT_EQ(dataOf(body), "{\"slept\":true,\"heardTheRepeater\":true}") << "its data, in the result envelope";
  EXPECT_EQ(transactionsOf(body), 1) << "the runner still counts the pacing";
  EXPECT_NE(logOf(body).find("the extension ran this type"), std::string::npos) << body;
  EXPECT_TRUE(fake::followsShapeOf(body, fake::withTheLastMembers(fake::contract("JobResultReport"))));
}

TEST_F(RunnerTest, ATypeNobodyHandlesIsStillUnsupportedWithAnExtensionSet) {
  FakeExtension extension;
  runner.setExtension(&extension);

  const std::string body = run(fake::Job(12411, "walter.unknown").atClass("none").leasedUntil(kLease));

  EXPECT_EQ(outcomeOf(body), "unsupported");
  ASSERT_EQ(extension.ran.size(), 1u) << "it was offered the job and declined it";
  EXPECT_EQ(dataOf(body), "");
  EXPECT_NE(logOf(body).find("no handler for job type 'walter.unknown' in this firmware or its extension"),
            std::string::npos)
      << body;
}

// One of the thirteen the mesh cannot carry (IMesh::supports, task p1.6-23) is `unsupported` the
// same way a type nobody handles is: at no transaction, with nothing sent, the job never begun
// on the mesh. The trace is the one that would otherwise go (the test above sends it along a1,
// 7f); the status read is the one that would otherwise log in first - neither does.
TEST_F(RunnerTest, AJobOfATypeTheMeshCannotCarryIsUnsupportedAtNoTransactionWithNothingSent) {
  mesh.cannotServe("trace");
  mesh.cannotServe("status");
  mesh.grant(self(), mm::kPermReadOnly);

  const std::string trace = run(fake::Job(12423, "trace").atClass("none").leasedUntil(kLease));
  EXPECT_EQ(outcomeOf(trace), "unsupported") << trace;
  EXPECT_EQ(transactionsOf(trace), 0);
  EXPECT_EQ(dataOf(trace), "");
  EXPECT_NE(logOf(trace).find("this mesh cannot carry a 'trace' job, so it is not advertised and nothing was sent"),
            std::string::npos)
      << trace;
  EXPECT_EQ(mesh.sendCount(), 0) << "no trace packet";

  const std::string status = run(fake::Job(12424, "status").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));
  EXPECT_EQ(outcomeOf(status), "unsupported") << status;
  EXPECT_EQ(transactionsOf(status), 0);
  EXPECT_EQ(mesh.sendCount(), 0) << "no login either: the job was never begun on the mesh";
  EXPECT_EQ(mesh.logins(), 0);

  // And the one the mesh still carries runs as before, on the same runner.
  const std::string telemetry = run(fake::Job(12425, "telemetry").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));
  EXPECT_EQ(outcomeOf(telemetry), "ok") << telemetry;
  EXPECT_EQ(mesh.logins(), 1);
}


// ---------------------------------------------------------------------------------------------
// A refused result holds nobody back (task p1.22-72)
//
// On 24 November 2026 the unit at Bellevue posted a result meshmaster.dk turned away for what it
// said. The library keeps results until they are taken, oldest first, and the flush stopped at
// the first post that failed - so that one result was the oldest for three hours and every
// reading behind it waited, until the kept image filled and dropped it. A post has three answers
// now (agent/IUplink.h): taken, not reached, and **refused**, which is the server having given
// its verdict on that body.

// Three results in the buffer, oldest first, with nothing posted: the server is away for as long
// as the jobs take. `Fault::Unreachable` forever, because `post()` flushes the queue ahead of
// every result it makes and how many calls that takes is the runner's business and not a test's.
class RefusedResultTest : public RunnerTest {
 protected:
  void threeKeptResults() {
    mesh.grant(self(), mm::kPermReadOnly);
    server.failResults(fake::FakeUplink::Fault::Unreachable, -1);
    server.queue(std::vector<std::string>{job(12430), job(12431), job(12432)});
    ASSERT_EQ(runner.claimAndRun(), 2);
    ASSERT_EQ(runner.claimAndRun(), 1);
    ASSERT_EQ(runner.queueDepth(), 3) << "three results waiting, oldest first";
    ASSERT_TRUE(server.results().empty()) << "the server took none of them";
    // Posting three results took more calls than three - every `post()` flushes the queue ahead
    // of its own body - so what each test holds is the **change** in the count and not the count.
    failuresAfterSetup = runner.postFailures();
    // The server is answering again; what each of the next posts is answered is each test's own.
    server.failResults(fake::FakeUplink::Fault::None, 0);
    server.forgetCalls();
  }

  uint32_t failuresAfterSetup = 0;

  static std::string job(long long id) {
    return fake::Job(id, "status")
        .atClass("acl")
        .leasedUntil(kLease)
        .withAclLevel(mm::kPermReadOnly)
        .withPayload("{\"version\":false}")
        .json();
  }

  class Out : public mm::TextOut {
   public:
    void write(const char* text, size_t len) override { out.append(text, len); }
    std::string out;
  };
};

TEST_F(RefusedResultTest, TheOldestResultRefusedIsDroppedAndTheTwoBehindItGoInTheSameFlush) {
  threeKeptResults();
  // The 400 of 24 November: the server read the body and would not have it.
  server.failResultsInTurn({fake::FakeUplink::Fault::BadRequest});

  const int posted = runner.flushResults();

  EXPECT_EQ(posted, 2) << "the two behind the refused one went, in this flush and not the next";
  EXPECT_EQ(runner.queueDepth(), 0) << "and nothing is left waiting behind it";
  EXPECT_EQ(runner.resultsRefused(), 1u);
  EXPECT_EQ(runner.lastRefusedWith(), 400);
  EXPECT_EQ(runner.postFailures(), failuresAfterSetup) << "a refusal is not a failure of the server's: it answered";
  EXPECT_EQ(runner.resultsDropped(), 0u)
      << "a refusal is not the buffer running out of room, which is the heartbeat's figure";
  ASSERT_EQ(server.results().size(), 2u);
  EXPECT_EQ(server.results()[0].jobId, 12431) << "in the order they were made";
  EXPECT_EQ(server.results()[1].jobId, 12432);
  EXPECT_EQ(server.calls().size(), 3u) << "the refused one, and the two that went";
  EXPECT_TRUE(fake::LogCapture::the().holds("the result of job 12430 was refused by the server: http 400"));

  // What the console says. `jobs` marks the job itself - *(not posted)* would read as "still on
  // its way" - and counts them; `status` carries the count and the last status in its one line.
  Out jobs;
  runner.report(jobs);
  EXPECT_NE(jobs.out.find("(refused by the server: http 400)"), std::string::npos) << jobs.out;
  EXPECT_NE(jobs.out.find("1 result(s) refused by the server and dropped; the last with http 400"), std::string::npos)
      << jobs.out;
  const size_t refusedJob = jobs.out.find("12430");
  ASSERT_NE(refusedJob, std::string::npos);
  EXPECT_EQ(jobs.out.find("(not posted)", refusedJob), std::string::npos)
      << "the refused job carries the status and not the bare mark";

  char line[320];
  runner.describe(line, sizeof line);
  EXPECT_NE(std::string(line).find("1 result(s) refused (last http 400)"), std::string::npos) << line;

  // And it is gone for good: a flush with the server perfectly well posts nothing more, and the
  // claim no longer says this end holds it.
  server.forgetCalls();
  EXPECT_EQ(runner.flushResults(), 0);
  EXPECT_TRUE(server.calls().empty());
  long long holding[mm::kClaimHoldingMax] = {};
  EXPECT_EQ(runner.holding(holding, mm::kClaimHoldingMax), 0);
}

TEST_F(RefusedResultTest, TheOldestResultNotReachedStopsTheFlushAndTheTwoBehindItWait) {
  threeKeptResults();
  // The other half, unchanged: the call did not come back, so the server said nothing about this
  // body and nothing can be said about the ones behind it either.
  server.failResultsInTurn({fake::FakeUplink::Fault::Unreachable});

  const int posted = runner.flushResults();

  EXPECT_EQ(posted, 0);
  EXPECT_EQ(runner.queueDepth(), 3) << "all three are still waiting, in the order they were made";
  EXPECT_EQ(runner.resultsRefused(), 0u) << "not reached is not refused";
  EXPECT_EQ(runner.lastRefusedWith(), 0);
  EXPECT_EQ(runner.postFailures(), failuresAfterSetup + 1) << "a call that did not come back is a failure, as before";
  EXPECT_EQ(server.calls().size(), 1u) << "one call: the flush stopped at the oldest";
  EXPECT_TRUE(server.results().empty());

  // And a 401, a 429 and a 503 are read the same way: the token, a rate limit and a server that is
  // unwell say nothing about a body, so the result waits for each of them.
  for (fake::FakeUplink::Fault silent : {fake::FakeUplink::Fault::Unauthorized, fake::FakeUplink::Fault::RateLimited,
                                         fake::FakeUplink::Fault::ServerError}) {
    server.failResultsInTurn({silent});
    EXPECT_EQ(runner.flushResults(), 0);
    EXPECT_EQ(runner.queueDepth(), 3);
    EXPECT_EQ(runner.resultsRefused(), 0u) << "none of these is a verdict on the body";
  }

  // The server comes back and all three go, oldest first: nothing was lost by waiting.
  EXPECT_EQ(runner.flushResults(), 3);
  ASSERT_EQ(server.results().size(), 3u);
  EXPECT_EQ(server.results()[0].jobId, 12430);
  EXPECT_EQ(server.results()[1].jobId, 12431);
  EXPECT_EQ(server.results()[2].jobId, 12432);
}

TEST_F(RefusedResultTest, RefusedThenNotReachedThenTaken) {
  threeKeptResults();
  // The oldest is refused and goes; the second is not reached, which stops the flush where it
  // always stopped; the third is never offered, because the server has not been reached.
  server.failResultsInTurn({fake::FakeUplink::Fault::NotFound, fake::FakeUplink::Fault::Unreachable});

  EXPECT_EQ(runner.flushResults(), 0) << "nothing was taken, and one was dropped";
  EXPECT_EQ(runner.queueDepth(), 2);
  EXPECT_EQ(runner.resultsRefused(), 1u);
  EXPECT_EQ(runner.lastRefusedWith(), 404) << "no such job, or this exit node never attempted it";
  EXPECT_EQ(runner.postFailures(), failuresAfterSetup + 1) << "the one that was not reached, and not the refusal";
  EXPECT_EQ(server.calls().size(), 2u) << "the refused one and the one that was not reached, and no third";
  EXPECT_TRUE(server.results().empty());

  // The next flush, with the server answering: the two that are left go in order.
  EXPECT_EQ(runner.flushResults(), 2);
  ASSERT_EQ(server.results().size(), 2u);
  EXPECT_EQ(server.results()[0].jobId, 12431);
  EXPECT_EQ(server.results()[1].jobId, 12432);
  EXPECT_EQ(runner.queueDepth(), 0);
  EXPECT_EQ(runner.resultsRefused(), 1u) << "and no second refusal was invented";
}

TEST_F(RefusedResultTest, AResultRefusedAtItsOwnPostIsNeverKeptAtAll) {
  // Not the flush: the result of the job that has just run, refused the moment it is posted. It
  // does not reach the buffer, so no later wake posts it and the claim's `holding` never names it
  // - and the job's own record says what it was refused with.
  mesh.grant(self(), mm::kPermReadOnly);
  server.failResults(fake::FakeUplink::Fault::Discard, 1);  // http 422
  server.queue(job(12435));

  ASSERT_EQ(runner.claimAndRun(), 1);

  EXPECT_EQ(runner.queueDepth(), 0) << "the result was not kept";
  EXPECT_EQ(runner.resultsRefused(), 1u);
  EXPECT_EQ(runner.lastRefusedWith(), 422);
  EXPECT_EQ(runner.postFailures(), 0u) << "the server answered";
  EXPECT_EQ(runner.resultsDropped(), 0u);
  ASSERT_NE(runner.newest(), nullptr);
  EXPECT_EQ(runner.newest()->id, 12435);
  EXPECT_FALSE(runner.newest()->posted) << "it never was";
  EXPECT_EQ(runner.newest()->refusedWith, 422);
  EXPECT_TRUE(fake::LogCapture::the().holds("the result of job 12435 was refused by the server: http 422"));
  EXPECT_FALSE(fake::LogCapture::the().holds("it is kept (1 waiting) and sent again"));

  // A job that runs afterwards and is taken carries no mark of it.
  server.queue(job(12436));
  ASSERT_EQ(runner.claimAndRun(), 1);
  ASSERT_NE(runner.newest(), nullptr);
  EXPECT_EQ(runner.newest()->id, 12436);
  EXPECT_TRUE(runner.newest()->posted);
  EXPECT_EQ(runner.newest()->refusedWith, 0) << "one refusal does not mark the job after it";
  EXPECT_EQ(runner.resultsRefused(), 1u);
}

// ---------------------------------------------------------------------------------------------
// The two calls the protocol has and the reference agent never makes (API §3)

TEST_F(RunnerTest, ExtendLeaseAndPostProgressReachTheServerWithTheFixturesBytes) {
  uint32_t leaseUntil = 0;
  ASSERT_TRUE(server.extendLease(12345, 120, leaseUntil));
  ASSERT_EQ(server.extends().size(), 1u);
  EXPECT_EQ(server.extends()[0].first, 12345);
  EXPECT_EQ(server.extends()[0].second, fake::contract("ExtendRequest"));
  uint32_t expected = 0;
  ASSERT_TRUE(mm::parseUtc("2026-09-18T10:04:03Z", expected));
  EXPECT_EQ(leaseUntil, expected) << "the new end of the lease, as ExtendReply.json carries it";

  char body[512];
  const size_t len = mm::writeProgressReport("{\"neighbours\":[{\"prefix\":\"a1\",\"lastHeardS\":42,\"snr\":7.25}]}",
                                             "step 3 of 12", body, sizeof body);
  ASSERT_GT(len, 0u);
  ASSERT_TRUE(server.postProgress(12345, body, len));
  ASSERT_EQ(server.progress().size(), 1u);
  EXPECT_EQ(server.progress()[0].second, fake::contract("ProgressReport"));
}

TEST_F(RunnerTest, A409OnAnExtendIsNotTheLeaseHolderAndIsFalse) {
  server.failWith(fake::FakeUplink::Fault::Discard, 1);
  uint32_t leaseUntil = 7;
  EXPECT_FALSE(server.extendLease(12345, 120, leaseUntil));
  EXPECT_EQ(leaseUntil, 7u) << "nothing was learned about the lease";
  EXPECT_EQ(server.extends().size(), 1u) << "the body still went out";
}

// ---------------------------------------------------------------------------------------------
// The console's reports, which the runner also owns

TEST_F(RunnerTest, TheConsoleReportsReadBackWhatTheRunnerDid) {
  class Out : public mm::TextOut {
   public:
    void write(const char* text, size_t len) override { out.append(text, len); }
    std::string out;
  };
  mesh.grant(self(), mm::kPermReadOnly);
  run(fake::Job(12420, "status")
          .atClass("acl")
          .leasedUntil(kLease)
          .withAclLevel(mm::kPermReadOnly)
          .withPayload("{\"version\":false}"));

  Out jobs;
  runner.report(jobs);
  EXPECT_NE(jobs.out.find("12420"), std::string::npos) << jobs.out;
  EXPECT_NE(jobs.out.find("status"), std::string::npos);
  EXPECT_NE(jobs.out.find("ok"), std::string::npos);

  Out sessions;
  runner.reportSessions(sessions);
  EXPECT_NE(sessions.out.find(repeater().substr(0, 12)), std::string::npos) << sessions.out;
  EXPECT_NE(sessions.out.find("read-only"), std::string::npos);
  EXPECT_EQ(sessions.out.find("adm1n-pass"), std::string::npos) << "no secret is in a session";

  char line[160];
  runner.describe(line, sizeof line);
  EXPECT_NE(std::string(line).find("1 run"), std::string::npos) << line;
}

// ---------------------------------------------------------------------------------------------
// The way back (task p1.21-71)
//
// On 22 November 2026 Thomas traced TwinOak Ebeltoft through the Risskov exit node: out by two
// hops and back, 7 to 12 dB at all six receptions (meshmaster.dk's job 40632). Two minutes later
// a status read along the same pinned path had two logins unanswered (40633). A trace goes out
// and comes back along the hops it names; a reply did not, because a repeater answers a direct
// request along the `out_path` it has stored for that client, stores one only from a PATH packet
// the client sends it, and this firmware sent none. So every reply to an exit node was a flood.
//
// `FakeMesh` tells one now, because the board does, and the repeater behind it does what the
// pinned firmware does with the packet: stores it under the key that sent it, drops it from a key
// its access list does not hold, forgets it when a login of that key arrives as a flood, and
// answers along it when it holds one.


TEST_F(RunnerTest, TwentyTwoNovemberTheRepliesComeBackTheWayTheRequestsWent) {
  // The read that failed: two hops from the server, and a repeater whose access list already
  // holds this exit node's key - the pinned pair that had been read hourly for weeks.
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body = run(fake::Job(12600, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .alongPath({"ef15", "f77b"}));

  EXPECT_EQ(outcomeOf(body), "ok");
  // Way back, login, the status request, the owner-info request.
  EXPECT_EQ(framesOf(mesh), "wayback login request request") << logOf(body);
  EXPECT_EQ(mesh.waysBackCount(), 1) << "one telling is enough for a repeater that holds the key";
  EXPECT_EQ(transactionsOf(body), 3) << "the login and the two requests are what they always were (EXIT-NODES 7)";
  // Every reply came home along the hops the request went out by, and the log says so at each.
  const std::string log = logOf(body);
  EXPECT_EQ(log.find("reply flooded"), std::string::npos) << log;
  // **The hops by name** (task p1.34-99), in the way back and in every send: the way back names
  // the claim's two hops reversed, and the login went out direct through them in their own order.
  EXPECT_NE(log.find("way back f77b/ef15 (reversed), "), std::string::npos) << log;
  EXPECT_NE(log.find("logged in as read-only, firmware level 2 (direct via ef15/f77b, reply direct)"),
            std::string::npos)
      << log;
  int direct = 0;
  for (size_t at = 0; (at = log.find("reply direct", at)) != std::string::npos; at += 12) direct++;
  EXPECT_EQ(direct, 3) << "the login's reply and both requests' (" << log << ")";
}

TEST_F(RunnerTest, TheSameReadOnAMeshThatTellsNoWayBackHasEveryReplyFlooded) {
  // The same job before this task, and on a mesh that overrides nothing still: the repeater holds
  // no way home, so it floods every reply. Nothing else about the job moves.
  mesh.tellsNoWayBack();
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body = run(fake::Job(12601, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .alongPath({"ef15", "f77b"}));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(framesOf(mesh), "login request request");
  EXPECT_EQ(mesh.waysBackCount(), 0);
  EXPECT_EQ(transactionsOf(body), 3);
  const std::string log = logOf(body);
  EXPECT_EQ(log.find("reply direct"), std::string::npos) << log;
  EXPECT_NE(log.find("this mesh tells no way back"), std::string::npos) << log;
  int flooded = 0;
  for (size_t at = 0; (at = log.find("reply flooded", at)) != std::string::npos; at += 13) flooded++;
  EXPECT_EQ(flooded, 3) << log;
}

TEST_F(RunnerTest, AMeshWithTheDefaultMemberSendsEveryByteAsItDid) {
  // Nothing of a job changes on a mesh that tells no way back: the same frames, the same
  // transactions, the same gaps, the same result - which is the promise the default member makes
  // to the Walter and to a host's own mesh.
  mesh.tellsNoWayBack();
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body = run(fake::Job(12602, "neighbours")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(mesh.waysBackCount(), 0);
  EXPECT_EQ(framesOf(mesh), "login request");
  EXPECT_EQ(transactionsOf(body), 2);
  EXPECT_NE(dataOf(body).find("\"prefix\":\"7f8e9dacbbcad9e8\""), std::string::npos) << dataOf(body);
  for (const fake::Send& sent : mesh.sends()) EXPECT_TRUE(sent.answered) << sent.kindName();
}

TEST_F(RunnerTest, AGuestsFirstLoginEndsDirectAndTellsExactlyTwoWaysBack) {
  // A guest's very first login: the repeater's access list does not hold this key yet, so the
  // first way back matches no peer and is dropped before it is decrypted, and the login - which
  // is what writes the entry - is answered with a flood. The way back goes once more, and the
  // request after it comes home direct.
  mesh.setGuestPassword("gu3st-pass");
  const std::string body = run(fake::Job(12603, "status")
                                   .atClass("guest")
                                   .leasedUntil(kLease)
                                   .withGuestPassword("gu3st-pass")
                                   .alongPath({"ef15", "f77b"}));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(framesOf(mesh), "wayback login wayback request request") << logOf(body);
  ASSERT_EQ(mesh.waysBackCount(), 2);
  EXPECT_FALSE(mesh.waysBack()[0].stored) << "a way back from a key the access list does not hold is dropped";
  EXPECT_TRUE(mesh.waysBack()[1].stored);
  EXPECT_EQ(transactionsOf(body), 3) << "the login and the two requests, as they always were";
  const std::string log = logOf(body);
  EXPECT_NE(log.find("(direct via ef15/f77b, reply flooded via f77b/ef15)"), std::string::npos)
      << "the login's own reply was flooded, and the log names the hops both ways: " << log;
  EXPECT_NE(log.find("way back again (the reply came flooded)"), std::string::npos) << log;
  EXPECT_NE(log.find("reply direct"), std::string::npos) << log;

  // And the job after it is all direct: the repeater holds the way home now.
  mesh.forgetSends();
  const std::string next = run(fake::Job(12604, "telemetry")
                                   .atClass("guest")
                                   .leasedUntil(kLease)
                                   .withGuestPassword("gu3st-pass")
                                   .alongPath({"ef15", "f77b"}));
  EXPECT_EQ(outcomeOf(next), "ok");
  EXPECT_EQ(framesOf(mesh), "request") << "the session is still live and the repeater holds the way home: "
                                       << logOf(next);
  EXPECT_EQ(mesh.waysBackCount(), 0);
  EXPECT_EQ(logOf(next).find("reply flooded"), std::string::npos) << logOf(next);
  EXPECT_NE(logOf(next).find("reply direct"), std::string::npos) << logOf(next);
}

TEST_F(RunnerTest, APairOfNoHopsTellsTheEmptyPathAsItsWayBack) {
  // A direct neighbour: a known path of **zero** hops, whose way back is the empty path - which
  // `Packet::copyPath` stores as an `out_path_len` of 0 and not OUT_PATH_UNKNOWN, so the repeater
  // answers that client direct with no hops at all.
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body = run(fake::Job(12605, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .asDirectNeighbour());

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(framesOf(mesh), "wayback login request request");
  ASSERT_EQ(mesh.waysBackCount(), 1);
  EXPECT_TRUE(mesh.waysBack()[0].path.empty()) << "the empty path, which a repeater stores as direct";
  EXPECT_TRUE(mesh.waysBack()[0].stored);
  EXPECT_NE(logOf(body).find("way back no hops (reversed), 0 ms to clear"), std::string::npos) << logOf(body);
  EXPECT_EQ(logOf(body).find("reply flooded"), std::string::npos) << logOf(body);
}

TEST_F(RunnerTest, AFourHopPathInThreeByteHashesIsReversedAtThatWidth) {
  // The order is the thing: a direct packet is routed by the front of its path and each hop takes
  // itself off, while a flood appends at the end - so the way out read backwards is the way home
  // read forwards. Four hops of three-byte hashes, which is a width a trace cannot even express.
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body = run(fake::Job(12606, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .alongPath({"a1a2a3", "b1b2b3", "c1c2c3", "d1d2d3"}));

  EXPECT_EQ(outcomeOf(body), "ok");
  ASSERT_EQ(mesh.waysBackCount(), 1);
  const fake::WayBackTold& told = mesh.waysBack()[0];
  EXPECT_EQ(told.hashSize, 3);
  const std::vector<uint8_t> reversed = {0xd1, 0xd2, 0xd3, 0xc1, 0xc2, 0xc3, 0xb1, 0xb2, 0xb3, 0xa1, 0xa2, 0xa3};
  EXPECT_EQ(told.path, reversed) << "the claim's hops, in the opposite order, at their own width";
  EXPECT_NE(logOf(body).find("way back d1d2d3/c1c2c3/b1b2b3/a1a2a3 (reversed)"), std::string::npos) << logOf(body);
  EXPECT_EQ(logOf(body).find("reply flooded"), std::string::npos) << logOf(body);
}

TEST_F(RunnerTest, AReusedSessionWhoseClaimNamesAnotherPathTellsTheWayBackAgain) {
  // A session remembers the path it was opened along, because that is what the repeater was told
  // the way back from. The server has moved this pair onto another route; a reply along the old
  // one would come home by hops this job is not using.
  mesh.grant(self(), mm::kPermReadOnly);
  run(fake::Job(12607, "status")
          .atClass("acl")
          .leasedUntil(kLease)
          .withAclLevel(mm::kPermReadOnly)
          .alongPath({"ef15", "f77b"}));
  mesh.forgetSends();

  const std::string body = run(fake::Job(12608, "telemetry")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .alongPath({"ef15", "aaaa"}));
  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_NE(logOf(body).find("session reused"), std::string::npos) << logOf(body);
  EXPECT_EQ(framesOf(mesh), "wayback request") << logOf(body);
  EXPECT_EQ(mesh.waysBackCount(), 1);
  EXPECT_NE(logOf(body).find("way back again (the claim's path changed)"), std::string::npos) << logOf(body);
  EXPECT_EQ(transactionsOf(body), 1) << "a reused session is one transaction, as it always was";
}

TEST_F(RunnerTest, AReusedSessionAlongTheSamePathTellsNoWayBack) {
  mesh.grant(self(), mm::kPermReadOnly);
  run(fake::Job(12609, "status")
          .atClass("acl")
          .leasedUntil(kLease)
          .withAclLevel(mm::kPermReadOnly)
          .alongPath({"ef15", "f77b"}));
  mesh.forgetSends();

  const std::string body = run(fake::Job(12610, "telemetry")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .alongPath({"ef15", "f77b"}));
  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_NE(logOf(body).find("session reused"), std::string::npos) << logOf(body);
  EXPECT_EQ(framesOf(mesh), "request") << "the repeater already holds this way back: " << logOf(body);
  EXPECT_EQ(mesh.waysBackCount(), 0);
  EXPECT_NE(logOf(body).find("reply direct"), std::string::npos) << logOf(body);
}

TEST_F(RunnerTest, AFloodedLoginIsPrecededByNothingAndTheTaughtPathIsToldBeforeTheRequest) {
  // No path from the server: the login floods, and nothing precedes it - there are no hops to
  // name. Its reply comes back as a path return and teaches one, so the way back goes along that
  // path before the job's next send, and that reply comes home direct.
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.setReturnPath({0x11, 0x22, 0x33, 0x44}, 2);
  const std::string body = run(fake::Job(12611, "telemetry")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withNoPath());

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(framesOf(mesh), "login wayback request") << logOf(body);
  ASSERT_EQ(mesh.waysBackCount(), 1);
  const std::vector<uint8_t> reversed = {0x33, 0x44, 0x11, 0x22};
  EXPECT_EQ(mesh.waysBack()[0].path, reversed) << "the path the flood taught, reversed";
  EXPECT_NE(logOf(body).find("way back along the path a flood taught"), std::string::npos) << logOf(body);
  EXPECT_NE(logOf(body).find("reply direct"), std::string::npos) << logOf(body);
  EXPECT_EQ(transactionsOf(body), 2) << "the flooded login and the request, as they always were";
}

TEST_F(RunnerTest, AWayBackLostOnTheAirIsToldOnceMoreAndThenTheRepliesAreDirect) {
  // The packet itself lost: the repeater holds no way home, so the login's reply is flooded as it
  // was before this task, the way back goes once more, and the request after it is direct.
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.loseTheNextWaysBack(1);
  const std::string body = run(fake::Job(12612, "telemetry")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .alongPath({"ef15", "f77b"}));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(framesOf(mesh), "wayback login wayback request") << logOf(body);
  ASSERT_EQ(mesh.waysBackCount(), 2);
  EXPECT_FALSE(mesh.waysBack()[0].reached);
  EXPECT_TRUE(mesh.waysBack()[1].stored);
  EXPECT_NE(logOf(body).find("(direct via ef15/f77b, reply flooded via f77b/ef15)"), std::string::npos)
      << logOf(body);
  EXPECT_NE(logOf(body).find("way back again (the reply came flooded)"), std::string::npos) << logOf(body);
  EXPECT_NE(logOf(body).find("reply direct"), std::string::npos) << logOf(body);
  EXPECT_EQ(transactionsOf(body), 2);
}

TEST_F(RunnerTest, ADeadWayBackEndsTheJobAsSilenceDoesAndNothingNewIsTried) {
  // **What gets less forgiving.** A reply has one way home now: a link that is good out and poor
  // back fails where a flood might have got through. The way back arrives and the repeater stores
  // it; every reply it sends along it is lost. All three tries of the login go unanswered, the job
  // is `unreachable` exactly as a silence makes it, and nothing new is sent - a way back is not a
  // command and is told **once a job** (task p1.38-105), not once a try and not once a
  // disappointment. Until that task this read `wayback login wayback login`.
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.theWayBackIsDead();
  const std::string body = run(fake::Job(12613, "telemetry")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .alongPath({"ef15", "f77b"}));

  EXPECT_EQ(outcomeOf(body), "unreachable");
  EXPECT_EQ(failedAtOf(body), "login");
  EXPECT_EQ(framesOf(mesh), "wayback login login login") << logOf(body);
  EXPECT_EQ(mesh.waysBackCount(), 1) << "one way back in a job of three login tries";
  EXPECT_EQ(mesh.logins(), 3) << "the three tries of the login sequence and nothing else";
  EXPECT_EQ(mesh.requests(), 0);
  EXPECT_EQ(transactionsOf(body), 3) << "one a try, as a silence has always cost";
}

TEST_F(RunnerTest, TheWayBackAndTheLoginAreOneSlotOfTheGateAndOneTransaction) {
  // Two packets, one slot: the way back goes at the start of the login's own slot, the hops are
  // given the time this mesh says they need, and the login follows inside the same slot. The
  // budget's gap is measured from where the transaction started, which is the way back.
  setBudget(mm::kDefaultMaxTransactionsPerMinute, mm::kDefaultMinGapSeconds);
  mesh.setWayBackClearMs(500);  // 500 ms a hop, so a two-hop path is a second
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body = run(fake::Job(12614, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .alongPath({"ef15", "f77b"}));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(transactionsOf(body), 3);
  EXPECT_EQ(runner.gate().transmissions(), 3u) << "the way back took no slot of its own";
  ASSERT_EQ(mesh.waysBackCount(), 1);
  ASSERT_GE(mesh.sendCount(), 1);
  EXPECT_EQ(mesh.sends()[0].atMs - mesh.waysBack()[0].atMs, 1000u)
      << "the login waited for the hops to clear: two hops at 500 ms";
  for (uint32_t gap : mesh.gapsMs()) {
    EXPECT_GE(gap, mm::kDefaultMinGapSeconds * 1000u) << "two transactions closer than the minimum gap";
  }
  EXPECT_NE(logOf(body).find("1000 ms to clear"), std::string::npos) << logOf(body);
}

TEST_F(RunnerTest, ALocalJobTellsNoWayBack) {
  // A job the mesh answers without the air has no hops to clear and no reply to route
  // (IMesh::answersLocally, task p1.10-40).
  mesh.setLocalDoorKey(repeater());
  const std::string body = run(fake::Job(12615, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .alongPath({"ef15", "f77b"}));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(mesh.waysBackCount(), 0);
  EXPECT_EQ(transactionsOf(body), 0);
}

// ---------------------------------------------------------------------------------------------
// The way home a flood proved (task p1.34-98)
//
// A reply to a flooded request carries **two** paths. Its payload names the hops the request went
// **out** by - that is what the repeater copied out of our flood and answered with
// (`createPathReturn(sender, secret, packet->path, packet->path_len, ...)`,
// examples/simple_repeater/MyMesh.cpp:731-734 at a2921870) - and the packet itself arrives with
// the hops it came **home** by, appended one at a time in the order travelled by every repeater
// that forwarded it (`routeRecvPacket`, src/Mesh.cpp:344-356). Until this task this firmware told
// the first one reversed and threw the second away: the way out was proven by the flood and the
// way home was assumed to be the same hops backwards.
//
// Passed on to Thomas on 17 December 2026: *"Asymmetriske led: efter et flood-login fortæller du
// vejen tilbage som forespørgslens sti vendt om. MeshCores egen klient gør noget andet."* It is
// so, and `FakeMesh` is both repeaters now - the symmetric one by default, and the asymmetric one
// through `setFloodReplyCameHomeBy`.

TEST_F(RunnerTest, AFloodedLoginWhoseReplyCameHomeAnotherWayTellsTheReplysOwnPath) {
  // The way out, which the reply's payload names, and the other hops it came home by. The way
  // back told is the second of those, **in the order it arrived** - a repeater sends along a
  // stored path front first, which is the order a flood accumulates it in.
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.setReturnPath({0x69, 0x33, 0x89, 0xb8}, 2);                  // out: 6933 -> 89b8
  mesh.setFloodReplyCameHomeBy({0x4a, 0x1c, 0x7f, 0x02}, 2);        // home: 4a1c -> 7f02
  const std::string body = run(fake::Job(12700, "telemetry")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withNoPath());

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(framesOf(mesh), "login wayback request") << logOf(body);
  ASSERT_EQ(mesh.waysBackCount(), 1);
  const fake::WayBackTold& told = mesh.waysBack()[0];
  const std::vector<uint8_t> home = {0x4a, 0x1c, 0x7f, 0x02};
  EXPECT_EQ(told.path, home) << "the reply's own path, as it arrived and not reversed";
  EXPECT_EQ(told.from, mm::WayHome::Flood);
  EXPECT_NE(logOf(body).find("way back along the path a flood taught 4a1c/7f02 (flood)"), std::string::npos)
      << logOf(body);
  EXPECT_NE(logOf(body).find("reply direct"), std::string::npos) << logOf(body);
}

TEST_F(RunnerTest, AFloodedReplyOfOneByteHashesEarnsTheWayOutReversedAndTheLogSaysWhy) {
  // D-33: one byte is shared by many repeaters - three of the Kjellerup repeaters begin `8620`,
  // `8621` and `8623`, so a hop of `86` is three nodes and not one. A way home of one-byte hashes
  // is kept as evidence and sent along by nothing, so the way out reversed goes instead.
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.setReturnPath({0x11, 0x22, 0x33, 0x44}, 2);
  mesh.setFloodReplyCameHomeBy({0x86, 0x49}, 1);
  const std::string body = run(fake::Job(12701, "telemetry")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withNoPath());

  EXPECT_EQ(outcomeOf(body), "ok");
  ASSERT_EQ(mesh.waysBackCount(), 1);
  const std::vector<uint8_t> reversed = {0x33, 0x44, 0x11, 0x22};
  EXPECT_EQ(mesh.waysBack()[0].path, reversed) << "the way out reversed, as it was before this task";
  EXPECT_EQ(mesh.waysBack()[0].from, mm::WayHome::Reversed);
  EXPECT_NE(logOf(body).find("the way home is 1 byte a hop, so the way out reversed went instead (D-33)"),
            std::string::npos)
      << logOf(body);
}

TEST_F(RunnerTest, AFloodedReplyHeardWithNoHopBetweenTellsAWayBackOfNoHops) {
  // The reply was heard straight from the repeater: a way home of **no hops**, which is not the
  // absence of one. It is told as the empty path, which `Packet::copyPath` stores as an
  // `out_path_len` of 0 and not OUT_PATH_UNKNOWN - so the repeater answers direct with no hops.
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.setReturnPath({0x11, 0x22, 0x33, 0x44}, 2);
  mesh.theFloodReplyComesHomeWithNoHopBetween();
  const std::string body = run(fake::Job(12702, "telemetry")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withNoPath());

  EXPECT_EQ(outcomeOf(body), "ok");
  ASSERT_EQ(mesh.waysBackCount(), 1);
  EXPECT_TRUE(mesh.waysBack()[0].path.empty()) << "no hops at all, which a repeater stores as direct";
  EXPECT_EQ(mesh.waysBack()[0].from, mm::WayHome::Flood);
  EXPECT_NE(logOf(body).find("way back along the path a flood taught no hops (flood)"), std::string::npos)
      << logOf(body);
}

TEST_F(RunnerTest, AClaimThatNamesTheWayHomeTellsItAndNotTheWayOutReversed) {
  // `path.home` beside `path.hops`: the server naming the way back, in the order travelled. Told
  // as it is, before the login, and the log says where it came from.
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body = run(fake::Job(12703, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .alongPath({"ef15", "f77b"})
                                   .withWayHome({"aa01", "bb02"}));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(framesOf(mesh), "wayback login request request") << logOf(body);
  ASSERT_EQ(mesh.waysBackCount(), 1);
  const std::vector<uint8_t> named = {0xaa, 0x01, 0xbb, 0x02};
  EXPECT_EQ(mesh.waysBack()[0].path, named) << "the claim's own hops, not the way out backwards";
  EXPECT_EQ(mesh.waysBack()[0].from, mm::WayHome::Claim);
  EXPECT_NE(logOf(body).find("the claim names the way home: 2 hop(s), told as they are and not reversed"),
            std::string::npos)
      << logOf(body);
  EXPECT_NE(logOf(body).find("way back aa01/bb02 (claim)"), std::string::npos) << logOf(body);
}

TEST_F(RunnerTest, AClaimThatNamesNoWayHomeTellsTheWayOutReversedPacketForPacketAsBefore) {
  // Every claim the server writes today, which is all of them: no `path.home`, so the way back is
  // the way out reversed and the job's log is the line it was.
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body = run(fake::Job(12704, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .alongPath({"ef15", "f77b"}));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(framesOf(mesh), "wayback login request request") << logOf(body);
  ASSERT_EQ(mesh.waysBackCount(), 1);
  const std::vector<uint8_t> reversed = {0xf7, 0x7b, 0xef, 0x15};
  EXPECT_EQ(mesh.waysBack()[0].path, reversed);
  EXPECT_EQ(mesh.waysBack()[0].from, mm::WayHome::Reversed);
  EXPECT_NE(logOf(body).find("way back f77b/ef15 (reversed), "), std::string::npos) << logOf(body);
  EXPECT_EQ(logOf(body).find("the claim names the way home"), std::string::npos) << logOf(body);
  EXPECT_EQ(logOf(body).find("came home by"), std::string::npos) << logOf(body);
}

TEST_F(RunnerTest, ANoneJobWhoseClaimChangesTheWayHomeIsToldAgainAndOneThatDoesNotIsNot) {
  // Task p1.33-97's table holds the way back that **went out**, so the question it answers is
  // *has this repeater been told this way back* - and `path.home` is part of that answer. Three
  // jobs that make no login: the first tells one, the second names the same way home and tells
  // none, the third names another and tells one more.
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string first = run(fake::Job(12705, "status")
                                    .atClass("acl")
                                    .leasedUntil(kLease)
                                    .withAclLevel(mm::kPermReadOnly)
                                    .alongPath({"ef15", "f77b"})
                                    .withWayHome({"aa01", "bb02"})
                                    .loggingInToNobody());
  EXPECT_EQ(outcomeOf(first), "ok");
  EXPECT_EQ(framesOf(mesh), "wayback request request") << "a status asks for the owner info too: "
                                                      << logOf(first);
  ASSERT_EQ(mesh.waysBackCount(), 1);
  EXPECT_EQ(mesh.waysBack()[0].from, mm::WayHome::Claim);

  mesh.forgetSends();
  const std::string same = run(fake::Job(12706, "telemetry")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .alongPath({"ef15", "f77b"})
                                   .withWayHome({"aa01", "bb02"})
                                   .loggingInToNobody());
  EXPECT_EQ(outcomeOf(same), "ok");
  EXPECT_EQ(framesOf(mesh), "request") << "the repeater already holds this way home: " << logOf(same);
  EXPECT_EQ(mesh.waysBackCount(), 0);

  mesh.forgetSends();
  const std::string moved = run(fake::Job(12707, "telemetry")
                                    .atClass("acl")
                                    .leasedUntil(kLease)
                                    .withAclLevel(mm::kPermReadOnly)
                                    .alongPath({"ef15", "f77b"})
                                    .withWayHome({"cc03", "dd04"})
                                    .loggingInToNobody());
  EXPECT_EQ(outcomeOf(moved), "ok");
  EXPECT_EQ(framesOf(mesh), "wayback request") << logOf(moved);
  ASSERT_EQ(mesh.waysBackCount(), 1);
  const std::vector<uint8_t> named = {0xcc, 0x03, 0xdd, 0x04};
  EXPECT_EQ(mesh.waysBack()[0].path, named);
}

TEST_F(RunnerTest, AReusedSessionWhoseClaimChangesTheWayHomeIsToldAgain) {
  // A session remembers the path it was opened along; `path.home` is what the repeater was told
  // to answer **back** along, and a claim that moves it owes a telling of its own.
  mesh.grant(self(), mm::kPermReadOnly);
  run(fake::Job(12708, "status")
          .atClass("acl")
          .leasedUntil(kLease)
          .withAclLevel(mm::kPermReadOnly)
          .alongPath({"ef15", "f77b"})
          .withWayHome({"aa01", "bb02"}));
  mesh.forgetSends();

  const std::string body = run(fake::Job(12709, "telemetry")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .alongPath({"ef15", "f77b"})
                                   .withWayHome({"cc03", "dd04"}));
  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_NE(logOf(body).find("session reused"), std::string::npos) << logOf(body);
  EXPECT_EQ(framesOf(mesh), "wayback request") << logOf(body);
  EXPECT_NE(logOf(body).find("way back again (the claim's way home changed)"), std::string::npos) << logOf(body);
}

TEST_F(RunnerTest, ADiscoverReportsTheWayHomeItsFloodedReplyProved) {
  // `discover` floods a login and reports the path its reply came back along. The result now says
  // **both**: `hops`, the way out the reply's payload named, and `home`, the hops the reply itself
  // came by - last of the `path` record, as `PathInfo` has it.
  mesh.setAdminPassword("adm1n-pass");
  mesh.setReturnPath({0x69, 0x33, 0x89, 0xb8}, 2);
  mesh.setFloodReplyCameHomeBy({0x89, 0xb8, 0x69, 0x33}, 2);
  const std::string body = run(fake::Job(12710, "discover")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withNoPath());

  EXPECT_EQ(outcomeOf(body), "ok");
  const std::string data = dataOf(body);
  EXPECT_NE(data.find("\"hops\":[\"6933\",\"89b8\"]"), std::string::npos) << data;
  EXPECT_NE(data.find("\"home\":[\"89b8\",\"6933\"]"), std::string::npos) << data;
  EXPECT_LT(data.find("\"learnedAt\""), data.find("\"home\"")) << "home is last of the record: " << data;
  EXPECT_NE(logOf(body).find("the reply itself came home by 2 hop(s), which is the way home"), std::string::npos)
      << logOf(body);
}

TEST_F(RunnerTest, ARouteFloodReportsTheWayHomeAndADirectDiscoverReportsNone) {
  // A `route.flood` is one flooded login and its reply, so it proves a way home the same way.
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.setReturnPath({0x69, 0x33}, 2);
  mesh.setFloodReplyCameHomeBy({0x4a, 0x1c}, 2);
  const std::string flooded = run(fake::Job(12711, "route.flood")
                                      .atClass("acl")
                                      .leasedUntil(kLease)
                                      .withAclLevel(mm::kPermReadOnly)
                                      .withNoPath());
  EXPECT_EQ(outcomeOf(flooded), "ok");
  EXPECT_NE(dataOf(flooded).find("\"home\":[\"4a1c\"]"), std::string::npos) << dataOf(flooded);

  // And a discover along a path the server already knows: the login goes out **direct**, its reply
  // is no path return at all, and nothing proved a way home - so the member is absent.
  mesh.forgetSends();
  const std::string direct = run(fake::Job(12712, "discover")
                                     .atClass("admin")
                                     .leasedUntil(kLease)
                                     .withAdminPassword("adm1n-pass")
                                     .alongPath({"ef15", "f77b"}));
  EXPECT_EQ(outcomeOf(direct), "ok");
  EXPECT_NE(dataOf(direct).find("\"hops\":[\"ef15\",\"f77b\"]"), std::string::npos) << dataOf(direct);
  EXPECT_EQ(dataOf(direct).find("\"home\""), std::string::npos)
      << "the reply did not come flooded, so nothing proved a way home: " << dataOf(direct);
}

// ---------------------------------------------------------------------------------------------
// A job says its paths (task p1.34-99; meshmaster.dk's task p4.65-297)
//
// Job 83257 of 17 December 2026 was a `telemetry` from Kibaek through DK_6933_Kibaek to TwinOak
// Nr Snede: twelve packets with the ways back, seven of them asking, one answer. Its log said *no
// reply (direct)* six times and named no hop at all, and the hop had in fact relayed ten of the
// twelve - which took seven hours of MeshView's packets read by hand to learn, of air this exit
// node had heard with its own radio.
//
// Three members now say it in the result: `pathHome` and `pathHomeFrom`, the way back this job
// told and where its hops came from, and `air`, what the job sent through a hop and what came
// back. It is **evidence and nothing else**: nothing waits, retries or fails on a relay heard or
// not heard, which the last test of this block is what proves.

TEST_F(RunnerTest, AJobThatToldTheWayOutReversedSaysReversed) {
  // The ordinary job: the claim names the hops out, nothing has taught another way home, and the
  // way back told is those hops backwards.
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body = run(fake::Job(12720, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .alongPath({"ef15", "f77b"}));

  EXPECT_EQ(outcomeOf(body), "ok");
  ASSERT_EQ(mesh.waysBackCount(), 1);
  EXPECT_EQ(mesh.waysBack()[0].from, mm::WayHome::Reversed);
  EXPECT_EQ(pathHomeOf(body), "[\"f77b\",\"ef15\"]") << "the way out, backwards: " << body;
  EXPECT_EQ(pathHomeFromOf(body), "reversed") << body;
}

TEST_F(RunnerTest, AJobThatToldAFloodedReplysPathSaysFlood) {
  // The flood-taught way home of task p1.34-98: the reply to a flooded login came back by hops of
  // its own, and those are what was told - so the result says `flood` and the hops are the reply's
  // own, in the order they were travelled and not reversed.
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.setReturnPath({0x69, 0x33, 0x89, 0xb8}, 2);            // out: 6933 -> 89b8
  mesh.setFloodReplyCameHomeBy({0x4a, 0x1c, 0x7f, 0x02}, 2);  // home: 4a1c -> 7f02
  const std::string body = run(fake::Job(12721, "telemetry")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withNoPath());

  EXPECT_EQ(outcomeOf(body), "ok");
  ASSERT_EQ(mesh.waysBackCount(), 1);
  EXPECT_EQ(mesh.waysBack()[0].from, mm::WayHome::Flood);
  EXPECT_EQ(pathHomeOf(body), "[\"4a1c\",\"7f02\"]") << body;
  EXPECT_EQ(pathHomeFromOf(body), "flood") << body;
}

TEST_F(RunnerTest, AJobThatToldTheClaimsWayHomeSaysClaim) {
  // `path.home` on the claim: the server naming the way back itself. Told as it is, and the result
  // says so - which is how MeshMaster can see that its own hops were the ones used.
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body = run(fake::Job(12722, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .alongPath({"ef15", "f77b"})
                                   .withWayHome({"aa01", "bb02"}));

  EXPECT_EQ(outcomeOf(body), "ok");
  ASSERT_EQ(mesh.waysBackCount(), 1);
  EXPECT_EQ(mesh.waysBack()[0].from, mm::WayHome::Claim);
  EXPECT_EQ(pathHomeOf(body), "[\"aa01\",\"bb02\"]") << "the claim's own hops: " << body;
  EXPECT_EQ(pathHomeFromOf(body), "claim") << body;
}

TEST_F(RunnerTest, AJobThatToldAWayBackTwiceReportsTheLastOneAndNotAList) {
  // **The last one told**, where a job told more than one (the contract). The first way back is
  // dropped by a repeater whose access list does not hold this key yet, the login that writes that
  // entry is answered with a flood, and the way back goes once more before the request - two
  // tellings in one job, and **one** pair in the result: the hops and the word of
  // `waysBack()[1]`, which is the second of them, and no second `pathHome` anywhere.
  mesh.loseTheNextWaysBack(1);
  const std::string body = run(fake::Job(12723, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .alongPath({"ef15", "f77b"}));

  EXPECT_EQ(outcomeOf(body), "ok");
  ASSERT_EQ(mesh.waysBackCount(), 2) << logOf(body);
  EXPECT_EQ(pathHomeFromOf(body), mm::wayHomeName(mesh.waysBack()[1].from)) << body;
  EXPECT_EQ(pathHomeOf(body), "[\"f77b\",\"ef15\"]") << body;
  EXPECT_EQ(body.find("\"pathHome\"", body.find("\"pathHome\"") + 1), std::string::npos)
      << "one pair, and not one per telling: " << body;
}

TEST_F(RunnerTest, SevenPacketsThroughAHopSixRelaysHeardAndOneAnswerAreWhatTheAirSays) {
  // Job 83257's own shape, built out of the pieces that make it: a neighbours read through one hop
  // whose first login went unanswered, whose login was then answered with a flood - so the way back
  // went a third time - and whose one page was never answered at either try.
  //
  // Seven packets left this exit node through the hop: two ways back, two logins and the three
  // tries of the page. Six of them the hop was heard relaying on and the seventh it was not; five
  // of them asked for an answer, and **one** answer came, which was the second login.
  //
  // (Job 83257 itself was three ways back, two logins and two tries of the page, which is what
  // this test built until task p1.38-105: a way back goes once a job now and not before each try
  // of a login, and a request has three tries. The count is still seven, by coincidence.)
  mesh.theFirstHopRelays({{true, 0}, {true, 0}, {true, 0}, {true, 0}, {true, 0}, {true, 0}, {false, 0}});
  mesh.beSilentToTheNextLogins(1);
  mesh.setNeighbours({fake::NeighbourEntry{repeater(), 342u, 29}});
  mesh.silenceTheNeighboursPageFrom(1);
  const std::string body = run(fake::Job(12724, "neighbours")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .alongPath({"6933"}));

  EXPECT_EQ(airOf(body), "{\"sent\":7,\"relayHeard\":6,\"asked\":5,\"answered\":1}") << logOf(body) << "\n" << body;
  // And the log says, of each send, whether the hop was heard with it - which is the whole of what
  // the seven hours of MeshView were read for.
  const std::string log = logOf(body);
  EXPECT_NE(log.find("direct via 6933, relayed"), std::string::npos) << log;
  EXPECT_NE(log.find("direct via 6933, relay not heard"), std::string::npos) << log;
}

TEST_F(RunnerTest, ARelayHeardAfterTheWindowIsNotCounted) {
  // The window is the wait for the send's own answer, and five seconds for a way back. A hop
  // heard relaying a packet a minute later is a hop that relayed something: it says nothing about
  // whether this packet got where it was going in time, so it is not counted. The packets are
  // still counted - `sent` is the sends, heard or not.
  mesh.theFirstHopRelaysEverything(60000);
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body = run(fake::Job(12725, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .alongPath({"ef15", "f77b"}));

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(airOf(body), "{\"sent\":4,\"relayHeard\":0,\"asked\":3,\"answered\":3}") << logOf(body) << "\n" << body;
  EXPECT_NE(logOf(body).find("relay not heard"), std::string::npos) << logOf(body);
  EXPECT_EQ(logOf(body).find(", relayed"), std::string::npos) << logOf(body);
}

TEST_F(RunnerTest, AJobWithNoHopHasNoAir) {
  // A direct neighbour: the claim's path is a known path of **zero** hops, so no packet of this
  // job went through a hop and there is no first hop to have heard. `air` is absent - not a record
  // of zeroes, which would say *nothing relayed mine* where the truth is *there was no hop*.
  mesh.theFirstHopRelaysEverything();
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body = run(fake::Job(12726, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .asDirectNeighbour());

  EXPECT_EQ(outcomeOf(body), "ok");
  EXPECT_EQ(airOf(body), "") << "no hop, so nothing to hear: " << body;
  EXPECT_EQ(body.find("\"air\""), std::string::npos) << body;
  // The way back was still told, and the result still says which - a pair of no hops tells the
  // empty path, and that is `reversed` all the same.
  EXPECT_EQ(pathHomeOf(body), "[]") << body;
  EXPECT_EQ(pathHomeFromOf(body), "reversed") << body;
}

TEST_F(RunnerTest, AJobWhoseRelayIsNeverHeardRunsAndRetriesAndEndsExactlyAsBefore) {
  // The listening is evidence and nothing else: a hop never heard relaying anything is a hop that
  // may well have relayed everything, and nothing waits, is sent again or fails on it. So this
  // read is packet for packet, retry for retry and outcome for outcome the read of
  // `AGrantWhoseLineNeverArrivedIsSentOnceMoreAndThenConfirmed`: one way back, one login, the line
  // lost, the line again, and `ok`. The only difference anywhere is the clause on each send of
  // the log and the `air` beside the result - and `relayHeard` 0 is the strongest case for that,
  // because it is the reading on which acting would have cost this job its answer.
  mesh.theFirstHopIsNeverHeard();
  mesh.loseTheNextLines("get name", 1);
  const std::string body = run(fake::Job(12727, "config.read")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .alongPath({"ef15", "f77b"})
                                   .withPayload("{\"keys\":[\"name\"]}"));

  EXPECT_EQ(outcomeOf(body), "ok") << logOf(body);
  EXPECT_EQ(failedAtOf(body), "") << body;
  EXPECT_EQ(mesh.timesSent("get name"), 2) << "lost once, sent again once, and not a packet more";
  EXPECT_NE(logOf(body).find("cli 'get name' try 1 of 3: no reply"), std::string::npos) << logOf(body);
  EXPECT_NE(logOf(body).find("cli 'get name' try 2 of 3: ok"), std::string::npos) << logOf(body);
  EXPECT_NE(dataOf(body).find("\"name\""), std::string::npos) << "the answer the second try got: " << dataOf(body);
  // What did change: the evidence beside the result, and the clause the log puts on each send.
  EXPECT_NE(airOf(body).find("\"relayHeard\":0"), std::string::npos) << body;
  EXPECT_NE(logOf(body).find("relay not heard"), std::string::npos) << logOf(body);
  EXPECT_EQ(logOf(body).find(", relayed"), std::string::npos) << logOf(body);
}

TEST_F(RunnerTest, TheLogOfAJobThroughTwoHopsNamesBothHopsInTheWayBackAndInASend) {
  // What Thomas asked for on 17 December: *i'd like to log it on the job! So its easier to see in
  // the logs*. Two hops, named in the way back and named again on every send that went through
  // them - the way back in the order it was told, the send in the order it goes out.
  mesh.theFirstHopRelaysEverything();
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body = run(fake::Job(12729, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .alongPath({"6933", "89b8"}));

  EXPECT_EQ(outcomeOf(body), "ok");
  const std::string log = logOf(body);
  EXPECT_NE(log.find("way back 89b8/6933 (reversed), "), std::string::npos) << "the way back, hop by hop: " << log;
  EXPECT_NE(log.find("(direct via 6933/89b8, relayed"), std::string::npos) << "and the send, hop by hop: " << log;
  // Both hops, in both lines, and the same two as the claim's path.
  for (const char* hop : {"6933", "89b8"}) {
    EXPECT_NE(log.find(hop), std::string::npos) << hop << " is named nowhere in " << log;
  }
  EXPECT_EQ(pathHomeOf(body), "[\"89b8\",\"6933\"]") << body;
}

// ---------------------------------------------------------------------------------------------
// The result's log, one entry per line (task p1.10-38)
//
// `JobLog` joins its entries with a `'\n'`, as MeshMaster.Agent's `JobLog.Append` does, because
// *The agent's log* on a job's page keeps line breaks and several entries carry a `"; "` of
// their own - so a `"; "` between entries was a paragraph the page could not split back up.
// `logOf` unescapes, so a `'\n'` here is the `\n` the envelope carried.

// The entry the drop test fills the buffer with: 41 characters, so two kilobytes hold forty-eight
// of them and the forty-ninth is the one that makes the buffer drop - whole, since task p1.34-99,
// because `add` now measures the entry and drops the front rather than cut the newest line in half
// (a kilobyte held twenty-four of these). The format string is written out at both of its two uses
// rather than held in a variable, so that it stays a literal to `JobLog::add`'s printf attribute.
std::string filler(int i) {
  char text[64];
  std::snprintf(text, sizeof text, "entry %03d of a job that said a great deal", i);
  return text;
}

TEST(JobLog, ThreeEntriesAreThreeLines) {
  mm::JobLog log;
  log.add("a");
  log.add("b");
  log.add("c");
  EXPECT_EQ(std::string(log.text()), "a\nb\nc");

  // And the envelope carries them as `a\nb\nc`: JsonWriter escapes the byte, so the server
  // parses three lines out of one JSON string (JsonWriter.h's `escape`).
  mm::JobReport r;
  r.clientId = "1-a";
  r.outcome = mm::Outcome::Ok;
  r.log = log.text();
  char out[256];
  const size_t len = mm::writeJobResult(r, out, sizeof out);
  ASSERT_GT(len, 0u);
  EXPECT_NE(std::string(out, len).find("\"log\":\"a\\nb\\nc\""), std::string::npos) << std::string(out, len);
}

TEST(JobLog, AnEmptyLogIsNoLineAndOneEntryIsNoLineBreak) {
  mm::JobLog log;
  EXPECT_STREQ(log.text(), "");
  log.add("only this");
  EXPECT_STREQ(log.text(), "only this") << "one entry carries no separator at all";
  log.clear();
  EXPECT_STREQ(log.text(), "");
}

TEST(JobLog, FillingTheBufferDropsWholeEntriesSoTheFirstLineIsAWholeEntry) {
  mm::JobLog log;
  for (int i = 0; i < 200; i++) log.add("entry %03d of a job that said a great deal", i);
  const std::string text = log.text();
  ASSERT_LT(text.size(), 2048u) << "the two-kilobyte buffer still bounds it";

  // The oldest line left is an entry from its first character to its last, not the tail of one
  // cut at byte 512.
  const std::string first = text.substr(0, text.find('\n'));
  int which = -1;
  ASSERT_EQ(std::sscanf(first.c_str(), "entry %d of a job that said a great deal", &which), 1)
      << "the log starts mid-entry: " << first;
  ASSERT_GT(which, 0) << "nothing was dropped, so this test checked nothing";
  EXPECT_EQ(first, filler(which));

  // The newest entry is whole too, and the one before the first line is gone.
  EXPECT_NE(text.find(filler(199)), std::string::npos) << text;
  EXPECT_EQ(text.find(filler(which - 1)), std::string::npos) << text;
}

TEST(JobLog, AnEntryLongerThanHalfTheBufferIsCutButStillBounded) {
  mm::JobLog log;
  const std::string huge(5000, 'x');
  for (int i = 0; i < 5; i++) log.add("%s", huge.c_str());
  EXPECT_LT(std::strlen(log.text()), 2048u) << "there is no line break to cut at, so the half goes as it always did";
  EXPECT_GT(std::strlen(log.text()), 0u);

  // A short entry before one that long puts the only line break well before the half, so there
  // is none at or after it: the half goes, and the short entry with it.
  mm::JobLog mixed;
  mixed.add("the first entry, short");
  mixed.add("%s", huge.c_str());
  mixed.add("%s", huge.c_str());
  EXPECT_EQ(std::string(mixed.text()).find("the first entry, short"), std::string::npos) << mixed.text();
}

TEST_F(RunnerTest, TheLogOfARealJobIsOneEntryPerLine) {
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body = run(fake::Job(12420, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withPayload("{\"version\":false}"));
  const std::string log = logOf(body);
  ASSERT_NE(log.find('\n'), std::string::npos) << "the entries are joined by a line break: " << body;
  EXPECT_EQ(log.substr(0, log.find('\n')).rfind("job 12420 status for repeater", 0), 0u)
      << "the first line is the whole of the first entry: " << log;
  EXPECT_NE(body.find("\\n"), std::string::npos) << "and the envelope escaped it: " << body;
}

// ---------------------------------------------------------------------------------------------
// A region load is closed (task p1.33-96; meshmaster.dk's task p4.64-294)
//
// A repeater in `region load` reads **every** console line as a region name and answers none of
// them, and nothing but one blank line takes it out again (MyMesh.cpp:1335-1367 at the pin). That
// is what Ebeltoft was for eighteen days: a job's own `set tx 20` loaded as a region, answered
// with nothing, and read here as a repeater off the air. The one line that ends it goes out
// where this job may have found such a mode, and its answer says which it was: `OK - loaded N`
// is a load that really was open, `Unknown command` is a console that was never in one
// (CommonCLI.cpp:444-445 answers the same blank line there), and three unanswered tries are a
// console nothing more is sent to.

// (1) The claim's own member: the line goes out before this job's first console line, and the
// job's line then runs - which it could not have done one send earlier.
TEST_F(RunnerTest, AClaimThatSaysCloseRegionLoadSendsThatLineFirstAndTheJobsLineThenRuns) {
  mesh.putInRegionLoad(7);  // the repeater has been loading regions since somebody walked away
  const std::string body = run(fake::Job(12440, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"command\":\"ver\"}")
                                   .closingTheRegionLoad());

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  const std::vector<std::string> lines = mesh.lines();
  const std::vector<std::string> prefixes = mesh.linePrefixes();
  ASSERT_EQ(lines.size(), 2u) << "the closing line and the job's own, and nothing else";
  EXPECT_EQ(lines[0], " ") << "the line that ends a region load goes first";
  EXPECT_EQ(prefixes[0], "") << "bare: handleCommand answers it before it reads a prefix";
  EXPECT_EQ(lines[1], "ver") << "and then the job's own line, on a console that runs it again";
  EXPECT_FALSE(mesh.inRegionLoad()) << "the load is closed";
  EXPECT_EQ(regionLoadOf(body), "{\"state\":\"closed\",\"tries\":1,\"regions\":7}") << body;
  EXPECT_EQ(transactionsOf(body), 3) << "the login, the closing line, and the job's own line";
  EXPECT_NE(dataOf(body).find("v1.17.1"), std::string::npos) << "the line really ran: " << dataOf(body);
  EXPECT_NE(logOf(body).find("7 region(s) loaded"), std::string::npos) << body;
}

// (2) The same claim against a console that is in no such mode: the line is answered `Unknown
// command`, which is `none` - and the job carries on exactly as it would have without the member.
TEST_F(RunnerTest, TheSameClaimAgainstAConsoleInNoSuchModeSaysNoneAndTheJobsLineIsAnswered) {
  const std::string body = run(fake::Job(12441, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"command\":\"ver\"}")
                                   .closingTheRegionLoad());

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  const std::vector<std::string> lines = mesh.lines();
  ASSERT_EQ(lines.size(), 2u);
  EXPECT_EQ(lines[0], " ") << "sent whatever the repeater is doing: nothing here knows which it is";
  EXPECT_EQ(lines[1], "ver");
  EXPECT_EQ(regionLoadOf(body), "{\"state\":\"none\",\"tries\":1}") << "no count, because no load was open";
  EXPECT_EQ(transactionsOf(body), 3) << "the login, the closing line, and the job's own line";
  EXPECT_NE(dataOf(body).find("v1.17.1"), std::string::npos) << dataOf(body);
  EXPECT_NE(logOf(body).find("no region load is open here"), std::string::npos) << body;
}

// (3) Three tries and no answer: whether a load is open is **not known** - and since task
// p1.36-102 nothing of the job is withheld for that. Three silences on a two-hop path are 64 in
// 100 and say nothing about the mode; a line read as a region name does nothing anyway, because it
// has no indent; and an answer to the job's own line would say the console was open all along. Job
// 87222 of 19 December is what this used to be: it logged in, sent the closing line three times
// and ended with its `advert` never sent.
TEST_F(RunnerTest, AClosingLineNobodyAnswersStillLetsTheJobsOwnLineGoOutAndSaysUnanswered) {
  mesh.putInRegionLoad(2);
  mesh.silenceLine(" ");  // the one line that could end the mode never arrives
  const std::string body = run(fake::Job(12442, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withPayload("{\"command\":\"ver\"}")
                                   .closingTheRegionLoad());

  EXPECT_EQ(mesh.timesSent(" "), 3) << "three tries at most, and there is no fourth";
  // `ver` only asks, so since task p1.38-105 it has three tries in this job too, which logs in.
  EXPECT_EQ(mesh.cliLines(), 6) << "the three tries and the one line this job was claimed for, three times";
  // And then the job's own line, whatever came of them. It is read back here **with its reflected
  // prefix still on it**: `handleCommand` answers the region-load branch before it reads a prefix
  // at all (FakeMesh's `cli-prefix` note), so a console really in the mode stores `a7|ver` as a
  // region name rather than `ver`. That is the mode, not this task - what this asserts is that the
  // line went out at all after three closing lines nobody answered.
  const std::vector<std::string> sent = mesh.lines();
  ASSERT_EQ(sent.size(), 6u) << "the three tries and the one line this job was claimed for, three times";
  const std::string own = sent.back();
  EXPECT_EQ(own.size() > 3 ? own.substr(own.size() - 3) : own, "ver")
      << "and then the job's own line, whatever came of them: " << own;
  EXPECT_EQ(regionLoadOf(body), "{\"state\":\"unanswered\",\"tries\":3}")
      << "not known: the server makes no mark and takes none off: " << body;
  // This repeater really is in the mode, so its own line was read as a region and answered with
  // nothing - which is a silence like any other, and the job ends there.
  EXPECT_EQ(outcomeOf(body), "unreachable") << body;
  EXPECT_EQ(failedAtOf(body), "request") << body;
  EXPECT_EQ(transactionsOf(body), 7) << "the login, the three tries, and the job's own line three times";
  EXPECT_NE(logOf(body).find("this job's own lines go out all the same"), std::string::npos) << body;
  // The restore is not sent, and for the honest reason: the job ended `unreachable`, so a line
  // sent now would go into the same silence. The session is dropped and the next login puts the
  // entry right, which is the remedy that branch has always named.
  EXPECT_EQ(mesh.timesSent("setperm " + self() + " 1"), 0) << "nothing is sent into a silence";
  EXPECT_NE(logOf(body).find("the next login from this key will put it right"), std::string::npos) << body;
}

// (4) **An unanswered console line is followed by no closing line** (task p1.36-102). Until that
// task a line nobody answered, in a job the repeater had answered, earned the line that ends a
// region load - three more packets to find out. On the path that answers one exchange in seven
// those three were lost at the same rate, and jobs 87187 and 87188 of 19 December reported a
// console that reads every line as a region name because of it, minutes after job 87186 had `OK`
// to `set name` from the very same console. Silence is what such a path sounds like. The way to
// close a load is now the claim's `closeRegionLoad` and nothing else.
TEST_F(RunnerTest, AConsoleLineNobodyAnsweredIsFollowedByNoClosingLine) {
  mesh.putInRegionLoad(3);
  const std::string body = run(fake::Job(12443, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"command\":\"set tx 20\"}"));

  EXPECT_EQ(outcomeOf(body), "unreachable") << body;
  EXPECT_EQ(mesh.timesSent(" "), 0) << "not one closing line: silence buys no packets";
  EXPECT_EQ(mesh.cliLines(), 1) << "the job's own line, once, and nothing after it";
  EXPECT_EQ(regionLoadOf(body), "") << "no such line was sent, so the result says nothing of one: " << body;
  EXPECT_TRUE(mesh.inRegionLoad()) << "the load is still open, and the claim is what will close it";
  EXPECT_EQ(transactionsOf(body), 2) << "the login and the line";
}

// (5) A job that puts no line on a console ignores the member: `region load` is handleCommand's
// mode and a binary request never passes through it, so a status read of such a repeater is the
// status read it always was - and nothing of it closes the load.
TEST_F(RunnerTest, AJobThatSendsNoConsoleLineIgnoresTheClaimsMember) {
  mesh.putInRegionLoad(4);
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body = run(fake::Job(12444, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .closingTheRegionLoad());

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.cliLines(), 0) << "a status read is a request, and handleRequest knows no such mode";
  EXPECT_EQ(regionLoadOf(body), "") << "no line was sent, so the result says nothing of one: " << body;
  EXPECT_TRUE(mesh.inRegionLoad()) << "and nothing of this job closed the load";
}

// ---------------------------------------------------------------------------------------------
// A job on the access list (task p1.33-97; meshmaster.dk's task p4.64-296)
//
// A repeater answers a status, a telemetry or a neighbour request from **any** key its access list
// holds with no login at all, and runs a console line for a key at **admin** with none. What logged
// in before every job was this exit node. A claim that says `login: none` sends its request or its
// line and nothing before it; the eleven tests below are the contract's own table, and the last of
// them is the rail that a claim of today's shape sends exactly what it sent before this task.

// (1) The whole of it in one line: a `status` marked `none` at level 1, against a repeater this
// exit node has already told the way back to, is **one packet**.
TEST_F(RunnerTest, AStatusMarkedNoneAtLevelOneSendsOnePacketTheRequest) {
  mesh.grant(self(), mm::kPermReadOnly);
  // An ordinary read first, which is what told the way back: login, request, and the PATH packet
  // before the login. The table remembers it for as long as this board is up.
  run(fake::Job(12450, "status")
          .atClass("acl")
          .leasedUntil(kLease)
          .withAclLevel(mm::kPermReadOnly)
          .withPayload("{\"version\":false}"));
  ASSERT_EQ(runner.waysBack().count(), 1u) << "the first read told the way back";
  const size_t before = mesh.frames().size();

  const std::string body = run(fake::Job(12451, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withPayload("{\"version\":false}")
                                   .loggingInToNobody());

  const std::vector<std::string> frames = mesh.frames();
  ASSERT_EQ(frames.size(), before + 1) << "one packet and no more";
  EXPECT_EQ(frames[before], "request") << "and that packet is the request itself";
  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(transactionsOf(body), 1) << "where a read of this pair cost two before this task";
  EXPECT_EQ(loginOf(body), "none") << body;
  EXPECT_EQ(loggedInAsOf(body), "") << "no login was made, so no login fell short: " << body;
  EXPECT_EQ(repeaterClockOf(body), "") << "and no login reply carried the repeater's clock";
  EXPECT_NE(logOf(body).find("no login (acl read-only, on the access list)"), std::string::npos) << body;
}

// (2) The way back, told when it is owed and not otherwise: the first such job after this board
// started sends the PATH packet and the request, and the second sends the request alone.
TEST_F(RunnerTest, TheFirstNoneJobAfterAStartTellsTheWayBackAndTheSecondSendsTheRequestAlone) {
  mesh.grant(self(), mm::kPermReadOnly);
  EXPECT_EQ(runner.waysBack().count(), 0u) << "nothing has been told yet";

  const std::string first = run(fake::Job(12452, "status")
                                    .atClass("acl")
                                    .leasedUntil(kLease)
                                    .withAclLevel(mm::kPermReadOnly)
                                    .withPayload("{\"version\":false}")
                                    .loggingInToNobody());
  EXPECT_EQ(outcomeOf(first), "ok") << first;
  EXPECT_EQ(mesh.frames(), (std::vector<std::string>{"wayback", "request"}));
  EXPECT_EQ(runner.waysBack().count(), 1u);
  EXPECT_NE(logOf(first).find("way back (the first send to this repeater along this path)"), std::string::npos)
      << first;

  const std::string second = run(fake::Job(12453, "status")
                                     .atClass("acl")
                                     .leasedUntil(kLease)
                                     .withAclLevel(mm::kPermReadOnly)
                                     .withPayload("{\"version\":false}")
                                     .loggingInToNobody());
  EXPECT_EQ(outcomeOf(second), "ok") << second;
  EXPECT_EQ(mesh.frames(), (std::vector<std::string>{"wayback", "request", "request"}))
      << "the second job tells none: the repeater keeps the path in flash with the entry";
  EXPECT_EQ(mesh.waysBackCount(), 1);
  // And the console says so, beside the sessions.
  const std::string report = sessionsReport();
  EXPECT_NE(report.find("way back  1 repeater(s) of 8 slots"), std::string::npos) << report;
  EXPECT_NE(report.find("2 hop(s)"), std::string::npos) << report;
}

// (3) A console line on the entry: `onPeerDataRecv` runs one for a key at admin, login or not. The
// claim carries no password at all, so none can be read - and nothing was raised, so no `setperm`
// follows.
TEST_F(RunnerTest, ACliMarkedNoneAtLevelThreeSendsItsLineAndNoLoginAndNoRestore) {
  mesh.grant(self(), mm::kPermAdmin);
  const std::string body = run(fake::Job(12454, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermAdmin)
                                   .withPayload("{\"command\":\"ver\"}")
                                   .loggingInToNobody());

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.logins(), 0) << "no login of any kind";
  EXPECT_EQ(mesh.loginsWithMaterial(), 0) << "and so no password was read";
  EXPECT_EQ(mesh.lines(), (std::vector<std::string>{"ver"})) << "the job's own line, and nothing else";
  EXPECT_EQ(mesh.timesSent("setperm " + self() + " 3"), 0) << "nothing was raised, so nothing is put back";
  EXPECT_EQ(transactionsOf(body), 1) << "the line alone, where it was the login and the line";
  EXPECT_EQ(loginOf(body), "none") << body;
  EXPECT_NE(dataOf(body).find("v1.17.1"), std::string::npos) << "the line really ran: " << dataOf(body);
  // A consequence worth naming: the firmware level comes off a login reply, so a job that makes no
  // login does not know it and its lines carry no reflected prefix (task p1.10-49) - unless its
  // claim says the level, which is task p1.36-103 and which this claim does not.
  EXPECT_EQ(mesh.prefixOf("ver"), "") << "no login, no level in the claim, no prefix";
}

// (4) The word alone is not enough: a console line needs admin, and a pair at read-write cannot
// carry one. Nothing goes on the air at all.
TEST_F(RunnerTest, ACliMarkedNoneAtLevelTwoSendsNothingAndEndsUnauthorized) {
  mesh.grant(self(), mm::kPermAdmin);
  const std::string body = run(fake::Job(12455, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadWrite)
                                   .withPayload("{\"command\":\"ver\"}")
                                   .loggingInToNobody());

  EXPECT_EQ(outcomeOf(body), "unauthorized") << body;
  EXPECT_EQ(mesh.sendCount(), 0) << "not one packet";
  EXPECT_EQ(mesh.frames().size(), 0u) << "and not a way back either";
  EXPECT_EQ(transactionsOf(body), 0);
  EXPECT_EQ(failedAtOf(body), "") << "nothing was asked of the repeater, so no step is named: " << body;
  EXPECT_EQ(loginOf(body), "none") << "no login was made, which is what keeps this off the pair's record: " << body;
  EXPECT_EQ(loggedInAsOf(body), "") << body;
  EXPECT_NE(logOf(body).find("needs level 3 on the repeater's access list and this claim carries 2"),
            std::string::npos)
      << body;
}

// (5) The day's login: no `login` member, class `admin`, `acl` 3 and **no password**. The material
// is the blank login, which a repeater answers at the level of the entry it holds - and at admin
// the job runs with no restore after it, because nothing was raised.
TEST_F(RunnerTest, ClassAdminAtAclThreeWithNoPasswordMakesABlankLoginAndThenTheLine) {
  mesh.grant(self(), mm::kPermAdmin);
  const std::string body = run(fake::Job(12456, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermAdmin)
                                   .withPayload("{\"command\":\"ver\"}"));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.logins(), 1) << "one login, which is the day's";
  EXPECT_EQ(mesh.loginsWithMaterial(), 0) << "and it carried no password at all";
  EXPECT_EQ(mesh.lines(), (std::vector<std::string>{"ver"}));
  EXPECT_EQ(mesh.timesSent("setperm " + self() + " 3"), 0) << "a claim at admin restores nothing";
  EXPECT_EQ(transactionsOf(body), 2) << "the blank login and the line";
  EXPECT_EQ(loginOf(body), "") << "it logged in, so the result says nothing about a login: " << body;
  EXPECT_NE(repeaterClockOf(body), "") << "and that login is what the repeater's clock is read from: " << body;
}

// (5b) The same claim against a repeater whose access list no longer holds this key at admin: the
// blank login is answered at the entry's own level, and a level below admin is `unauthorized` with
// the tier - the evidence that the grant is gone or demoted.
TEST_F(RunnerTest, TheDaysLoginAnsweredBelowAdminIsUnauthorizedWithTheTier) {
  mesh.grant(self(), mm::kPermReadOnly);  // demoted since the grant was proved
  const std::string body = run(fake::Job(12457, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermAdmin)
                                   .withPayload("{\"command\":\"ver\"}"));

  EXPECT_EQ(outcomeOf(body), "unauthorized") << body;
  EXPECT_EQ(mesh.logins(), 1);
  EXPECT_EQ(mesh.cliLines(), 0) << "nothing is sent to a console that will not run it";
  EXPECT_EQ(loggedInAsOf(body), "read-only") << body;
  EXPECT_EQ(loginOf(body), "") << "a login was made: " << body;
  EXPECT_EQ(failedAtOf(body), "login") << body;
}

// (6) **Three requests, no login, and `unreachable`** (task p1.36-102). Job 87174 of 19 December
// was a `status` of TwinOak Brædstrup with no login: the request twice, the way back and a login
// by key to learn why, and not one of the four was answered. A login that is not answered says
// nothing, and on a path that answers one exchange in seven it is a packet lost at the same rate
// as the request. So the packet worth paying for is the same packet again, three times at most.
TEST_F(RunnerTest, ANoneStatusNobodyAnswersIsThreeRequestsAndNoLoginAndEndsUnreachable) {
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.beSilentAlways();
  const std::string body = run(fake::Job(12458, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withPayload("{\"version\":false}")
                                   .loggingInToNobody());

  EXPECT_EQ(outcomeOf(body), "unreachable") << body;
  EXPECT_EQ(mesh.requests(), 3) << "the same packet, three times at most";
  EXPECT_EQ(mesh.logins(), 0) << "and no login of any kind to learn why";
  EXPECT_EQ(transactionsOf(body), 3) << "three tries and nothing else";
  EXPECT_EQ(loginOf(body), "none") << "`afterSilence` is not written any more: " << body;
  EXPECT_EQ(loggedInAsOf(body), "") << "no login was made, so no login fell short: " << body;
  EXPECT_EQ(failedAtOf(body), "request") << body;
  EXPECT_NE(logOf(body).find("try 3 of 3: no reply"), std::string::npos) << body;
}

// (7) A console line that only asks, the same way: `get name` three times. The table in
// `agent/CliReplies.h` is what says it may be repeated - running it twice leaves the repeater as
// running it once does.
TEST_F(RunnerTest, ANoneCliOfGetNameNobodyAnswersIsSentThreeTimes) {
  mesh.grant(self(), mm::kPermAdmin);
  mesh.silenceLine("get name");
  const std::string body = run(fake::Job(12459, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermAdmin)
                                   .withPayload("{\"command\":\"get name\"}")
                                   .loggingInToNobody());

  EXPECT_EQ(outcomeOf(body), "unreachable") << body;
  EXPECT_EQ(mesh.timesSent("get name"), 3) << "three sends of the one line";
  EXPECT_EQ(mesh.logins(), 0);
  EXPECT_EQ(mesh.timesSent(" "), 0) << "and no line that ends a region load after them";
  EXPECT_EQ(transactionsOf(body), 3);
  EXPECT_EQ(loginOf(body), "none") << body;
}

// (8) And one that goes **once**, whatever the claim says: `reboot` is answered with nothing by
// design (`_board->reboot()` does not return), so a second send would report the reboot as never
// made and a third would be two packets after a repeater that is already restarting.
TEST_F(RunnerTest, ANoneCliOfRebootIsSentOnce) {
  mesh.grant(self(), mm::kPermAdmin);
  const std::string body = run(fake::Job(12460, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermAdmin)
                                   .withPayload("{\"command\":\"reboot\"}")
                                   .loggingInToNobody());

  EXPECT_EQ(mesh.timesSent("reboot"), 1) << "once, and once only";
  EXPECT_EQ(mesh.logins(), 0);
  EXPECT_EQ(transactionsOf(body), 1) << body;
  EXPECT_EQ(loginOf(body), "none") << body;
  EXPECT_NE(logOf(body).find("not sent again"), std::string::npos) << body;
}

// (9) **The way back after three jobs in a row that heard nothing** (task p1.36-102). A repeater
// that restarts reads this exit node's entry back from flash with its `out_path`, so it answers
// along a path this board may never have told it and nothing an exit node can see says so. Two
// silent jobs in a row are 73 in 100 on Braedstrup's path and say nothing; three are 64 in 100 and
// are the cheapest evidence there is.
TEST_F(RunnerTest, ThreeJobsInARowThatHeardNothingTellTheWayBackAgainAndTwoDoNot) {
  mesh.grant(self(), mm::kPermReadOnly);
  const auto read = [&](long long id) {
    return run(fake::Job(id, "status")
                   .atClass("acl")
                   .leasedUntil(kLease)
                   .withAclLevel(mm::kPermReadOnly)
                   .withPayload("{\"version\":false}")
                   .loggingInToNobody());
  };
  ASSERT_EQ(outcomeOf(read(12461)), "ok");
  ASSERT_EQ(mesh.waysBackCount(), 1) << "the first job of all told it";

  mesh.beSilentAlways();
  ASSERT_EQ(outcomeOf(read(12462)), "unreachable");
  ASSERT_EQ(outcomeOf(read(12463)), "unreachable");
  EXPECT_EQ(mesh.waysBackCount(), 1) << "two in a row buy nothing: that is what a lossy path sounds like";
  ASSERT_NE(runner.waysBack().slot(0), nullptr);
  EXPECT_EQ(runner.waysBack().slot(0)->silentJobs, 2);

  ASSERT_EQ(outcomeOf(read(12464)), "unreachable");
  EXPECT_EQ(mesh.waysBackCount(), 1) << "the third is the evidence, and it is read by the job after it";
  EXPECT_EQ(runner.waysBack().slot(0)->silentJobs, 3);

  const std::string fourth = read(12465);
  EXPECT_EQ(mesh.waysBackCount(), 2) << "told again, before this job's first request";
  EXPECT_NE(logOf(fourth).find("three jobs in a row to this repeater heard nothing"), std::string::npos) << fourth;
  EXPECT_EQ(runner.waysBack().slot(0)->silentJobs, 1) << "the telling spent the three, and this job heard nothing";
  // And a bench can read it: the console names the count beside the hops.
  const std::string report = sessionsReport();
  EXPECT_NE(report.find("1 job(s) in a row heard nothing"), std::string::npos) << report;
}

// (9b) Anything heard puts the count back: it counts jobs **in a row**, and one answered request
// says the repeater holds a way home after all.
TEST_F(RunnerTest, AJobThatHeardSomethingPutsTheCountOfSilentJobsBack) {
  mesh.grant(self(), mm::kPermReadOnly);
  const auto read = [&](long long id) {
    return run(fake::Job(id, "status")
                   .atClass("acl")
                   .leasedUntil(kLease)
                   .withAclLevel(mm::kPermReadOnly)
                   .withPayload("{\"version\":false}")
                   .loggingInToNobody());
  };
  ASSERT_EQ(outcomeOf(read(12466)), "ok");
  mesh.beSilent(6);  // the next two jobs, three tries each
  ASSERT_EQ(outcomeOf(read(12467)), "unreachable");
  ASSERT_EQ(outcomeOf(read(12468)), "unreachable");
  ASSERT_NE(runner.waysBack().slot(0), nullptr);
  ASSERT_EQ(runner.waysBack().slot(0)->silentJobs, 2);

  ASSERT_EQ(outcomeOf(read(12469)), "ok") << "the repeater answers again";
  EXPECT_EQ(runner.waysBack().slot(0)->silentJobs, 0) << "two in a row, then one heard: the row starts again";
  EXPECT_EQ(mesh.waysBackCount(), 1) << "and no way back was ever owed";
}

// (10) **The repeater's clock, off the first console reply of a job that made no login** (task
// p1.36-102). A CLI reply is a TXT_MSG whose first four bytes are `getCurrentTimeUnique()` on the
// repeater, exactly as a login reply's are - so a `none` job has a reading after all, which is
// what let `clock.sync` give up the login it was kept for.
TEST_F(RunnerTest, ANoneCliCarriesTheRepeatersClockFromItsReply) {
  mesh.grant(self(), mm::kPermAdmin);
  mesh.setRepeaterClock(kNow + 90);  // a minute and a half ahead of this board
  const std::string body = run(fake::Job(12470, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermAdmin)
                                   .withPayload("{\"command\":\"ver\"}")
                                   .loggingInToNobody());

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.logins(), 0) << "no login, and so no login reply";
  EXPECT_EQ(repeaterClockOf(body), std::to_string(kNow + 90)) << body;
  EXPECT_EQ(agentClockOf(body), std::to_string(kNow)) << "and this board's own at that moment: " << body;
  EXPECT_NE(logOf(body).find("the repeater's clock is read off this reply"), std::string::npos) << body;
}

// (10b) A `status` marked `none` sends no console line at all, so it has nothing to read a clock
// off and reports neither number - which is what every `none` job did before this task.
TEST_F(RunnerTest, ANoneStatusStillCarriesNoRepeatersClock) {
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string body = run(fake::Job(12471, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withPayload("{\"version\":false}")
                                   .loggingInToNobody());

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(repeaterClockOf(body), "") << body;
  EXPECT_EQ(agentClockOf(body), "") << "together or not at all: " << body;
}

// (11) **`clock.sync` on a claim that says `login: none`** (task p1.36-102). It is the console line
// `time <secs>` and nothing else; the login it used to make was there because the repeater's clock
// came off a login reply, and the reply to this very line carries it instead.
TEST_F(RunnerTest, AClockSyncRunsOnLoginNone) {
  mesh.grant(self(), mm::kPermAdmin);
  const std::string body = run(fake::Job(12472, "clock.sync")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermAdmin)
                                   .loggingInToNobody());

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.logins(), 0) << "the one line, and nothing before it";
  EXPECT_EQ(mesh.cliLines(), 1);
  EXPECT_EQ(transactionsOf(body), 1) << "where a clock sync of this pair cost two";
  EXPECT_EQ(loginOf(body), "none") << body;
  EXPECT_GE(mesh.repeaterClock(), kNow) << "the repeater's clock moved to this board's";
  EXPECT_NE(dataOf(body).find("\"confirmed\":true"), std::string::npos) << dataOf(body);
}

// (12) **And the revoke of this exit node's own key.** `setperm <our own key> 0` is a console line
// too, and the one form of `setperm` that may be sent with no login: once it has run this key is
// no longer admin, so a second send runs nothing and the repeater is where the first left it -
// which is why the contract's table lets it be repeated and why no blank login is spent on it.
TEST_F(RunnerTest, ARevokeOfThisBoardsOwnKeyRunsOnLoginNone) {
  mesh.grant(self(), mm::kPermAdmin);
  const std::string line = "setperm " + self() + " 0";
  const std::string body = run(fake::Job(12473, "acl.set")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermAdmin)
                                   .withPayload("{\"publicKey\":\"" + self() + "\",\"level\":0}")
                                   .loggingInToNobody());

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.logins(), 0) << "not even the blank login that used to check it";
  EXPECT_EQ(mesh.timesSent(line), 1) << "answered at the first try";
  EXPECT_EQ(mesh.levelOf(self()), mm::kPermGuest) << "the key is off the list";
  EXPECT_EQ(transactionsOf(body), 1) << "one packet, where it was a login and a line";
  EXPECT_EQ(loginOf(body), "none") << body;
  EXPECT_NE(dataOf(body).find("\"confirmed\":true"), std::string::npos) << dataOf(body);
}

// (12b) The same revoke that nobody answers: three sends of the one line, and **no login after
// them**. What became of it is the server's to settle against the next read, which is what a
// `confirmed: false` beside a line that went out has always meant.
TEST_F(RunnerTest, ARevokeNobodyAnswersGoesThreeTimesAndMakesNoBlankLogin) {
  mesh.grant(self(), mm::kPermAdmin);
  const std::string line = "setperm " + self() + " 0";
  mesh.silenceLine(line);
  const std::string body = run(fake::Job(12474, "acl.set")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermAdmin)
                                   .withPayload("{\"publicKey\":\"" + self() + "\",\"level\":0}")
                                   .loggingInToNobody());

  EXPECT_EQ(outcomeOf(body), "unreachable") << body;
  EXPECT_EQ(mesh.timesSent(line), 3) << "the same packet, three times at most";
  EXPECT_EQ(mesh.logins(), 0) << "and no blank login to read the entry back";
  EXPECT_EQ(transactionsOf(body), 3);
  EXPECT_NE(dataOf(body).find("\"confirmed\":false"), std::string::npos)
      << "the line went out and nothing confirms it: " << dataOf(body);
  EXPECT_NE(logOf(body).find("no login is made to find out what became of it"), std::string::npos) << body;
}

// (13) And the word alone is still not enough for an `acl.set`: only the removal of **this** exit
// node's own key may be run with no login, because any other `setperm` is somebody else's grant,
// or our own at a level that leaves the line unconfirmable without a blank login.
TEST_F(RunnerTest, AnAclSetThatIsNotTheRemovalOfOurOwnKeyIsRefusedTheWord) {
  mesh.grant(self(), mm::kPermAdmin);
  const std::string other(64, 'b');
  const std::string body = run(fake::Job(12475, "acl.set")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermAdmin)
                                   .withPayload("{\"publicKey\":\"" + other + "\",\"level\":0}")
                                   .loggingInToNobody());

  EXPECT_EQ(outcomeOf(body), "unauthorized") << body;
  EXPECT_EQ(mesh.sendCount(), 0) << "not one packet";
  EXPECT_EQ(loginOf(body), "none") << body;
  EXPECT_NE(logOf(body).find("only the removal of this exit node's own key may be sent with none"), std::string::npos)
      << body;
}

// (10) A reply that came home flooded unsays what the way-back table believed: the repeater holds
// no path of ours, so the **next** job to it tells one again rather than sending its request bare.
TEST_F(RunnerTest, AReplyThatCameFloodedMakesTheNextJobTellTheWayBackFirst) {
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.loseTheNextWaysBack(1);  // the PATH packet left this board and never arrived
  const std::string first = run(fake::Job(12462, "status")
                                    .atClass("acl")
                                    .leasedUntil(kLease)
                                    .withAclLevel(mm::kPermReadOnly)
                                    .withPayload("{\"version\":false}")
                                    .loggingInToNobody());

  EXPECT_EQ(outcomeOf(first), "ok") << first;
  EXPECT_EQ(mesh.frames(), (std::vector<std::string>{"wayback", "request"}));
  EXPECT_NE(logOf(first).find("reply flooded"), std::string::npos) << first;
  EXPECT_EQ(runner.waysBack().count(), 0u) << "a flooded reply is the evidence that the row was wrong";

  const std::string second = run(fake::Job(12463, "status")
                                     .atClass("acl")
                                     .leasedUntil(kLease)
                                     .withAclLevel(mm::kPermReadOnly)
                                     .withPayload("{\"version\":false}")
                                     .loggingInToNobody());
  EXPECT_EQ(outcomeOf(second), "ok") << second;
  EXPECT_EQ(mesh.frames(), (std::vector<std::string>{"wayback", "request", "wayback", "request"}))
      << "the way back goes again before the next request";
  EXPECT_EQ(runner.waysBack().count(), 1u) << "and this one landed";
}

// (11) The rail. A claim of **today's** shape - no `login` member - sends exactly what it sent
// before this task, packet for packet: the way back, the login with its material, the request. An
// exit node of this build against a server that never says the word behaves as it always did.
TEST_F(RunnerTest, AClaimOfTodaysShapeSendsWhatItSentBeforeThisTask) {
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string read = run(fake::Job(12464, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withPayload("{\"version\":false}"));
  EXPECT_EQ(outcomeOf(read), "ok") << read;
  EXPECT_EQ(mesh.frames(), (std::vector<std::string>{"wayback", "login", "request"}))
      << "the way back before the login, each try, as task p1.21-71 built it";
  EXPECT_EQ(mesh.loginsWithMaterial(), 0) << "an acl login carries no password, as it always did";
  EXPECT_EQ(transactionsOf(read), 2) << "the login and the request";
  EXPECT_EQ(loginOf(read), "") << "and the result says nothing about a login: " << read;

  // And a write of today's shape: the admin password, the line, and the restore to the grant.
  const std::string write = run(fake::Job(12465, "cli")
                                    .atClass("admin")
                                    .leasedUntil(kLease)
                                    .withAdminPassword("adm1n-pass")
                                    .withAclLevel(mm::kPermReadOnly)
                                    .withPayload("{\"command\":\"ver\"}"));
  EXPECT_EQ(outcomeOf(write), "ok") << write;
  EXPECT_EQ(mesh.loginsWithMaterial(), 1) << "the admin password went, as it always did";
  EXPECT_EQ(mesh.timesSent("setperm " + self() + " 1"), 1) << "and the session's last command put the grant back";
  EXPECT_EQ(loginOf(write), "") << write;
  // A word the claim may carry that this firmware does not know is read as absent, so such a claim
  // is this same claim.
  const std::string unknown = run(fake::Job(12466, "status")
                                      .atClass("acl")
                                      .leasedUntil(kLease)
                                      .withAclLevel(mm::kPermReadOnly)
                                      .withPayload("{\"version\":false}")
                                      .withLoginWord("someLaterWord"));
  EXPECT_EQ(outcomeOf(unknown), "ok") << unknown;
  EXPECT_EQ(loginOf(unknown), "") << "an unknown word is as if the member were absent: " << unknown;
}


// ---------------------------------------------------------------------------------------------
// The claim says the firmware level (task p1.36-103; meshmaster.dk's task p4.66-301)
//
// A console line carries a two-character prefix where the repeater's firmware reflects one, so
// that only a reply carrying this line's own prefix is its answer (task p1.10-49) - and whether it
// does comes with a login's answer. A job that makes no login had no such answer, so its lines
// went bare on exactly the paths a `none` claim is written for. The claim now says the level the
// repeater's last answered login carried, and such a job takes it for what a login would have told
// it. A job that logs in takes its own answer whatever the claim says.

// (1) The claim says 2, the job makes no login, and its line carries a prefix all the same.
TEST_F(RunnerTest, ANoneCliWhoseClaimSaysTheFirmwareLevelSendsItsLineWithAPrefix) {
  mesh.grant(self(), mm::kPermAdmin);
  const std::string body = run(fake::Job(12480, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermAdmin)
                                   .withPayload("{\"command\":\"ver\"}")
                                   .loggingInToNobody()
                                   .sayingFirmwareLevel(2));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.logins(), 0) << "no login was made: the level came with the claim";
  ASSERT_EQ(mesh.prefixOf("ver").size(), mm::kCliPrefixLen) << "the line carried a prefix";
  EXPECT_EQ(mesh.prefixOf("ver")[2], '|');
  EXPECT_EQ(transactionsOf(body), 1) << "the line alone: a prefix is bytes of a line, not a transaction";
  EXPECT_NE(dataOf(body).find("v1.17.1"), std::string::npos)
      << "the line really ran, and its reply came back with the prefix taken off: " << dataOf(body);
  EXPECT_EQ(dataOf(body).find("|"), std::string::npos) << dataOf(body);
  const std::string log = logOf(body);
  EXPECT_NE(log.find("every console line of this job carries the firmware's two-character prefix"), std::string::npos)
      << log;
  EXPECT_EQ(log.find("has not been told the repeater's firmware level"), std::string::npos)
      << "it has been told, by its claim: " << log;
}

// (2) The same claim with no level in it: the line goes bare, and the log says which of the two it
// was. This is every claim a server of today writes, so it is also the claim nothing changed for.
TEST_F(RunnerTest, ANoneCliWhoseClaimSaysNoFirmwareLevelSendsItsLineBareAndSaysSo) {
  mesh.grant(self(), mm::kPermAdmin);
  const std::string body = run(fake::Job(12481, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermAdmin)
                                   .withPayload("{\"command\":\"ver\"}")
                                   .loggingInToNobody());

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.prefixOf("ver"), "") << "nothing told this job the level, so nothing is guessed";
  EXPECT_NE(logOf(body).find("this job has not been told the repeater's firmware level, so its console lines carry no "
                             "prefix"),
            std::string::npos)
      << logOf(body);
}

// (3) A claim that says the level is **0**: told, and told that this repeater does not reflect the
// prefix. The line goes bare and the log names the level, which is the sentence of its own task
// p1.36-103 split off - the one about not having been told is kept for (2).
TEST_F(RunnerTest, ANoneCliWhoseClaimSaysLevelZeroSendsItsLineBareAndTheLogNamesTheLevel) {
  mesh.grant(self(), mm::kPermAdmin);
  const std::string body = run(fake::Job(12482, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermAdmin)
                                   .withPayload("{\"command\":\"ver\"}")
                                   .loggingInToNobody()
                                   .sayingFirmwareLevel(0));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.prefixOf("ver"), "") << "below kCliPrefixVerLevel: a prefix this repeater would not strip";
  const std::string log = logOf(body);
  EXPECT_NE(log.find("this repeater's firmware is level 0, below 1, so this job's console lines carry no prefix"),
            std::string::npos)
      << log;
  EXPECT_EQ(log.find("has not been told the repeater's firmware level"), std::string::npos)
      << "the sentence about no prefix at all is said only where the claim has none: " << log;
}

// (4) **A job that logs in takes its own login's answer, whatever the claim says.** The claim says
// 2 and the login is answered at 0, so the line goes bare: the claim's level is the level of the
// firmware at the last login the *server* saw answered, and this job has a fresher one.
TEST_F(RunnerTest, AJobThatLogsInAndIsAnsweredBelowTheLevelSendsNoPrefixThoughTheClaimSaysTwo) {
  mesh.setFirmwareVerLevel(0);
  const std::string body = run(fake::Job(12483, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"command\":\"ver\"}")
                                   .sayingFirmwareLevel(2));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.logins(), 1) << "it logged in, and that answer is the one that counts";
  EXPECT_EQ(mesh.prefixOf("ver"), "") << "a prefix this repeater would run as part of the command";
  EXPECT_NE(logOf(body).find("this repeater's firmware is level 0, below 1"), std::string::npos) << logOf(body);
}

// (4b) The same rule read from the other side: a login answered at 1 while the claim says 0 carries
// a prefix. The claim's level is read by a job that makes no login and by no other.
TEST_F(RunnerTest, AJobThatLogsInTakesItsOwnAnswerThoughTheClaimSaysALevelBelowIt) {
  mesh.setFirmwareVerLevel(1);
  const std::string body = run(fake::Job(12484, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"command\":\"ver\"}")
                                   .sayingFirmwareLevel(0));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.logins(), 1);
  EXPECT_EQ(mesh.prefixOf("ver").size(), mm::kCliPrefixLen) << "the login said 1, and 1 is enough";
  EXPECT_NE(logOf(body).find("every console line of this job carries the firmware's two-character prefix"),
            std::string::npos)
      << logOf(body);
}

// (5) **A reply to an earlier try of the same line is that line's answer.** Since task p1.36-102 a
// line may go out three times, and only where running it twice leaves the repeater as running it
// once does - so the reply to try 1 arriving while try 2 is awaited is the answer the job wants.
// Both replies of this repeater miss their own wait by one: before this task try 1's was dropped
// as another line's and try 2's as well, and the job spent three sends and ended `unreachable`.
TEST_F(RunnerTest, AReplyToAnEarlierTryOfAConsoleLineIsThatLinesAnswer) {
  mesh.grant(self(), mm::kPermAdmin);
  mesh.deliverTheNextLineRepliesLate("get name", 2, /*waits=*/1);
  const std::string body = run(fake::Job(12485, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermAdmin)
                                   .withPayload("{\"command\":\"get name\"}")
                                   .loggingInToNobody()
                                   .sayingFirmwareLevel(2));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  ASSERT_EQ(mesh.timesSent("get name"), 2) << "try 1 unanswered in its own wait, try 2 answered by try 1's reply";
  EXPECT_EQ(mesh.prefixOf("get name", 0), mesh.prefixOf("get name", 1))
      << "one prefix for the line, carried by every try of it";
  EXPECT_EQ(mesh.prefixOf("get name", 0).size(), mm::kCliPrefixLen);
  EXPECT_NE(dataOf(body).find("Grenaa Chimney #1"), std::string::npos)
      << "the answer is the answer to this very line: " << dataOf(body);
  const std::string log = logOf(body);
  EXPECT_NE(log.find("try 1 of 3: no reply"), std::string::npos) << log;
  EXPECT_NE(log.find("try 2 of 3: ok"), std::string::npos) << log;
  EXPECT_EQ(log.find("does not carry this line's prefix arrived instead"), std::string::npos)
      << "a reply to this line's own earlier try is not a late reply to drop: " << log;
}

// ---------------------------------------------------------------------------------------------
// A login's answer says its level (task p1.37-104; meshmaster.dk's task p4.66-301)
//
// Task p1.36-103 gave a job with no login the prefix of its console lines, from a `firmwareLevel`
// in its claim - and nothing had ever put one there. meshmaster.dk keeps the level from a result's
// `firmwareLevel`, this firmware wrote none, and so every claim carried none and every such job
// went on sending its lines bare. The result says it now: the level this job's **own answered
// login** carried, last of the envelope, and absent from every job that read no login reply.

// (1) The admin password, answered at the fake repeater's own level: the result says 2, last of
// all, where `JobResultReportFirmwareLevel.json` has it.
TEST_F(RunnerTest, AJobThatLoggedInWithThePasswordReportsTheLevelItsAnswerCarried) {
  const std::string body = run(fake::Job(12490, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"command\":\"ver\"}"));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.logins(), 1) << "its own login, and its own answer";
  EXPECT_EQ(firmwareLevelOf(body), "2") << body;
  // The member's place: last of the envelope, after `air` - which is where the fixture has
  // it and where `JobResultReport`'s own parameter order ends.
  EXPECT_NE(body.rfind(",\"firmwareLevel\":2}"), std::string::npos) << body;
  EXPECT_EQ(body.rfind(",\"firmwareLevel\":2}") + 19, body.size()) << "last of all: " << body;
  EXPECT_TRUE(fake::followsShapeOf(body, fake::withTheLastMembers(fake::contract("JobResultReportWithClock"))))
      << body;
  // And the job's log said it before the result did (meshmaster.dk's task p4.30-181).
  EXPECT_NE(logOf(body).find("firmware level 2"), std::string::npos) << logOf(body);
}

// (2) **By key**: a claim with no `login` member, class `admin`, `acl` 3 and no password, which is
// the blank login the repeater answers out of its access list alone (task p1.33-97). It says the
// level too - and this is the login that matters most, because it is the one a console job of a
// pair whose level nobody knows is given until a result tells.
TEST_F(RunnerTest, ALoginByKeyAtAdminReportsTheLevelItsAnswerCarried) {
  mesh.grant(self(), mm::kPermAdmin);
  const std::string body = run(fake::Job(12491, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermAdmin)
                                   .withPayload("{\"command\":\"ver\"}"));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.logins(), 1);
  EXPECT_EQ(mesh.loginsWithMaterial(), 0) << "by key: the blank login of a pair the access list holds at admin";
  EXPECT_EQ(firmwareLevelOf(body), "2") << body;
  EXPECT_EQ(loginOf(body), "") << "no word: this is not a `none` claim, it is a claim with no login member";
  EXPECT_EQ(mesh.timesSent("setperm " + self() + " 3"), 0) << "and no restore follows a claim of acl 3";
  ASSERT_EQ(mesh.prefixOf("ver").size(), mm::kCliPrefixLen) << "the answer's level is used as well as reported";
}

// (3) **As a guest**, which is the third of the three the task names: the level is a fact about the
// firmware and not about the tier the login was answered at.
TEST_F(RunnerTest, AGuestLoginReportsTheLevelItsAnswerCarried) {
  mesh.setGuestPassword("gu3st-pass");
  const std::string body = run(fake::Job(12492, "status")
                                   .atClass("guest")
                                   .leasedUntil(kLease)
                                   .withGuestPassword("gu3st-pass")
                                   .withPayload("{\"version\":false}"));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.logins(), 1);
  EXPECT_EQ(firmwareLevelOf(body), "2") << body;
}

// (4) **A `none` job reports none, though its claim told it one.** The level it used came from the
// server's own record; writing it back would turn that record into fresh evidence of a login this
// job never made, and the pair's level would never go stale. The line carried its prefix all the
// same, which is task p1.36-103 still holding.
TEST_F(RunnerTest, ANoneJobReportsNoLevelThoughItsClaimToldItOne) {
  mesh.grant(self(), mm::kPermAdmin);
  const std::string body = run(fake::Job(12493, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermAdmin)
                                   .withPayload("{\"command\":\"ver\"}")
                                   .loggingInToNobody()
                                   .sayingFirmwareLevel(2));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.logins(), 0) << "no login at all, which is the whole of what `none` means";
  EXPECT_EQ(loginOf(body), "none") << body;
  EXPECT_EQ(firmwareLevelOf(body), "") << "the claim's level is not a login's answer: " << body;
  ASSERT_EQ(mesh.prefixOf("ver").size(), mm::kCliPrefixLen) << "and it was used: the line carried a prefix";
}

// (5) **A job on a session an earlier job opened reports none**, exactly as it reports no clock
// (meshmaster.dk's task p4.37-210): nothing asked the repeater anything, and the first job's
// reading is not this job's. The first job of the pair is the rule from the other side.
TEST_F(RunnerTest, AJobOnASessionAnEarlierJobOpenedReportsNoLevel) {
  mesh.grant(self(), mm::kPermReadOnly);
  const std::string first =
      run(fake::Job(12494, "status").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));
  ASSERT_EQ(mesh.logins(), 1);
  ASSERT_EQ(firmwareLevelOf(first), "2") << first;

  const std::string second =
      run(fake::Job(12495, "status").atClass("acl").leasedUntil(kLease).withAclLevel(mm::kPermReadOnly));

  EXPECT_EQ(outcomeOf(second), "ok") << second;
  EXPECT_EQ(mesh.logins(), 1) << "the session was reused, so no login went out";
  EXPECT_EQ(firmwareLevelOf(second), "") << second;
  EXPECT_TRUE(fake::followsShapeOf(second, fake::withTheLastMembers(fake::contract("JobResultReportWithClock"))))
      << second;
}

// (6) **A login nobody answered reports none.** Silence is what stock firmware answers a password
// it will not take, and a login that was not answered said nothing about anything.
TEST_F(RunnerTest, ALoginNobodyAnsweredReportsNoLevel) {
  const std::string body = run(fake::Job(12496, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("not-the-password")
                                   .withPayload("{\"command\":\"ver\"}"));

  EXPECT_EQ(outcomeOf(body), "unreachable") << body;
  EXPECT_EQ(failedAtOf(body), "login") << body;
  EXPECT_EQ(firmwareLevelOf(body), "") << body;
}

// (7) **An answer that carried no level reports none**, and that answer is the legacy repeater's
// two letters `OK`: no permission byte, no random blob, no FIRMWARE_VER_LEVEL. It is the **one**
// shape there is of it - a reply is zero-padded to the cipher block, so a repeater that sent the
// nine bytes less the last would be read as a level of 0 and not as no level at all. The job runs,
// as a guest login's answer lets it, and the result says nothing it was not told.
TEST_F(RunnerTest, AnAnsweredLoginThatCarriedNoLevelReportsNone) {
  mesh.setGuestPassword("gu3st-pass");
  mesh.setLoginReplyIsTheLegacyOk();
  const std::string body = run(fake::Job(12497, "status")
                                   .atClass("guest")
                                   .leasedUntil(kLease)
                                   .withGuestPassword("gu3st-pass")
                                   .withPayload("{\"version\":false}"));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.logins(), 1) << "it logged in and was answered; the answer was the two letters";
  EXPECT_NE(logOf(body).find("(a legacy reply)"), std::string::npos) << logOf(body);
  EXPECT_EQ(firmwareLevelOf(body), "") << body;
}

// (8) **Whatever the outcome**, as `loggedInAs` and the clock pair are: a login that was answered
// said what level the firmware is, and a request lost after it does not unsay it.
TEST_F(RunnerTest, ARequestLostAfterAnAnsweredLoginStillReportsTheLevel) {
  mesh.silenceLine("set tx 20");
  const std::string body = run(fake::Job(12498, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"command\":\"set tx 20\"}"));

  EXPECT_EQ(outcomeOf(body), "unreachable") << body;
  EXPECT_EQ(failedAtOf(body), "request") << body;
  EXPECT_EQ(firmwareLevelOf(body), "2") << body;
}

// ---------------------------------------------------------------------------------------------
// A job that logs in tries as often (task p1.38-105)
//
// Pile 1.36 gave a job that makes no login three tries of its own packet and left a job that logs
// in as it was: two tries of its login, the way back before each of them, and one try of a line
// the same table lets be repeated. On 20 December 2026, with every exit node on 0.7.19 and no
// pair yet risen to admin, every command was such a job - jobs 89130 to 89132 were each the way
// back and a login, twice, and where the login was answered the line `advert` once - and job
// 89129 ran on a session job 89132 had opened and sent its lines with no prefix. The two login
// criteria are `ALoginUnansweredTwiceAndAnsweredAtTheThirdTryIsOneJobThatLoggedIn` and
// `ALoginUnansweredThreeTimesEndsUnreachableAsItDidAfterTwo`, beside the test they replaced.

// (3) A line the table lets be repeated, after a login that was answered: three tries, where it
// was one. `advert` is the line of 20 December.
TEST_F(RunnerTest, ARepeatableLineAfterAnAnsweredLoginIsTriedUpToThreeTimes) {
  mesh.silenceLine("advert");
  const std::string body = run(fake::Job(12502, "advert.request")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass"));

  EXPECT_EQ(outcomeOf(body), "unreachable") << body;
  EXPECT_EQ(mesh.logins(), 1) << "the login was answered at its first try";
  EXPECT_EQ(mesh.timesSent("advert"), 3) << "the same line, three times at most";
  EXPECT_EQ(transactionsOf(body), 4) << "the login and three tries of the line";
  EXPECT_EQ(failedAtOf(body), "request") << body;
  const std::string log = logOf(body);
  EXPECT_NE(log.find("cli 'advert' try 1 of 3: no reply"), std::string::npos) << log;
  EXPECT_NE(log.find("cli 'advert' try 3 of 3: no reply"), std::string::npos) << log;
}

// (3b) And answered at the third: a `cli` of a line that only asks, lost twice on the way out.
// Up to three and not always three - a line answered at its first try still costs one packet.
TEST_F(RunnerTest, ALineThatOnlyAsksLostTwiceAfterAnAnsweredLoginIsAnsweredAtTheThirdTry) {
  mesh.loseTheNextLines("get name", 2);
  const std::string body = run(fake::Job(12503, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"command\":\"get name\"}"));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.logins(), 1);
  EXPECT_EQ(mesh.timesSent("get name"), 3);
  EXPECT_EQ(mesh.prefixOf("get name", 0), mesh.prefixOf("get name", 2))
      << "one prefix for the line, carried by every try of it (task p1.36-103)";
  EXPECT_NE(dataOf(body).find("Grenaa Chimney #1"), std::string::npos) << dataOf(body);
  EXPECT_NE(logOf(body).find("cli 'get name' try 3 of 3: ok"), std::string::npos) << logOf(body);

  // One try where one is enough.
  mesh.forgetSends();
  const std::string once = run(fake::Job(12504, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"command\":\"get name\"}"));
  EXPECT_EQ(outcomeOf(once), "ok") << once;
  EXPECT_EQ(mesh.timesSent("get name"), 1);
}

// (4) What a job that logs in sent once it still sends once: a `set` is a write, and what may be
// repeated was not widened for it. `RunnerTest.ACliLineIsSentOnceAndNeverRetried` is the same
// rail from before this task, unedited; this one says the try as the log now says it, and holds
// the other line of such a job that writes - `clock.sync`'s `time <secs>`.
TEST_F(RunnerTest, ASetAfterAnAnsweredLoginIsStillSentOnce) {
  mesh.silenceLine("set tx 20");
  const std::string body = run(fake::Job(12505, "cli")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"command\":\"set tx 20\"}"));

  EXPECT_EQ(outcomeOf(body), "unreachable") << body;
  EXPECT_EQ(mesh.logins(), 1);
  EXPECT_EQ(mesh.timesSent("set tx 20"), 1) << "a write, once, whatever comes back";
  EXPECT_EQ(transactionsOf(body), 2) << "the login and the line";
  const std::string log = logOf(body);
  EXPECT_NE(log.find("cli 'set tx 20' try 1: no reply"), std::string::npos)
      << "a line that goes once says `try 1` and no `of`: " << log;
  EXPECT_EQ(log.find("cli 'set tx 20' try 1 of"), std::string::npos) << "there are no tries of it to count: " << log;
  EXPECT_NE(log.find("not sent again"), std::string::npos) << log;
}

// (5) One way back in a job of three login tries: told before the first try and not again before
// the second or the third, which is what jobs 89130 to 89132 each paid for twice.
TEST_F(RunnerTest, AJobOfThreeLoginTriesTellsOneWayBack) {
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.beSilentToTheNextLogins(2);
  const std::string body = run(fake::Job(12506, "telemetry")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .alongPath({"ef15", "f77b"}));

  EXPECT_EQ(outcomeOf(body), "ok") << logOf(body);
  EXPECT_EQ(mesh.logins(), 3);
  EXPECT_EQ(mesh.waysBackCount(), 1) << "the fake's count: one way back, whatever the tries";
  EXPECT_EQ(framesOf(mesh), "wayback login login login request") << logOf(body);
  EXPECT_EQ(transactionsOf(body), 4) << "a way back is no transaction: three logins and the request";
  EXPECT_EQ(pathHomeOf(body), "[\"f77b\",\"ef15\"]") << body;
}

// (5b) What a job that floods does: nothing is told before any try, because there is no path to
// tell a way back along and the reply to a flood is a path return of the repeater's own.
TEST_F(RunnerTest, AJobWhoseLoginsFloodTellsNoWayBackAtAnyTry) {
  mesh.grant(self(), mm::kPermReadOnly);
  mesh.beSilentAlways();
  const std::string body = run(fake::Job(12507, "status")
                                   .atClass("acl")
                                   .leasedUntil(kLease)
                                   .withAclLevel(mm::kPermReadOnly)
                                   .withNoPath());

  EXPECT_EQ(outcomeOf(body), "unreachable") << body;
  EXPECT_EQ(mesh.logins(), 3);
  EXPECT_EQ(mesh.waysBackCount(), 0) << "a flood is preceded by nothing";
  EXPECT_EQ(pathHomeOf(body), "") << body;
}

// (6) A session keeps the level its login was told, and a later job on it carries the prefix that
// level calls for. Job 89129's second and third attempts ran on job 89132's session and said
// *this job has not been told the repeater's firmware level*.
TEST_F(RunnerTest, AJobOnASessionAnotherJobOpenedCarriesThePrefixThatSessionsLevelCallsFor) {
  const std::string first = run(fake::Job(12508, "cli")
                                    .atClass("admin")
                                    .leasedUntil(kLease)
                                    .withAdminPassword("adm1n-pass")
                                    .withPayload("{\"command\":\"get name\"}"));
  ASSERT_EQ(outcomeOf(first), "ok") << first;
  ASSERT_EQ(mesh.logins(), 1);
  ASSERT_EQ(firmwareLevelOf(first), "2") << first;
  EXPECT_NE(sessionsReport().find("firmware level 2"), std::string::npos) << sessionsReport();

  mesh.forgetSends();
  const std::string second = run(fake::Job(12509, "cli")
                                     .atClass("admin")
                                     .leasedUntil(kLease)
                                     .withAdminPassword("adm1n-pass")
                                     .withPayload("{\"command\":\"get tx\"}"));

  EXPECT_EQ(outcomeOf(second), "ok") << second;
  EXPECT_EQ(mesh.logins(), 0) << "the session was reused, so no login went out";
  EXPECT_EQ(mesh.prefixOf("get tx", 0).size(), mm::kCliPrefixLen)
      << "the line carries the prefix the session's level calls for";
  const std::string log = logOf(second);
  EXPECT_NE(log.find("session reused (admin, admin, "), std::string::npos) << log;
  EXPECT_NE(log.find(" s old, firmware level 2)"), std::string::npos) << log;
  EXPECT_NE(log.find("every console line of this job carries the firmware's two-character prefix"), std::string::npos)
      << log;
  EXPECT_EQ(log.find("has not been told the repeater's firmware level"), std::string::npos) << log;
  // And the result still says a level only where a login of this job's own carried one.
  EXPECT_EQ(firmwareLevelOf(second), "") << second;
}

// (6b) The other thing a session can have been told: a level below the bar, which is *told, and
// told 0* and takes no prefix. (A session told no level at all - a legacy reply - is
// `Sessions.ASessionKeepsTheFirmwareLevelItsLoginWasToldAndIsNoBigger` in test_airtime, and leaves
// the job on it exactly where it was before this task.)
TEST_F(RunnerTest, AJobOnASessionToldLevelZeroSendsItsLinesBareAndSaysSo) {
  mesh.setFirmwareVerLevel(0);
  run(fake::Job(12510, "cli")
          .atClass("admin")
          .leasedUntil(kLease)
          .withAdminPassword("adm1n-pass")
          .withPayload("{\"command\":\"get name\"}"));
  ASSERT_EQ(mesh.logins(), 1);
  mesh.forgetSends();
  const std::string onZero = run(fake::Job(12511, "cli")
                                     .atClass("admin")
                                     .leasedUntil(kLease)
                                     .withAdminPassword("adm1n-pass")
                                     .withPayload("{\"command\":\"get tx\"}"));

  EXPECT_EQ(outcomeOf(onZero), "ok") << onZero;
  EXPECT_EQ(mesh.logins(), 0);
  EXPECT_EQ(mesh.prefixOf("get tx", 0), "") << "level 0 does not reflect a prefix, so none is sent";
  EXPECT_NE(logOf(onZero).find("this repeater's firmware is level 0, below 1"), std::string::npos) << logOf(onZero);
  EXPECT_NE(sessionsReport().find("firmware level 0"), std::string::npos) << sessionsReport();
}

// ---------------------------------------------------------------------------------------------
// A read of one key is one packet (task p1.39-107; meshmaster.dk's task p4.74-337)
//
// Counted, not argued: `mesh.lines()` is every console line the job put on the air, in order.
// A line that is not answered ends a read with what it has, so each line after the key is one
// more answer that has to come home before the key's value counts.

TEST_F(RunnerTest, AReadOfOneKeyClaimedWithNoFactsPutsOneLineOnTheAir) {
  const std::string body = run(fake::Job(13701, "config.read")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"keys\":[\"name\"],\"facts\":false}"));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.lines(), (std::vector<std::string>{"get name"})) << "the key, and nothing after it";
  EXPECT_EQ(mesh.cliLines(), 1);
  EXPECT_EQ(transactionsOf(body), 2) << "the login and the one line";
  EXPECT_NE(logOf(body).find("no ver and no board: the claim says facts false"), std::string::npos) << logOf(body);
}

TEST_F(RunnerTest, TheResultOfAReadWithNoFactsHasNoFirmwareAndNoBoardMember) {
  const std::string body = run(fake::Job(13702, "config.read")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"keys\":[\"name\"],\"facts\":false}"));

  ASSERT_EQ(outcomeOf(body), "ok") << body;
  const std::string data = dataOf(body);
  EXPECT_EQ(data.find("\"firmware\""), std::string::npos) << data;
  EXPECT_EQ(data.find("\"board\""), std::string::npos) << data;
  EXPECT_TRUE(fake::followsShapeOf(data, fake::contract("ConfigReadResult")));
  // And it is the `data` of the fixture that waits, to the byte: the one value and nothing else.
  EXPECT_EQ(data, memberOf(fake::waitingContract("JobResultReportConfigReadNoFacts"), "data"));
  EXPECT_EQ(data, "{\"values\":{\"name\":\"Grenaa Chimney #1\"},\"raw\":[]}");
}

TEST_F(RunnerTest, TheSameReadWithoutTheMemberAndWithTruePutsThreeLinesOnTheAir) {
  int id = 13703;
  for (const char* payload : {"{\"keys\":[\"name\"]}", "{\"keys\":[\"name\"],\"facts\":true}"}) {
    const std::size_t before = mesh.lines().size();
    const std::string body = run(fake::Job(id++, "config.read")
                                     .atClass("admin")
                                     .leasedUntil(kLease)
                                     .withAdminPassword("adm1n-pass")
                                     .withPayload(payload));

    EXPECT_EQ(outcomeOf(body), "ok") << payload << ": " << body;
    std::vector<std::string> lines = mesh.lines();
    lines.erase(lines.begin(), lines.begin() + static_cast<std::ptrdiff_t>(before));
    EXPECT_EQ(lines, (std::vector<std::string>{"get name", "ver", "board"})) << payload;
    const std::string data = dataOf(body);
    EXPECT_NE(data.find("\"firmware\":\"v1.17.1 (Build: 27 Sep 2025)\""), std::string::npos) << payload << ": " << data;
    EXPECT_NE(data.find("\"board\":"), std::string::npos) << payload << ": " << data;
    EXPECT_EQ(logOf(body).find("facts"), std::string::npos) << "and its log is the log it was: " << logOf(body);
  }
}

TEST_F(RunnerTest, AReadOfTheRegionsWithNoFactsPutsTwoLinesOnTheAir) {
  const std::string body = run(fake::Job(13705, "config.read")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"keys\":[\"regions\"],\"facts\":false}"));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.lines(), (std::vector<std::string>{"region", "region default"}))
      << "the regions keep their own two lines, and nothing follows them";
  const std::string data = dataOf(body);
  EXPECT_NE(data.find("\"regions\":\"* F\\n dk F\\ndefault dk\""), std::string::npos) << data;
  EXPECT_EQ(data.find("\"firmware\""), std::string::npos) << data;
  EXPECT_EQ(data.find("\"board\""), std::string::npos) << data;
}

TEST_F(RunnerTest, AWholeReadIsUnchangedLineForLine) {
  // The default list, as a claim with no payload to speak of asks it: the regions' two lines
  // first, the fourteen `get`s in the list's order, then `ver` and `board`, and the access list
  // (a request, not a line) after them. Eighteen lines, written out.
  const std::vector<std::string> whole = {
      "region",        "region default",   "get name",          "get lat",
      "get lon",       "get advert.interval", "get flood.advert.interval", "get repeat",
      "get dutycycle", "get flood.max",    "get flood.max.unscoped", "get tx",
      "get path.hash.mode", "get multi.acks", "get allow.read.only", "get agc.reset.interval",
      "ver",           "board"};
  const std::string body = run(fake::Job(13706, "config.read")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass"));

  EXPECT_EQ(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.lines(), whole);
  EXPECT_EQ(mesh.requestsOf(mm::kReqTypeGetAccessList), 1);
  EXPECT_EQ(transactionsOf(body), 20) << "the login, the eighteen lines and the access list";
  const std::string data = dataOf(body);
  EXPECT_NE(data.find("\"firmware\":\"v1.17.1 (Build: 27 Sep 2025)\""), std::string::npos) << data;
  EXPECT_NE(data.find("\"board\":"), std::string::npos) << data;

  // And a whole read's own list in the claim, which is how the server asks one today, ends the
  // same way: nothing about a list in the claim takes the two lines off.
  const std::size_t before = mesh.lines().size();
  const std::string listed = run(fake::Job(13707, "config.read")
                                     .atClass("admin")
                                     .leasedUntil(kLease)
                                     .withAdminPassword("adm1n-pass")
                                     .withPayload("{\"keys\":[\"name\",\"tx\",\"regions\",\"repeat\"]}"));
  EXPECT_EQ(outcomeOf(listed), "ok") << listed;
  std::vector<std::string> lines = mesh.lines();
  lines.erase(lines.begin(), lines.begin() + static_cast<std::ptrdiff_t>(before));
  EXPECT_EQ(lines, (std::vector<std::string>{"region", "region default", "get name", "get tx", "get repeat", "ver",
                                              "board"}));
}

TEST_F(RunnerTest, AReadWithNoFactsThatIsNotAnsweredEndsAtItsOneLine) {
  // What the member is for: on a path where a line goes unanswered, the read of one key has one
  // line to lose and not three. Here it is lost, and nothing was asked after it either.
  mesh.loseTheNextLineReplies("get name", 99);
  const std::string body = run(fake::Job(13708, "config.read")
                                   .atClass("admin")
                                   .leasedUntil(kLease)
                                   .withAdminPassword("adm1n-pass")
                                   .withPayload("{\"keys\":[\"name\"],\"facts\":false}"));

  EXPECT_NE(outcomeOf(body), "ok") << body;
  EXPECT_EQ(mesh.timesSent("ver"), 0);
  EXPECT_EQ(mesh.timesSent("board"), 0);
  EXPECT_EQ(mesh.timesSent("get name"), mm::kMaxTries) << "a line that only asks keeps its three tries";
}

}  // namespace

// PlatformIO's googletest integration links no gtest_main, so every test file brings its own.
int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
