#include <agent/AgentLoop.h>

#include <cinttypes>
#include <cstdio>
#include <cstring>

#include <agent/Backoff.h>
#include <agent/Iso8601.h>
#include <agent/KeptImage.h>
#include <agent/Log.h>

namespace mm {

namespace {

// A batch of twenty, each item about 290 bytes at the longest name and a three-hop path.
constexpr size_t kBatchJsonCap = 8192;
constexpr int kMaxHopsReported = 8;   // kMaxObservationPathBytes at the one-byte hash
constexpr int kHopHexCap = 7;         // three bytes as hex, and a NUL

// The scratch a batch is written from. Static, not automatic: the Arduino loop task has 8 KB of
// stack and this is more than that on its own.
char g_batchJson[kBatchJsonCap];
ObservationItem g_items[kObservationBatchSize];
char g_keys[kObservationBatchSize][kPublicKeyLen * 2 + 1];
char g_hops[kObservationBatchSize][kMaxHopsReported][kHopHexCap];
const char* g_hopPtrs[kObservationBatchSize][kMaxHopsReported];

const char kHex[] = "0123456789abcdef";

void toHex(const uint8_t* bytes, size_t len, char* out) {
  for (size_t i = 0; i < len; i++) {
    out[i * 2] = kHex[bytes[i] >> 4];
    out[i * 2 + 1] = kHex[bytes[i] & 0x0F];
  }
  out[len * 2] = '\0';
}

bool elapsed(uint32_t now, uint32_t deadline) { return static_cast<int32_t>(now - deadline) >= 0; }

}  // namespace

const char* stepOutcomeName(StepOutcome outcome) {
  switch (outcome) {
    case StepOutcome::Done: return "done";
    case StepOutcome::Failed: return "failed";
    case StepOutcome::NoTime: return "no time";
    case StepOutcome::NoBudget: return "no budget";
    case StepOutcome::Skipped:
    default: return "skipped";
  }
}

int transactionsOf(const ClaimedJob& job) {
  // `items` is what the type is as long as: a config.read's named key list, a config.apply's
  // command count, and nothing for the rest - a neighbour list of unknown length is priced at
  // one page, as transactionsFor() prices it (the server, which has the last snapshot, prices
  // three; neither of us can know from the claim).
  int items = -1;
  if (std::strcmp(job.type, "config.read") == 0) {
    items = job.hasConfigKeys ? job.configKeyCount : -1;
  } else if (std::strcmp(job.type, "config.apply") == 0) {
    items = job.apply.commandCount;
  }
  int n = transactionsFor(job.type, job.credentialClass, items);
  // A status read whose claim said the owner-info reply is not wanted spends nothing on it
  // (meshmaster.dk's p4.3-68, and p4.30-181 for the class no longer deciding).
  if (std::strcmp(job.type, "status") == 0 && !readsOwnerInfo(job)) n = 1;
  // The login every class but `none` needs, and the restore an admin session on a repeater that
  // holds a grant for this exit node ends with (task p4.1-60) - priced since task p1.10-48 at
  // what its check can cost when the line is not answered (`kTransactionsForAclRestore`). The
  // restore is counted wherever there is a grant, which over-states a guest-class job by the
  // whole of it: an estimate a battery spends against may be too high and must never be too low.
  // A level of **0** is the removal that stands in for the restore where this key should hold
  // nothing (task p1.10-50): one line, the same price, and the clause below has always counted it
  // because what it asks is whether the claim carried a level and not what the level was.
  if (job.credentialClass != CredentialClass::None) n += kTransactionsForLogin;
  if (job.hasAclLevel && std::strcmp(job.type, "acl.set") != 0 && std::strcmp(job.type, "reboot") != 0) {
    n += kTransactionsForAclRestore;
  }
  return n;
}

void AgentLoop::begin(IUplink& server, IPlatform& platform, IMesh& mesh, JobRunner& jobs,
                      const HeartbeatIdentity& identity) {
  server_ = &server;
  platform_ = &platform;
  clock_ = &platform.clock();
  mesh_ = &mesh;
  jobs_ = &jobs;
  identity_ = &identity;
  mesh_->setRing(&ring_);
  // One ledger for the whole library's calls to the server: this object's and the runner's
  // (agent/UplinkMeter.h, task p1.6-21). It has no bounds until a wake sets them, so `loop()`
  // is what it always was and the Heltec posts the bytes it always posted.
  meter_.begin(platform);
  jobs.setMeter(&meter_);
  budget_.maxTransactionsPerMinute = kDefaultMaxTransactionsPerMinute;
  budget_.minGapSeconds = kDefaultMinGapSeconds;
  jobs_->setBudget(budget_);
}

void AgentLoop::setIdentity(const char* publicKeyHex) {
  publicKey_ = publicKeyHex;
  jobs_->setIdentity(publicKeyHex);
}

void AgentLoop::onLinkUp() {
  // The first link is not a reconnection; every one after it is.
  const IUplink::LinkState link = server_->link();
  counters_.wifiReconnects = link.connects > 0 ? link.connects - 1 : 0;
  configDue_ = true;
  configAt_ = millis() + 1500;  // a moment for DNS and SNTP to get going
  heartbeatScheduled_ = false;
  holdUntil_ = millis();
  backoffMs_ = 0;
}

void AgentLoop::reconfigure() {
  if (halted_) LOG_I("server: the settings changed; the loop starts again");
  halted_ = false;
  backoffMs_ = 0;
  holdUntil_ = millis();
  configDue_ = server_ != nullptr && server_->link().up;
  configAt_ = millis();
  heartbeatScheduled_ = false;
}

void AgentLoop::loop() {
  if (server_ == nullptr || halted_ || !server_->configured() || !server_->link().up) return;
  const uint32_t now = millis();
  if (!elapsed(now, holdUntil_)) return;

  if (configDue_) {
    if (!elapsed(now, configAt_)) return;
    doConfig();
    return;
  }
  if (!heartbeatScheduled_) return;
  if (elapsed(now, nextHeartbeatAt_)) {
    doHeartbeat();
    return;
  }
  // The offline buffer before anything new: what waited is posted first, in order, with the
  // timestamps and the client ids it was made with (EXIT-NODES §5).
  if (jobs_->queueDepth() > 0) {
    doPendingResults();
    return;
  }
  // The one result of an update the server asked for, before the claim: the board has nothing
  // else to say about an update and the server is waiting for it (task p1.15-61). The flag is set
  // by a heartbeat that was answered, so this is *at every heartbeat's turn* and not a loop of
  // its own.
  if (updateResultDue_) {
    doUpdateResult();
    return;
  }
  // And the settings' turn, for the same reason (task p1.25-77): the server is waiting an hour
  // for the result of an ask and asks for a report at every heartbeat until one arrives, and
  // neither is anything this board has to put on the air. One post a turn, and the flag is set by
  // a heartbeat that was answered, so this is a step of the loop and not a loop of its own.
  if (settingsDue_) {
    doSettings();
    return;
  }
  // And the console's turn, for the same reason (task p1.31-88): a person is on the exit node's
  // page waiting for what the board's console printed, and the server ends the ask after five
  // minutes without an answer. One post a turn, and the flag is set by a heartbeat that was
  // answered, so this is a step of the loop and not a loop of its own - and the ask itself is run
  // from the provider's own loop, never from here and never from inside the heartbeat.
  if (consoleDue_) {
    doConsoleResult();
    return;
  }
  // A claim before the batch: the server said work was waiting, and a job on the air is what
  // this exit node is for. One claim per heartbeat that said so.
  //
  // **Not while an update is in hand** (task p1.15-61, deliverable 7): `claimDue_` is left
  // standing rather than cleared, so the claim the server asked for is made once the update has
  // ended - and the observation batch below still goes out meanwhile, which is why this does not
  // return.
  if (claimDue_ && (updateProvider_ == nullptr || !updateProvider_->holdsJobs())) {
    doJobs();
    return;
  }
  // And the followed log's turn, **after the claim's work** (task p1.31-89, deliverable 4): a
  // person watching a log can wait a pass and a job cannot, so the posts come after the claim
  // above and not before it. One post a pass, at most `kLogPostsPerHeartbeat` after one
  // heartbeat, and only while a reply has said somebody is following - a board nobody follows
  // offers nothing here and this costs it one call of the follower.
  if (logPostsLeft_ > 0 && doConsoleLog()) return;
  // The oldest pending entry carries the moment it was heard, so how long a batch has waited is
  // a fact about the ring and needs no timer of its own.
  const uint32_t waited = ring_.empty() ? 0 : now - ring_.at(0).heardAtMillis;
  if (observationBatchDue(ring_.size(), waited)) {
    doObservations();
  }
}

bool AgentLoop::doConfig() {
  configDue_ = false;
  if (meter_.spend(0, [&] { return server_->fetchConfig(); })) {
    budget_ = server_->config().budget;
    pollIntervalS_ = server_->config().pollIntervalS > 0 ? server_->config().pollIntervalS : 30;
  } else {
    // The config call is a startup nicety - the heartbeat answers the budget, the poll interval
    // and the clock every time - so a failure here is noted and the loop starts anyway, at
    // whatever pace the answer earned. A 401 is the exception: there is no loop to start.
    if (noteFailure(server_->lastCall()) == ServerAction::Halt) return false;
    LOG_W("server: the startup config call did not answer; the heartbeat asks the same things every %d s",
          pollIntervalS_);
    heartbeatScheduled_ = true;
    nextHeartbeatAt_ = millis();
    return false;
  }
  heartbeatScheduled_ = true;
  nextHeartbeatAt_ = millis();  // the first heartbeat goes as soon as the hold, if any, is over
  return true;
}

void AgentLoop::buildHeartbeat(Heartbeat& hb) {
  hb.agentVersion = identity_->agentVersion;
  hb.transport = identity_->transport;  // the identity's word: onboard by default (task p1.6-23)
  hb.at = clock_->now();
  hb.companionPublicKey = publicKey_;              // nullptr while the radio has made no identity
  hb.companionFirmware = publicKey_ == nullptr ? nullptr : identity_->companionFirmware;
  hb.hasRadio = publicKey_ != nullptr;
  if (hb.hasRadio) hb.radio = identity_->radio;
  // The fourteen this firmware has a handler for - every type of API §3 since task p1.29-86 -
  // less any the mesh says it cannot carry (IMesh::supports, task p1.6-23: a link that cannot
  // carry a trace), and after them the types of the extension the board compiled in, if any
  // (IJobExtension.h): routing requires the type advertised, so this list is what the server may
  // send and nothing else (task p3-53). The Heltec's mesh carries all fourteen and it sets no
  // extension, so it sends the fourteen.
  int count = 0;
  for (int i = 0; i < kJobTypeCount; i++) {
    if (mesh_->supports(kJobTypes[i])) jobTypes_[count++] = kJobTypes[i];
  }
  if (const IJobExtension* extension = jobs_->extension()) {
    const int extra = extension->typeCount() < kMaxExtensionTypes ? extension->typeCount() : kMaxExtensionTypes;
    for (int i = 0; i < extra; i++) jobTypes_[count++] = extension->type(i);
  }
  hb.hasJobTypes = true;
  hb.jobTypes = jobTypes_;
  hb.jobTypeCount = count;
  hb.hasBudget = true;
  hb.budget = budget_;
  // The radio is the companion here: "connected" is "the SX1262 came up", and a board whose
  // radio did not is an exit node that hears nothing, which is what the alert of §10 is for.
  hb.companionConnected = publicKey_ != nullptr;
  hb.queueDepth = jobs_->queueDepth();
  hb.board = identity_->board;
  // The two of an agent that paces itself (EXIT-NODES §6). `loop()` sets no intent, so both are
  // 0 here and neither field is written: the Heltec's heartbeat is byte for byte what it was.
  hb.hasNextCheckInS = intent_.nextCheckInS > 0;
  hb.nextCheckInS = static_cast<int>(intent_.nextCheckInS);
  hb.hasMaxTransactionsThisWake = intent_.maxTransactionsThisWake > 0;
  hb.maxTransactionsThisWake = intent_.maxTransactionsThisWake;
  // The observer (task p1.7-28; meshmaster.dk's D-46): whatever the consumer's provider says,
  // and nothing at all when there is none - this library knows only that it is an object the
  // provider fills. A provider that answers false is one whose observer was turned off between
  // two heartbeats, and the member is left out for it as it is for a consumer that has none.
  hb.observer = nullptr;
  if (observerProvider_ != nullptr) {
    observer_ = HeartbeatObserver();
    if (observerProvider_->describeObserver(observer_)) hb.observer = &observer_;
  }
  // The flood scope (task p1.8-32; meshmaster.dk's D-47): the scope is the mesh's own
  // (IMesh::floodScope) and the three counts are the runner's, per flooded transaction since
  // boot. A mesh that says nothing about scope writes **no object at all** - its floods go out in
  // whatever its radio holds, which is what every exit node did before the field existed - and
  // its heartbeat is byte for byte what it was.
  hb.flood = nullptr;
  if (const char* scope = mesh_->floodScope()) {
    flood_ = HeartbeatFlood();
    flood_.scope = scope;
    flood_.unscopedRetry = jobs_->floodUnscopedRetry();
    const FloodCounts& counts = jobs_->floodCounts();
    flood_.answeredScoped = counts.answeredScoped;
    flood_.answeredUnscoped = counts.answeredUnscoped;
    flood_.unanswered = counts.unanswered;
    hb.flood = &flood_;
  }
  // The update, last (task p1.15-61; meshmaster.dk's task p4.42-244): the table word this board
  // can do something with, and the ask in hand with the newest step of its journal. Whatever the
  // consumer's provider says, and nothing at all when there is none or when it answers false -
  // which is what a build with no release key answers, because nothing could be signed in a way
  // it believes. This library knows only that it is an object the provider fills.
  hb.update = nullptr;
  updateWritten_ = false;
  if (updateProvider_ != nullptr) {
    update_ = HeartbeatUpdate();
    if (updateProvider_->describeUpdate(update_)) {
      hb.update = &update_;
      updateWritten_ = true;
    }
  }
  // The settings, last (task p1.25-77; meshmaster.dk's D-56 and its task p4.52-271): the revision
  // of what this consumer would report, and the ask it has in hand. Writing the member at all is
  // what says the board can be set from the server, so there is nothing at all when there is no
  // provider or when it answers false - and then the heartbeat is byte for byte what it was. This
  // library knows only that it is an object the provider fills.
  hb.settings = nullptr;
  if (settingsProvider_ != nullptr) {
    settings_ = HeartbeatSettings();
    if (settingsProvider_->describeSettings(settings_)) hb.settings = &settings_;
  }
  // The console, last of all (task p1.31-88; meshmaster.dk's D-59 and its task p4.63-291): the
  // lines this build will answer for, as its own console spells them. Writing the member at all is
  // what says the board can be asked, so there is nothing at all when there is no provider or when
  // it answers false - and then the heartbeat is byte for byte what it was. This library knows only
  // that it is an object the provider fills.
  hb.console = nullptr;
  if (consoleProvider_ != nullptr) {
    console_ = HeartbeatConsole();
    if (consoleProvider_->describeConsole(console_)) {
      // And whether this board's log can be followed (task p1.31-89): the **loop** writes that
      // field and not the console's provider, because it is the follower that knows - and the
      // contract puts it inside this member, so a board that writes no commands is never followed
      // either.
      console_.log = logFollower_ != nullptr && logFollower_->canFollowLog();
      hb.console = &console_;
    }
  }
  // **A job on the access list**, last of all (task p1.33-97; meshmaster.dk's task p4.64-296):
  // this library's job runner can send a job's first packet with no login before it, so every
  // build of it says so. It is not a provider's answer and not a setting - it is what this code
  // does - and the server writes `login: none` in a claim to an exit node that says it and to no
  // other, so saying it is what turns the whole arrangement on for this board.
  hb.accessList = true;
}

// The board's own link, proven: the link up *and* a time that came off the network. An RTC that
// held a plausible time across a software reset proves nothing about the network, so it is not
// enough; SNTP having answered, or the server's own time having been taken, means a packet of
// ours left this board and something answered it (task p1.2-10; IClock::fromNetwork).
bool AgentLoop::linkProven() const {
  if (server_ == nullptr || clock_ == nullptr || !server_->link().up) return false;
  return clock_->fromNetwork();
}

ServerAction AgentLoop::noteFailure(const IUplink::Call& call) {
  const ServerAction action = actionFor(call.reachable, call.httpStatus, call.retryAfterS);
  switch (action) {
    case ServerAction::Halt:
      halted_ = true;
      LOG_E("server: the token was refused (http 401): revoked, or wrong. Nothing more is sent until a person "
            "fixes it - `set meshmaster.token <token>` on this console.");
      break;
    case ServerAction::WaitRetryAfter: {
      // A 429, or the 502/503/504 of a deploy that said how long it would be: the wait is the
      // answer's own, to the second. The backoff does not double - a server that answered and
      // named a time has not gone unanswered - so this is neither a consecutive failure nor one
      // of the twelve the reboot guard counts. `httpFailures` is "a call that did not come back
      // 2xx, 401 and 429 apart", so a 5xx still shows up in the heartbeat's counters.
      const uint32_t wait = retryAfterMs(call.retryAfterS);
      holdUntil_ = millis() + wait;
      if (call.httpStatus != 429) counters_.httpFailures++;
      LOG_W("server: http %d; the wait is Retry-After's %lu s", call.httpStatus,
            static_cast<unsigned long>(wait / 1000));
      break;
    }
    case ServerAction::Discard:
      counters_.httpFailures++;
      LOG_W("server: http %d; this request will not get better by being sent again", call.httpStatus);
      break;
    case ServerAction::BackOff:
    default: {
      counters_.httpFailures++;
      counters_.consecutiveFailures++;
      if (counters_.consecutiveFailures == 1) firstFailureAtMillis_ = millis();
      // The sequence is 30 s, 60 s, 120 s ... up to its ceiling; what is waited is that plus or
      // minus a quarter, so two boards that lost the server together drift apart
      // (agent/Backoff.h). The ceiling is two minutes once this board's own link is proven and ten
      // while it is not: a server that is back deserves a call within minutes, and a WiFi that
      // associates and goes nowhere deserves the long wait it always had (task p1.2-10).
      backoffMs_ = nextBackoffMs(backoffMs_, linkProven());
      const uint32_t wait = withJitter(backoffMs_, platform_->random());
      holdUntil_ = millis() + wait;
      LOG_I("server: next attempt in %lu s (the %lu s step, jittered)", static_cast<unsigned long>(wait / 1000),
            static_cast<unsigned long>(backoffMs_ / 1000));
      // A link that is up and a server that has not answered for an hour and a half is a stack
      // that is wedged, not a server that is busy: the board restarts itself, having said why.
      // Both the count *and* the hour and a half, since task p1.2-10 brought the proven link's
      // ceiling down to two minutes: twelve failures can now be twenty minutes apart end to end,
      // and twenty minutes of a server being away is a deploy (src/Health.h).
      const uint32_t failingForMs = millis() - firstFailureAtMillis_;
      if (counters_.consecutiveFailures >= kRebootAfterFailures && failingForMs >= kRebootAfterFailingMs &&
          server_->link().up) {
        char why[64];
        // 41 characters and two counts of at most ten digits each: inside Health.h's
        // kMaxRebootWhyLen (63), which -Werror=format-truncation is what checks.
        std::snprintf(why, sizeof why, "%lu server calls unanswered in %lu min, wifi up",
                      static_cast<unsigned long>(counters_.consecutiveFailures),
                      static_cast<unsigned long>(failingForMs / 60000));
        // In one-wake mode the guard is **told and not taken** (task p1.5-18): a device that
        // sleeps has a supervisor of its own and its own idea of what a restart costs, and this
        // loop is one step of its wake and not the thing in charge of the board. The report says
        // the platform would have been asked.
        if (inWake_) {
          if (wakeReport_ != nullptr) {
            wakeReport_->rebootWanted = true;
            std::snprintf(wakeReport_->rebootWhy, sizeof wakeReport_->rebootWhy, "%s", why);
          }
          LOG_W("server: the platform would have been asked to reboot (%s); in one-wake mode it is not", why);
        } else {
          platform_->rebootForHealth(why);
        }
      }
      break;
    }
  }
  return action;
}

void AgentLoop::succeeded() {
  backoffMs_ = 0;
  counters_.consecutiveFailures = 0;
  holdUntil_ = millis();
}

void AgentLoop::heartbeatIfOverdue() {
  if (halted_ || inHeartbeat_ || server_ == nullptr || !server_->configured() || !heartbeatScheduled_) return;
  if (!server_->link().up) return;
  const uint32_t now = millis();
  if (!elapsed(now, holdUntil_) || !elapsed(now, nextHeartbeatAt_)) return;
  LOG_D("server: the heartbeat is due inside a job; sending it from the job's own wait");
  doHeartbeat();
}

bool AgentLoop::doHeartbeat() {
  inHeartbeat_ = true;
  Heartbeat hb;
  buildHeartbeat(hb);
  ErrorCounter errors[kHeartbeatCounters + kExtraCounterCap] = {
      {"overheard", mesh_->overheard()},
      {"wifiReconnects", counters_.wifiReconnects},
      {"httpFailures", counters_.httpFailures},
      {"observationsDropped", ring_.dropped()},
      // Task 06's two: what the RAM buffers had to throw away while the server was gone, and
      // how many times this board restarted itself to clear a wedged stack (src/Health.h). The
      // reboot count is in RTC memory, so it survives the restart it counts.
      {"resultsDropped", jobs_->resultsDropped()},
      {"reboots", platform_->selfReboots()},
  };
  int errorCount = kHeartbeatCounters;
  // And whatever else this consumer counts that this library knows nothing of (task p1.32-94):
  // the names are the provider's and go out beside the six. **A consumer that gives no provider
  // sends the six and nothing else**, which is the heartbeat it sent before, byte for byte.
  if (extraCounters_ != nullptr) {
    ExtraCounter extra[kExtraCounterCap];
    const int asked = extraCounters_->fillCounters(extra, kExtraCounterCap);
    for (int i = 0; i < asked && i < kExtraCounterCap; i++) {
      if (extra[i].name == nullptr || extra[i].name[0] == '\0') continue;
      errors[errorCount].name = extra[i].name;
      errors[errorCount].value = extra[i].value;
      errorCount++;
    }
  }
  hb.errors = errors;
  hb.errorCount = errorCount;

  HeartbeatReply reply;
  // Where an ask's keys are to be copied, if one comes: the store this loop's consumer gave it,
  // and nullptr for a consumer that gave none - which is a consumer that takes no ask
  // (task p1.25-77). It is the one field of the reply this end fills.
  reply.settingsStore = settingsStore_;
  const bool ok = meter_.spend(0, [&] { return server_->postHeartbeat(hb, reply); });
  inHeartbeat_ = false;
  // Whatever happened, the next one is due an interval from now: a failure backs off on top.
  nextHeartbeatAt_ = millis() + static_cast<uint32_t>(pollIntervalS_) * 1000u;
  if (!ok) {
    noteFailure(server_->lastCall());
    return false;
  }

  counters_.heartbeats++;
  lastHeartbeatAtMillis_ = millis();
  everHeartbeated_ = true;
  lastServerTimeUnix_ = reply.serverTimeUnix;
  int32_t difference = 0;
  const bool moved = clock_->takeServerTime(reply.serverTimeUnix, difference);
  lastHeartbeatAtEpoch_ = clock_->now();
  if (moved) LOG_W("clock: corrected by %ld s from the server's time", static_cast<long>(difference));

  if (reply.budget.maxTransactionsPerMinute != budget_.maxTransactionsPerMinute ||
      reply.budget.minGapSeconds != budget_.minGapSeconds) {
    budget_ = reply.budget;
    jobs_->setBudget(budget_);
    LOG_I("server: budget in force: %d/min, gap %d s", budget_.maxTransactionsPerMinute, budget_.minGapSeconds);
  }
  if (reply.pollIntervalS > 0 && reply.pollIntervalS != pollIntervalS_) {
    pollIntervalS_ = reply.pollIntervalS;
    LOG_I("server: poll interval %d s", pollIntervalS_);
  }
  nextHeartbeatAt_ = millis() + static_cast<uint32_t>(pollIntervalS_) * 1000u;
  lastJobsWaiting_ = reply.jobsWaiting;
  if (reply.jobsWaiting) claimDue_ = true;
  // The update (task p1.15-61). Three things, in this order, and none of them is a decision:
  // the member that went out was answered 2xx - which is what makes a heartbeat the third
  // condition of a trial, in the provider's own reckoning and not this library's - then the ask
  // the reply carried, then the turn a waiting result gets.
  if (updateProvider_ != nullptr) {
    if (updateWritten_) updateProvider_->onHeartbeatAnswered(update_);
    if (reply.hasUpdate) updateProvider_->onUpdateAsk(reply.update);
    if (reply.updateRefused) {
      LOG_W("server: the heartbeat reply carried an `update` this agent could not read; it was dropped");
    }
    updateResultDue_ = true;
  }
  // The settings (task p1.25-77). The member as it came, and then the turn the provider's report
  // or result gets. **The store is wiped the moment the provider has had the ask**: a value of one
  // is a secret as far as this library knows, so nothing of it outlives the call.
  if (settingsProvider_ != nullptr) {
    if (reply.hasSettings) {
      if (reply.settings.hasAsk && reply.settings.ask.truncated) {
        LOG_W("settings: ask %lld names more than this agent can read; the provider is to refuse it whole",
              reply.settings.ask.id);
      }
      settingsProvider_->onSettingsReply(reply.settings);
    }
    if (reply.settingsRefused) {
      LOG_W("server: the heartbeat reply carried a `settings` this agent could not read; it was dropped");
    }
    if (settingsStore_ != nullptr) settingsStore_->wipe();
    settingsDue_ = true;
  }
  // The console (task p1.31-88). The ask as it came - the same `id` again included, because what is
  // new is the provider's to decide - and then the turn a waiting result gets. The provider runs
  // nothing here: this is inside the heartbeat, which on this board can be inside a job.
  if (consoleProvider_ != nullptr) {
    if (reply.hasConsole && reply.console.hasAsk) consoleProvider_->onConsoleAsk(reply.console.ask);
    if (reply.consoleRefused) {
      LOG_W("server: the heartbeat reply carried a `console` this agent could not read; it was dropped");
    }
    consoleDue_ = true;
  }
  // And what it said about a person following the log (task p1.31-89): a state, read from every
  // reply. A member this agent could not read says **nothing** about it - the follow is left as
  // it was and the next reply decides - where an absent member is the server saying nobody is
  // following. No line is logged here, at any level: a line about a follow is a line to post.
  // And it is heard **only where this heartbeat said it could be followed**: a board with no
  // console provider writes no member at all, and one whose follower answered no wrote no `log`
  // inside it - a reply that says `follow` to either is a reply to a question that was not asked,
  // and nothing of it is acted on.
  if (logFollower_ != nullptr && hb.console != nullptr && hb.console->log) {
    if (!reply.consoleRefused) logFollower_->onFollowLog(reply.hasConsole && reply.console.follow);
    logPostsLeft_ = kLogPostsPerHeartbeat;
  }
  LOG_D("server: heartbeat reply: serverTime %s, budget %d/min gap %d s, poll %d s, jobs waiting %s",
        reply.serverTime, reply.budget.maxTransactionsPerMinute, reply.budget.minGapSeconds, reply.pollIntervalS,
        reply.jobsWaiting ? "yes" : "no");
  succeeded();
  return true;
}

bool AgentLoop::doConsoleLog() {
  if (logFollower_ == nullptr) {
    logPostsLeft_ = 0;
    return false;
  }
  const char* body = nullptr;
  size_t len = 0;
  if (!logFollower_->logToPost(body, len) || body == nullptr || len == 0) {
    logPostsLeft_ = 0;  // nothing to send: nothing more is asked of the follower this heartbeat
    return false;
  }
  logPostsLeft_--;
  bool notFollowing = false;
  bool refused = false;
  const bool ok = meter_.spend(len, [&] { return server_->postConsoleLog(body, len, notFollowing, refused); });
  logFollower_->onLogPosted(ok, notFollowing, refused);
  // **Nothing is logged here, whatever the answer** (task p1.31-89, deliverable 5): the one warn
  // line a follow that has begun to fail earns, and the one info line when it is getting through
  // again, are the follower's - it is the thing that knows which of the two this is. A line per
  // post, at any level, would be a line to post, and a board at `debug` would follow its own
  // following.
  //
  // Only a post that was **taken** earns another this heartbeat. A 409 has ended the follow, a
  // 400 would earn the same 400 for the next lines as often as they were offered, and a call that
  // did not go through is one to make again at the next heartbeat's turn and not four times now.
  if (!ok) logPostsLeft_ = 0;
  return true;
}

void AgentLoop::doPendingResults() {
  const int posted = jobs_->flushResults();
  const int after = jobs_->queueDepth();
  if (posted > 0) {
    counters_.resultsPosted += static_cast<uint32_t>(posted);
    LOG_I("jobs: %d result(s) that waited went through; %d still waiting", posted, after);
  }
  if (after == 0) {
    succeeded();
    return;
  }
  // Still there: the same backoff the heartbeat uses, so the buffer is not hammered.
  noteFailure(server_->lastCall());
}

void AgentLoop::doUpdateResult() {
  updateResultDue_ = false;
  if (updateProvider_ == nullptr) return;
  long long id = 0;
  const char* body = nullptr;
  size_t len = 0;
  if (!updateProvider_->resultToPost(id, body, len) || body == nullptr || len == 0) return;
  bool notFound = false;
  const bool ok = meter_.spend(0, [&] { return server_->postUpdateResult(id, body, len, notFound); });
  updateProvider_->onResultPosted(id, ok, notFound);
  if (ok) {
    LOG_I("update: the result of update %lld was taken by the server", id);
    succeeded();
    return;
  }
  if (notFound) {
    // The one 404: an id that is not this exit node's, or is no ask at all. The server has
    // nothing to record and nothing to wait for, so this is an answer and not a failure - it
    // earns no backoff.
    LOG_W("update: the server does not know update %lld; its result is not posted again", id);
    return;
  }
  LOG_W("update: the result of update %lld did not go through; it is posted again at the next heartbeat", id);
  noteFailure(server_->lastCall());
}

void AgentLoop::doSettings() {
  settingsDue_ = false;
  settingsOutcome_ = StepOutcome::Skipped;
  if (settingsProvider_ == nullptr || settingsBody_ == nullptr || settingsBodyLen_ == 0) return;
  // The result first: the server gives an ask an hour to be answered and asks for a report at
  // every heartbeat until one comes, so the one with a clock on it goes first. One post a turn.
  if (doSettingsResult()) return;
  doSettingsReport();
}

bool AgentLoop::doSettingsResult() {
  long long id = 0;
  SettingsResult result;
  if (!settingsProvider_->resultToPost(id, result)) return false;
  const size_t len = writeSettingsResult(result, settingsBody_, settingsBodyLen_);
  if (len == 0) {
    LOG_E("settings: the result of ask %lld did not fit in %u byte(s) and did not go out", id,
          static_cast<unsigned>(settingsBodyLen_));
    settingsProvider_->onSettingsResultPosted(id, false, false);
    settingsOutcome_ = StepOutcome::Failed;
    return true;
  }
  if (!meter_.mayPost(len)) {
    LOG_I("settings: the result of ask %lld is kept for the next wake: %u byte(s) and %u left", id,
          static_cast<unsigned>(len), static_cast<unsigned>(meter_.bytesLeft()));
    settingsOutcome_ = StepOutcome::NoBudget;
    return true;
  }
  bool notFound = false;
  const bool ok = meter_.spend(len, [&] { return server_->postSettingsResult(id, settingsBody_, len, notFound); });
  settingsProvider_->onSettingsResultPosted(id, ok, notFound);
  settingsOutcome_ = ok || notFound ? StepOutcome::Done : StepOutcome::Failed;
  if (ok) {
    LOG_I("settings: the result of ask %lld was taken by the server", id);
    succeeded();
    return true;
  }
  if (notFound) {
    // The one 404: an id that is not this exit node's, or is no ask at all. The server has
    // nothing to record and nothing to wait for, so this is an answer and not a failure - it
    // earns no backoff, as an update's own 404 does not.
    LOG_W("settings: the server does not know ask %lld; its result is not posted again", id);
    return true;
  }
  LOG_W("settings: the result of ask %lld did not go through; it is posted again at the next heartbeat", id);
  noteFailure(server_->lastCall());
  return true;
}

bool AgentLoop::doSettingsReport() {
  SettingsReport report;
  if (!settingsProvider_->reportToPost(report)) return false;
  const size_t len = writeSettingsReport(report, settingsBody_, settingsBodyLen_);
  if (len == 0) {
    // A report this buffer cannot hold is a report no server would take either: the contract's
    // own bound is 16 384 characters of JSON (mm::kMaxSettingsReportLen), and the provider is the
    // only thing that can shorten its table.
    LOG_E("settings: the report did not fit in %u byte(s) and did not go out",
          static_cast<unsigned>(settingsBodyLen_));
    settingsProvider_->onReportPosted(false, false);
    settingsOutcome_ = StepOutcome::Failed;
    return true;
  }
  if (!meter_.mayPost(len)) {
    LOG_I("settings: the report is kept for the next wake: %u byte(s) and %u left",
          static_cast<unsigned>(len), static_cast<unsigned>(meter_.bytesLeft()));
    settingsOutcome_ = StepOutcome::NoBudget;
    return true;
  }
  bool refused = false;
  const bool ok = meter_.spend(len, [&] { return server_->postSettingsReport(settingsBody_, len, refused); });
  settingsProvider_->onReportPosted(ok, refused);
  settingsOutcome_ = ok || refused ? StepOutcome::Done : StepOutcome::Failed;
  if (ok) {
    LOG_I("settings: the report went out: %u byte(s)", static_cast<unsigned>(len));
    succeeded();
    return true;
  }
  if (refused) {
    // The 400: the server named a field it would not store, nothing of the report was kept and
    // the one it already holds stands. The same bytes again would earn the same answer, so this
    // is an answer and not a failure to back off from - the provider heard it and decides.
    LOG_W("settings: the server would not store the report; it is not posted again as it stands");
    return true;
  }
  LOG_W("settings: the report did not go through; it is posted again at the next heartbeat");
  noteFailure(server_->lastCall());
  return true;
}

void AgentLoop::doConsoleResult() {
  consoleDue_ = false;
  if (consoleProvider_ == nullptr) return;
  long long id = 0;
  const char* body = nullptr;
  size_t len = 0;
  if (!consoleProvider_->resultToPost(id, body, len) || body == nullptr || len == 0) return;
  bool notFound = false;
  bool refused = false;
  const bool ok = meter_.spend(len, [&] { return server_->postConsoleResult(id, body, len, notFound, refused); });
  consoleProvider_->onConsoleResultPosted(id, ok, notFound, refused);
  if (ok) {
    LOG_I("console: the result of ask %lld was taken by the server", id);
    succeeded();
    return;
  }
  if (notFound) {
    // The one 404: the ask has ended, or is not this exit node's. The server has nothing to record
    // and nothing to wait for, so this is an answer and not a failure - it earns no backoff, as an
    // update's own 404 and a settings result's do not.
    LOG_W("console: the server does not know ask %lld; its result is not posted again", id);
    return;
  }
  if (refused) {
    // The 400: a field over its bound, named, and nothing of the result stored. The same bytes
    // again would earn the same answer, so this is an answer too - the provider heard it.
    LOG_W("console: the server would not store the result of ask %lld as it stands", id);
    return;
  }
  LOG_W("console: the result of ask %lld did not go through; it is posted again at the next heartbeat", id);
  noteFailure(server_->lastCall());
}

AgentLoop::Posted AgentLoop::postWhatWaits() {
  Posted posted;
  if (halted_ || inHeartbeat_ || server_ == nullptr || !server_->configured()) return posted;
  if (!server_->link().up) return posted;

  // One try at the results the offline buffer holds, in the order they were made and with the
  // timestamps they were made with (JobRunner::flushResults is what the loop's own pass calls).
  const int before = jobs_->queueDepth();
  if (before > 0) {
    const int went = jobs_->flushResults();
    if (went > 0) counters_.resultsPosted += static_cast<uint32_t>(went);
    posted.results = went;
    LOG_I("jobs: %d of %d result(s) that waited went through before the restart", went, before);
  }
  // And one batch of what the radio heard. `doObservations` is the loop's own call, so a batch
  // that goes out is consumed and one that does not stays in the ring - where the restart takes
  // it, which is what a restart has always cost (README.md, *It stays up*).
  if (ring_.size() > 0) {
    const size_t waiting = ring_.size();
    if (doObservations()) posted.observations = waiting - ring_.size();
    LOG_I("observations: %u of %u went through before the restart", static_cast<unsigned>(posted.observations),
          static_cast<unsigned>(waiting));
  }
  return posted;
}

uint32_t AgentLoop::epochOf(uint32_t heardAtMillis, uint32_t nowMs) const {
  const uint32_t now = clock_->now();
  const uint32_t agoS = (nowMs - heardAtMillis + 500u) / 1000u;
  return agoS < now ? now - agoS : now;
}

void AgentLoop::forgetBatchIfNotWhole() {
  if (batchCount_ == 0) return;
  // The batch is the ring's `batchCount_` oldest adverts. The ring drops its oldest when a push
  // finds it full, and `keepAcrossSleep` drops the newest the store had no room for: either can
  // leave the batch short, and a batch short of an advert is not the batch the server has under
  // that id. Posting the remainder under it would have the server de-duplicate on the id, store
  // nothing, and `ring_.consume` take the adverts it never saw. So the id goes and the adverts
  // that are left go out as a new batch (task p1.13-55).
  if (ring_.oldestSeq() == batchOldestSeq_ && ring_.size() >= batchCount_) return;
  LOG_W("observations: the batch of %u that was waiting for an answer is not the ring's oldest %u any more; "
        "its id is forgotten and a new batch is built",
        static_cast<unsigned>(batchCount_), static_cast<unsigned>(batchCount_));
  batchCount_ = 0;
  batchId_[0] = '\0';
}

size_t AgentLoop::buildBatch(uint32_t nowMs, char* out, size_t cap, size_t maxItems) {
  // A batch that is being retried is the same batch: the same items and the same client id, or
  // the server's de-duplication would take the id, store nothing, and the extra items would be
  // consumed unsent.
  size_t count = batchCount_ > 0 ? batchCount_ : ring_.size();
  if (count > kObservationBatchSize) count = kObservationBatchSize;
  if (count > maxItems) count = maxItems;
  if (count > ring_.size()) count = ring_.size();
  for (size_t i = 0; i < count; i++) {
    const HeardAdvert& a = ring_.at(i);
    ObservationItem& item = g_items[i];
    item = ObservationItem();
    // An advert restored from a kept image after a deep sleep carries the moment it was heard
    // (task p1.6-22); every other one is stamped from the uptime clock, as ever.
    item.at = a.heardAtEpoch != 0 ? a.heardAtEpoch : epochOf(a.heardAtMillis, nowMs);
    item.kind = "advert";
    toHex(a.publicKey, kPublicKeyLen, g_keys[i]);
    item.publicKey = g_keys[i];

    const int size = a.pathHashSize == 0 ? 1 : a.pathHashSize;
    int reported = a.pathByteLen / size;
    if (reported > kMaxHopsReported) reported = kMaxHopsReported;
    for (int h = 0; h < reported; h++) {
      toHex(&a.pathBytes[h * size], static_cast<size_t>(size), g_hops[i][h]);
      g_hopPtrs[i][h] = g_hops[i][h];
    }
    // The path goes only when all of it is there; the hop count is what the packet said either
    // way, so a longer path than this ring keeps is still reported as its length.
    item.hasPath = reported == a.hops;
    item.path = g_hopPtrs[i];
    item.pathCount = reported;
    item.hasHops = true;
    item.hops = a.hops;

    if (a.snrQ4 != kNoSnrQ4) {
      item.hasSnr = true;
      item.snr = static_cast<double>(a.snrQ4) / 4.0;
    }
    if (a.rssi != kNoRssi) {
      item.hasRssi = true;
      item.rssi = a.rssi;
    }

    const char* role = roleName(a.advType);
    if (a.name[0] != '\0' || a.hasPosition || role != nullptr) {
      item.hasFields = true;
      item.fields.name = a.name[0] != '\0' ? a.name : nullptr;
      item.fields.hasPosition = a.hasPosition;
      item.fields.latE6 = a.latE6;
      item.fields.lonE6 = a.lonE6;
      item.fields.role = role;
    }
  }
  batchCount_ = count;
  if (count == 0) return 0;
  if (batchId_[0] == '\0') {
    // "obs-" and 32 hex, the shape the .NET observer's Guid gives its batches.
    std::snprintf(batchId_, sizeof batchId_, "obs-%08" PRIx32 "%08" PRIx32 "%08" PRIx32 "%08" PRIx32,
                  platform_->random(), platform_->random(), platform_->random(), platform_->random());
    // Which adverts this id was built over, so that a drop from the front of the ring is seen.
    batchOldestSeq_ = ring_.oldestSeq();
  }
  return writeObservationBatch(batchId_, g_items, static_cast<int>(count), out, cap);
}

bool AgentLoop::doObservations(bool* capped) {
  const uint32_t now = millis();
  // A batch already built and not yet accepted is pending: it must go out again exactly as it
  // was, under the client id it was built with, or the server would de-duplicate on that id and
  // the items this one does not carry would be consumed unsent. **While it is still whole**:
  // one whose adverts the ring no longer holds is not that batch and is forgotten here, before
  // anything below treats this as a retry.
  forgetBatchIfNotWhole();
  const bool retrying = batchCount_ > 0;
  size_t len = buildBatch(now, g_batchJson, sizeof g_batchJson);
  // A wake on a metered uplink says how many bytes it may send, and a batch goes whole: the
  // length is only known once the JSON is written, so a **fresh** batch's count comes down by
  // half until the body fits. What is left stays in the ring with the moment each entry was
  // heard, which is what the next wake posts (the ring's own rule, Observations.h).
  if (!retrying) {
    while (len > meter_.bytesLeft() && batchCount_ > 1) {
      const size_t fewer = batchCount_ / 2;
      batchCount_ = 0;
      len = buildBatch(now, g_batchJson, sizeof g_batchJson, fewer);
    }
  }
  if (len > meter_.bytesLeft()) {
    LOG_I("observations: the shortest batch is %u bytes and this wake has %u left; the ring keeps them",
          static_cast<unsigned>(len), static_cast<unsigned>(meter_.bytesLeft()));
    // Nothing went out under this id, so a batch that was built here is forgotten whole: the next
    // wake builds a full one again rather than inheriting a count a byte cap shortened.
    if (!retrying) {
      batchCount_ = 0;
      batchId_[0] = '\0';
    }
    if (capped != nullptr) *capped = true;
    return false;
  }
  if (len == 0) {
    if (batchCount_ > 0) {
      LOG_E("observations: %u of them did not fit in %u bytes and were dropped",
            static_cast<unsigned>(batchCount_), static_cast<unsigned>(sizeof g_batchJson));
      ring_.consume(batchCount_);
    }
    batchCount_ = 0;
    batchId_[0] = '\0';
    return false;
  }

  int accepted = 0;
  bool duplicate = false;
  const bool ok =
      meter_.spend(len, [&] { return server_->postObservations(g_batchJson, len, accepted, duplicate); });
  if (ok) {
    counters_.batches++;
    counters_.observationsPosted += static_cast<uint32_t>(batchCount_);
    lastBatchAtEpoch_ = clock_->now();
    lastBatchCount_ = static_cast<int>(batchCount_);
    LOG_I("observations: %u posted, %d accepted%s", static_cast<unsigned>(batchCount_), accepted,
          duplicate ? " (the server had this batch already)" : "");
    ring_.consume(batchCount_);
    batchCount_ = 0;
    batchId_[0] = '\0';
    succeeded();
    return true;
  }

  if (noteFailure(server_->lastCall()) == ServerAction::Discard) {
    counters_.observationsRefused++;
    LOG_W("observations: the server refused the batch for good; %u dropped", static_cast<unsigned>(batchCount_));
    ring_.consume(batchCount_);
    batchCount_ = 0;
    batchId_[0] = '\0';
    succeeded();
    return false;
  }
  // Anything else: the batch is kept with its client id for the next attempt, and the server
  // de-duplicates on that id - so a batch it took whose answer was lost costs nothing twice.
  return false;
}

void AgentLoop::doJobs() {
  // One claim per heartbeat that said work was waiting. Whatever it hands over is run here and
  // now, one transaction at a time at the budget's pace, and every result is posted as its job
  // ends - which is why this call can take minutes at a budget of two a minute, and why the
  // console and the OLED are pumped through it (JobRunner::idle).
  claimDue_ = false;
  const int ran = jobs_->claimAndRun();
  if (ran < 0) {
    counters_.claimFailures++;
    noteFailure(server_->lastCall());
    return;
  }
  succeeded();
}


// ---- one wake (task p1.5-18) -------------------------------------------------------------------
//
// The same steps as `loop()`, in the same order, inside one bounded slice of time and energy.
// Every bound below is read through these four, so a budget that set none is a wake that does as
// much as it can - and every one of them is measured on the platform's millisecond clock, which
// in a test is the clock the test moves (support/FakePlatform.h).

uint32_t AgentLoop::wakeMsLeft() const { return meter_.wakeMsLeft(); }

bool AgentLoop::uplinkTimeLeft() const { return meter_.timeLeft(); }

int AgentLoop::transactionsLeft() const {
  if (intent_.maxTransactionsThisWake <= 0) return 0x7FFFFFFF;
  const int spent = static_cast<int>(jobs_->gate().transmissions() - transactionsAtWakeStart_);
  return intent_.maxTransactionsThisWake > spent ? intent_.maxTransactionsThisWake - spent : 0;
}

int AgentLoop::claimMax() const {
  const int left = transactionsLeft();
  if (left >= kClaimMax * kTransactionsPerJobAtLeast) return kClaimMax;
  return left / kTransactionsPerJobAtLeast;
}

uint32_t AgentLoop::estimateJobMs(const ClaimedJob& job, bool answeredLocally) const {
  const int n = transactionsOf(job);
  // A job the mesh answers without the air waits for no slot between its exchanges, because
  // `spend` returns before the gate for it (task p1.10-40): its cost is the replies and nothing
  // else. The exchanges themselves are unchanged in number - a 34-line read is thirty-four lines
  // either way - so only the gap falls away here.
  const uint32_t gapMs =
      answeredLocally ? 0u : static_cast<uint32_t>(budget_.minGapSeconds > 0 ? budget_.minGapSeconds : 0) * 1000u;
  const uint32_t replyMs = static_cast<uint32_t>(job.loginMs > 0 ? job.loginMs : 8000);
  return static_cast<uint32_t>(n > 0 ? n : 1) * (gapMs + replyMs);
}

void AgentLoop::wakeConfig(WakeReport& report) {
  // "If stale" is "if this uplink has none": a device that deep-sleeps loses the object with its
  // RAM, so the call happens once a boot and not once a wake - and `onLinkUp()` or
  // `reconfigure()` makes it due again, as they always did.
  if (!configDue_ && server_->hasConfig()) return;
  if (!uplinkTimeLeft()) {
    report.config = StepOutcome::NoTime;
    return;
  }
  report.config = doConfig() ? StepOutcome::Done : StepOutcome::Failed;
}

void AgentLoop::wakeHeartbeat(WakeReport& report) {
  if (!uplinkTimeLeft()) {
    report.heartbeat = StepOutcome::NoTime;
    return;
  }
  // The schedule exists for the pump: a job that outlasts the accepted interval sends the
  // heartbeat that fell due from inside its own wait (heartbeatIfOverdue), exactly as on the
  // board. At an interval of an hour that never happens, which is the point of proposing one.
  heartbeatScheduled_ = true;
  const bool ok = doHeartbeat();
  report.heartbeat = ok ? StepOutcome::Done : StepOutcome::Failed;
  if (ok) report.serverTime = lastServerTimeUnix_;
}

void AgentLoop::wakeResults(WakeReport& report) {
  if (jobs_->queueDepth() == 0) return;
  if (!uplinkTimeLeft()) {
    report.results = StepOutcome::NoTime;
    return;
  }
  const uint32_t failuresBefore = jobs_->postFailures();
  const int posted = jobs_->flushResults();
  report.resultsFlushed = posted;
  counters_.resultsPosted += static_cast<uint32_t>(posted);
  if (posted > 0) LOG_I("jobs: %d result(s) that waited went through", posted);
  if (jobs_->postFailures() > failuresBefore) {
    // The server, not the budget: the same backoff the heartbeat uses, so the buffer is not
    // hammered - and in one wake that backoff is a wait the caller is told to sleep through.
    report.results = StepOutcome::Failed;
    noteFailure(server_->lastCall());
  } else if (jobs_->queueDepth() > 0) {
    report.results = StepOutcome::NoBudget;
  } else {
    report.results = StepOutcome::Done;
    succeeded();
  }
}

void AgentLoop::wakeSettings(WakeReport& report) {
  if (settingsProvider_ == nullptr || !settingsDue_) return;
  if (!uplinkTimeLeft()) {
    report.settings = StepOutcome::NoTime;
    return;
  }
  doSettings();
  report.settings = settingsOutcome_;
}

void AgentLoop::wakeJobs(WakeReport& report) {
  claimDue_ = false;
  if (!lastJobsWaiting_) return;
  // How many claims this wake may make: its own bound and not the server's (task p1.20-69). 0 and
  // 1 are both the one claim every wake made before that task, so a caller that proposes nothing
  // makes the calls and the bytes it always made.
  const int maxClaims = intent_.maxClaimsThisWake > 1 ? intent_.maxClaimsThisWake : 1;
  while (true) {
    // Every claim is priced as the first is: the uplink's seconds, then what the transaction cap
    // can still hold at a job's cheapest price. Before the first, these two are the whole of why
    // no claim is made and the step's outcome says so; after one, the claim step is `Done` and
    // what ended the asking is `claimsEndedBy`.
    if (!uplinkTimeLeft()) {
      if (report.claimsMade == 0) {
        report.claim = StepOutcome::NoTime;
      } else {
        report.claimsEndedBy = "no time";
        LOG_I("jobs: %d claim(s) this wake and no more: this wake's seconds at the server are spent",
              report.claimsMade);
      }
      return;
    }
    const int max = claimMax();
    if (max < 1) {
      if (report.claimsMade == 0) {
        report.claim = StepOutcome::NoBudget;
      } else {
        report.claimsEndedBy = "no transactions";
      }
      LOG_I("jobs: this wake has %d transaction(s) left of its %d, which is less than a job: no claim is made",
            transactionsLeft(), intent_.maxTransactionsThisWake);
      return;
    }
    // `transactionsLeft` goes in every claim of this wake after the first and never in the first,
    // and is left out altogether by a wake whose intent proposed no cap: below 0 is not stated
    // (API §3, mm::writeClaimRequest). `holding` is the runner's own and goes in every claim.
    const int stated =
        (report.claimsMade == 0 || intent_.maxTransactionsThisWake <= 0) ? -1 : transactionsLeft();
    int count = jobs_->claim(max, stated);
    // **One more claim** (task p1.20-70). The server leases the jobs of a claim in the moment it
    // answers, so a claim whose answer did not come back whole - no reply after the request went
    // out, a 2xx with no body, a body that did not parse - has left it holding leases this end
    // knows nothing of, and on 21 November 2026 at Bellevue that cost a download its one attempt.
    // Such a claim is made **once** more, at once, in this wake, with the same `max` and the same
    // `holding`: nothing has been spent and nothing has changed between the two. A claim the
    // server **refused** is not asked again - the server spoke - and a second failure is not
    // asked a third time: it ends the wake's jobs exactly as a failure did before this task, and
    // the pair counts one `claimFailures` and not two.
    if (count < 0 && answerWasLost(server_->lastCall().reachable, server_->lastCall().httpStatus) &&
        uplinkTimeLeft()) {
      report.claimsLost++;
      LOG_W("jobs: the claim's answer did not come back whole (%s): the server may have leased jobs this exit node "
            "knows nothing of, so it is asked once more",
            server_->lastCall().error);
      count = jobs_->claim(max, stated);
    }
    if (count < 0) {
      counters_.claimFailures++;
      if (report.claimsMade == 0) {
        report.claim = StepOutcome::Failed;
      } else {
        report.claimsEndedBy = "the claim did not come back";
      }
      noteFailure(server_->lastCall());
      return;
    }
    report.claim = StepOutcome::Done;
    report.claimsMade++;
    report.jobsClaimed += count;
    succeeded();
    if (count == 0) {
      jobs_->endClaim();
      report.claimsEndedBy = "an empty claim";
      return;
    }

    const uint32_t keptBefore = jobs_->resultsKeptForBudget();
    const uint32_t againBefore = jobs_->handedOverAgain();
    wakeRunClaimed(report, count);
    report.jobsHandedOverAgain += static_cast<int>(jobs_->handedOverAgain() - againBefore);
    jobs_->endClaim();

    // Round again? Only when all of it holds: this wake may make another claim; nothing of the
    // claim just finished was kept back for the budget, because a wake that could not post what
    // it has must not take on more; and the answer to the last result said a claim now would be
    // handed a job. The time and the transactions are read at the top of the loop, where the
    // first claim reads them.
    if (report.claimsMade >= maxClaims) {
      report.claimsEndedBy = "the wake's claims";
      return;
    }
    if (jobs_->resultsKeptForBudget() > keptBefore) {
      report.claimsEndedBy = "a result kept";
      LOG_I("jobs: %d claim(s) this wake and no more: a result of the last one is kept for the next wake",
            report.claimsMade);
      return;
    }
    if (!jobs_->lastResultSaidJobsWaiting()) {
      report.claimsEndedBy = "nothing waits";
      return;
    }
    LOG_I("jobs: the server says more waits and this wake has room: claiming again (%d of %d)", report.claimsMade + 1,
          maxClaims);
  }
}

void AgentLoop::wakeRunClaimed(WakeReport& report, int count) {
  for (int i = 0; i < count; i++) {
    const ClaimedJob& job = jobs_->claimed(i);
    // A type the mesh declines is declined **before it is priced** (task p1.7-25). It spends no
    // transaction and puts nothing on the air, so there is no budget for it to be too large for:
    // run it and the runner answers `unsupported` with the reason in its log, which is what the
    // same job gets in `loop()`. Priced first, a bound `trace` on a mesh with no trace came back
    // `failed`, *wake budget*, which says this wake was too small for a job this unit will never
    // run at all.
    if (jobs_->meshDeclines(job)) {
      jobs_->runClaimed(i);
      report.jobsRun++;
      if (report.jobs == StepOutcome::Skipped) report.jobs = StepOutcome::Done;
      continue;
    }
    // A job this end already keeps a result for is **not run again** (task p1.20-70), and is
    // asked about here for the same reason the mesh is asked above: nothing of it goes on the
    // air, so there is no price for a bound to refuse. `runClaimed` is the one place that decides
    // it - it posts the kept result and runs nothing - and it is counted as neither run nor
    // refused, because the job was answered the first time it was handed over.
    if (jobs_->holdsResultFor(job.id)) {
      jobs_->runClaimed(i);
      if (report.jobs == StepOutcome::Skipped) report.jobs = StepOutcome::Done;
      continue;
    }
    // A job the mesh answers without the air is priced as what it is (task p1.10-43), from the
    // same door the run itself reads: no transaction, because `spend` counts none for it and the
    // wake's cap is a cap on the air; and no gap, because it waits for no slot. Asked once here,
    // before either bound is applied, so that the two agree with each other and with the run.
    // Priced as air instead, a 34-line local `config.read` looked like 952 s at the conservative
    // budget and a wake slice shorter than that refused - in seconds, at no transaction - the very
    // job the local door had just made fast.
    const bool local = jobs_->meshAnswersLocally(job);
    const int price = local ? 0 : transactionsOf(job);
    const int left = transactionsLeft();
    const uint32_t needMs = estimateJobMs(job, local);
    const uint32_t leftMs = wakeMsLeft();
    char why[160];
    // A job this wake cannot finish is reported `failed` with *wake budget* and nothing is sent
    // for it: what must never happen is a job claimed, leased, and silent (EXIT-NODES §6 as
    // built in meshmaster.dk's task 121 - what is left behind is queued and bound to nothing,
    // and a job the server did hand over is this agent's to answer). Its result goes through the
    // same budget as every other post (task p1.6-21), and when that has run out the result is
    // **kept** in the offline buffer rather than posted past the cap: "offline is normal" and a
    // late result is still taken (EXIT-NODES §5), which is the way of answering a lease that
    // costs no byte this wake has not got.
    if (price > left) {
      std::snprintf(why, sizeof why, "wake budget: %d transaction(s) left of this wake's %d and %s needs about %d",
                    left, intent_.maxTransactionsThisWake, job.type, price);
      jobs_->reportNotRun(i, why);
      report.jobsNotRun++;
      report.jobs = StepOutcome::NoBudget;
      continue;
    }
    if (needMs > leftMs) {
      std::snprintf(why, sizeof why, "wake budget: about %lu s left of this wake and %s needs about %lu s%s",
                    static_cast<unsigned long>(leftMs / 1000u), job.type,
                    static_cast<unsigned long>(needMs / 1000u),
                    local ? ", answered without the air" : "");
      jobs_->reportNotRun(i, why);
      report.jobsNotRun++;
      report.jobs = StepOutcome::NoTime;
      continue;
    }
    jobs_->runClaimed(i);
    report.jobsRun++;
    if (report.jobs == StepOutcome::Skipped) report.jobs = StepOutcome::Done;
  }
}

void AgentLoop::wakeObservations(WakeReport& report) {
  // The ring, oldest first, in as many batches as the byte cap and the clock allow. What does
  // not go stays with the moment each advert was heard, which is the next wake's to post
  // (Observations.h: the ring keeps `heardAtMillis` and the batch turns it into a timestamp).
  while (!ring_.empty()) {
    if (!uplinkTimeLeft()) {
      report.observations = StepOutcome::NoTime;
      break;
    }
    const size_t before = ring_.size();
    bool capped = false;
    const bool ok = doObservations(&capped);
    if (!ok) {
      report.observations = capped ? StepOutcome::NoBudget : StepOutcome::Failed;
      break;
    }
    report.batchesPosted++;
    report.observationsPosted += static_cast<int>(before - ring_.size());
    report.observations = StepOutcome::Done;
  }
}

WakeReport AgentLoop::wake(const WakeIntent& intent, const Budget& budget) {
  WakeReport report;
  if (server_ == nullptr || platform_ == nullptr || jobs_ == nullptr) {
    report.why = "the loop has not begun";
    return report;
  }

  intent_ = intent;
  inWake_ = true;
  wakeReport_ = &report;
  wakeStartedAtMs_ = millis();
  transactionsAtWakeStart_ = jobs_->gate().transmissions();
  // The three bounds every call of this wake is measured against, the runner's with the loop's:
  // one ledger, one byte cap, one set of uplink seconds (task p1.6-21).
  meter_.beginWake(budget.wakeSeconds, budget.uplinkSeconds, budget.postBytes);
  const uint32_t keptBefore = jobs_->resultsKeptForBudget();

  if (halted_) {
    // A 401 is still a 401 after a sleep: nothing is sent until a person fixes the token.
    report.why = "halted: the server refused the token (http 401)";
  } else if (!server_->configured()) {
    report.why = "not configured: the server's url and a token are needed";
  } else if (!server_->link().up) {
    report.why = "the uplink is down";
  } else if (!elapsed(millis(), holdUntil_)) {
    // A backoff or a Retry-After this agent is still inside, carried across the sleep by the
    // state: the wake sends nothing and the caller is told how much of it is left.
    report.why = "a wait the server asked for is still running";
  } else {
    wakeConfig(report);
    if (!halted_) wakeHeartbeat(report);
    // A heartbeat that did not come back is a server that is away: there is no accepted interval,
    // no `jobsWaiting` to believe and nothing to be gained by putting the rest of the wake on a
    // link that just failed. The backoff is in `sleepAtLeastS` and the next wake honours it.
    if (!halted_ && report.heartbeat == StepOutcome::Done) {
      wakeResults(report);
      wakeSettings(report);
      wakeJobs(report);
      wakeObservations(report);
    }
  }

  report.halted = halted_;
  report.acceptedIntervalS = pollIntervalS_;
  report.sleepAtLeastS = retrySeconds();
  // Every byte and every millisecond this wake spent at the server, whichever step spent it.
  report.bytesPosted = meter_.bytesPosted();
  report.uplinkMs = meter_.uplinkSpentMs();
  report.resultsKept = static_cast<int>(jobs_->resultsKeptForBudget() - keptBefore);
  report.transactionsSpent = static_cast<int>(jobs_->gate().transmissions() - transactionsAtWakeStart_);
  // What the sleep after this wake keeps: one image into the store, if there is one and it would
  // change what the store holds (task p1.6-22). Before `observationsLeft` is read, because what
  // the store cannot hold is dropped here and is not left in the ring either.
  keepAcrossSleep(report);
  report.observationsLeft = static_cast<int>(ring_.size());
  report.elapsedMs = millis() - wakeStartedAtMs_;
  report.counters = counters_;
  inWake_ = false;
  wakeReport_ = nullptr;
  meter_.endWake();

  LOG_I("wake: config %s, heartbeat %s, results %s, settings %s, claim %s, jobs %s, observations %s",
        stepOutcomeName(report.config), stepOutcomeName(report.heartbeat), stepOutcomeName(report.results),
        stepOutcomeName(report.settings), stepOutcomeName(report.claim), stepOutcomeName(report.jobs),
        stepOutcomeName(report.observations));
  LOG_I("wake: %d claim(s)%s%s, %d job(s) run, %d not run, %d transaction(s), %d batch(es), %u byte(s) posted; "
        "%lu ms of %lu at the server%s; next in %d s%s%s%s",
        report.claimsMade, report.claimsEndedBy[0] == '\0' ? "" : ", then ", report.claimsEndedBy,
        report.jobsRun, report.jobsNotRun, report.transactionsSpent, report.batchesPosted,
        static_cast<unsigned>(report.bytesPosted), static_cast<unsigned long>(report.uplinkMs),
        static_cast<unsigned long>(report.elapsedMs),
        report.resultsKept > 0 ? ", a result kept: budget" : "", report.acceptedIntervalS,
        report.sleepAtLeastS > 0 ? ", holding off first" : "",
        report.keptImageWritten ? ", an image kept for the sleep" : "",
        report.why[0] == '\0' ? "" : " - nothing was sent");
  if (report.why[0] != '\0') LOG_I("wake: %s", report.why);
  // The two sentences of task p1.20-70, said only when they happened: a claim whose answer was
  // lost and was asked once more, and a job the server handed over twice.
  if (report.claimsLost > 0) {
    LOG_I("wake: %d claim(s) whose answer did not come back whole and were asked once more", report.claimsLost);
  }
  if (report.jobsHandedOverAgain > 0) {
    LOG_I("wake: %d job(s) handed over again whose result this exit node kept: the kept result was posted, "
          "and nothing ran twice",
          report.jobsHandedOverAgain);
  }
  return report;
}

WakeState AgentLoop::state() const {
  WakeState saved;
  saved.version = WakeState::kVersion;
  saved.backoffMs = backoffMs_;
  saved.consecutiveFailures = counters_.consecutiveFailures;
  const uint32_t now = platform_ == nullptr ? 0 : millis();
  // Durations, not deadlines: millis() starts again from zero after a deep sleep.
  const int32_t left = static_cast<int32_t>(holdUntil_ - now);
  saved.holdForMs = left > 0 ? static_cast<uint32_t>(left) : 0;
  saved.failingForMs = counters_.consecutiveFailures == 0 ? 0 : now - firstFailureAtMillis_;
  saved.pollIntervalS = pollIntervalS_;
  saved.budget = budget_;
  saved.halted = halted_;
  saved.everHeartbeated = everHeartbeated_;
  saved.lastHeartbeatAtEpoch = lastHeartbeatAtEpoch_;
  saved.counters = counters_;
  return saved;
}

bool AgentLoop::restore(const WakeState& saved, uint32_t awayMs) {
  if (platform_ == nullptr) return false;
  if (saved.version != WakeState::kVersion) {
    LOG_W("wake: a state of version %lu was handed back and this firmware writes %lu; it is ignored",
          static_cast<unsigned long>(saved.version), static_cast<unsigned long>(WakeState::kVersion));
    return false;
  }
  const uint32_t now = millis();
  counters_ = saved.counters;
  counters_.consecutiveFailures = saved.consecutiveFailures;
  backoffMs_ = saved.backoffMs;
  // The sleep counts (task p1.10-42). A hold is a number of seconds of *real* time - the
  // backoff's thirty, or the Retry-After the server named - so what is still owed is what the
  // time away left of it, and nothing below zero. Until this, the sleep counted for nothing: the
  // first repeater-v2 unit woke every fifteen minutes on 8 November 2026 and spent a
  // thirty-second hold five or six seconds at a time, each of those wakes sending nothing, so one
  // failed call bought about ninety minutes of silence - and at the Walter's usual hour, six.
  const uint32_t owedMs = saved.holdForMs > awayMs ? saved.holdForMs - awayMs : 0;
  holdUntil_ = now + owedMs;
  // And the run of failures lasted through the sleep as well, because the reboot guard's ninety
  // minutes are ninety minutes of real time. Saturating, so a board that has been failing for
  // forty-nine days reads as *still failing* rather than wrapping round to *just started*; and
  // zero while nothing is failing, which is what `state()` saves in that case too.
  const uint64_t failing = static_cast<uint64_t>(saved.failingForMs) + awayMs;
  const uint32_t failingForMs = saved.consecutiveFailures == 0
                                    ? 0
                                    : static_cast<uint32_t>(failing > UINT32_MAX ? UINT32_MAX : failing);
  firstFailureAtMillis_ = now - failingForMs;
  pollIntervalS_ = saved.pollIntervalS > 0 ? saved.pollIntervalS : 30;
  budget_ = saved.budget;
  jobs_->setBudget(budget_);
  halted_ = saved.halted;
  everHeartbeated_ = saved.everHeartbeated;
  lastHeartbeatAtEpoch_ = saved.lastHeartbeatAtEpoch;
  // Only what is still owed *after* the time away is worth a line: a hold the sleep spent whole
  // is not a wait any more, and saying so at every wake would be the noise that hid this bug.
  if (owedMs > 0) {
    LOG_I("wake: %lu s of a wait the server asked for is still owed from before the sleep",
          static_cast<unsigned long>(owedMs / 1000u));
  }
  return true;
}

// ---- what a sleep keeps (task p1.6-22) -----------------------------------------------------------
//
// The offline buffer and the observation ring are RAM, and a deep sleep is the end of RAM: a
// result a wake kept - for its budget, or because the server would not take it - was lost at the
// sleep, and its job stayed leased until the server's lease lapsed. The WakeState cannot carry
// twelve kilobytes of results through an RTC memory that is nearly full, so the consumer lends a
// store and a scratch, the end of every wake writes one image of what is kept (agent/KeptImage.h:
// results first, oldest first, then the adverts, whole or not at all, checksummed), and the boot
// after the sleep reads it back. The image is what survives, so the buffer and the ring are made to
// agree with it: what it cannot hold is dropped here and counted in the two figures the heartbeat
// already carries, and a loss is a number on the exit node's page and not an accident.

void AgentLoop::setRetained(IRetained* store, uint8_t* scratch, size_t scratchLen) {
  retained_ = nullptr;
  imageScratch_ = nullptr;
  imageScratchLen_ = 0;
  imageKnown_ = false;
  keptRestored_ = false;
  if (store == nullptr) return;
  if (scratch == nullptr || scratchLen < kKeptImageHeaderLen || store->capacity() < kKeptImageHeaderLen) {
    LOG_E("kept: a store of %u bytes and a scratch of %u cannot hold an image's header (%u); nothing is kept",
          static_cast<unsigned>(store->capacity()), static_cast<unsigned>(scratch == nullptr ? 0 : scratchLen),
          static_cast<unsigned>(kKeptImageHeaderLen));
    return;
  }
  retained_ = store;
  imageScratch_ = scratch;
  imageScratchLen_ = scratchLen;
}

size_t AgentLoop::imageCap() const {
  if (retained_ == nullptr) return 0;
  const size_t cap = retained_->capacity();
  return cap < imageScratchLen_ ? cap : imageScratchLen_;
}

uint32_t AgentLoop::emptyImageCrc() {
  KeptImageWriter empty(imageScratch_, imageCap());
  empty.finish(jobs_->results().dropped(), ring_.dropped(), imagesRefused_);
  return empty.crc();
}

bool AgentLoop::restoreKept() {
  if (retained_ == nullptr || platform_ == nullptr || jobs_ == nullptr) return false;
  if (keptRestored_) {
    LOG_W("kept: the image was already read this boot; it is not read twice");
    return false;
  }
  keptRestored_ = true;
  const size_t cap = imageCap();
  const size_t got = retained_->read(imageScratch_, cap);
  if (got == 0) {
    // Nothing there - a first boot, an erased region. What the store "holds" is an image of
    // nothing, so a wake that keeps nothing will not write one.
    imageKnown_ = true;
    lastImageCrc_ = emptyImageCrc();
    LOG_I("kept: the store holds no image");
    return false;
  }
  KeptImageReader image;
  const char* refused = image.check(imageScratch_, got);
  if (refused != nullptr) {
    // Whole or not at all: nothing of a bad image reaches the buffer or the ring. The store is
    // unknown from here, so the next wake writes a fresh image over it whatever it would hold.
    imagesRefused_++;
    imageKnown_ = false;
    LOG_W("kept: the image in the store is refused whole: %s (%u byte(s) read; %lu image(s) refused in all)", refused,
          static_cast<unsigned>(got), static_cast<unsigned long>(imagesRefused_));
    return false;
  }
  ResultBuffer& results = jobs_->results();
  if (!results.empty() || !ring_.empty()) {
    LOG_W("kept: the buffer holds %u result(s) and the ring %u advert(s) already; what the image holds goes behind them",
          static_cast<unsigned>(results.count()), static_cast<unsigned>(ring_.size()));
  }
  for (size_t i = 0; i < image.resultCount(); i++) {
    long long jobId = 0;
    size_t len = 0;
    const char* body = image.result(i, jobId, len);
    if (body != nullptr) results.push(jobId, body, len);
  }
  const uint32_t nowMs = millis();
  // The pending batch is the image's first `batchCount()` adverts, so it is only that batch when
  // every one of them reaches the front of the ring: a ring that already held something, or an
  // advert of the batch that is dropped below, puts other adverts in front of it (task p1.13-55).
  // The reader has already held the id to ending inside its own block, so this length is sound;
  // it is checked all the same, because a cut id is another batch to the server.
  bool batchWhole = image.batchCount() > 0 && ring_.empty() && std::strlen(image.batchId()) < sizeof batchId_;
  size_t undated = 0;
  for (size_t i = 0; i < image.advertCount(); i++) {
    HeardAdvert a;
    if (!image.advert(i, a)) {
      if (i < image.batchCount()) batchWhole = false;
      break;
    }
    // An advert with no epoch is one no clock could date, and this version does not write one
    // (keepAcrossSleep, task p1.7-25). An image a build before 0.3.1 left behind can hold one:
    // it is dropped and counted here rather than stamped with the moment of this restore, which
    // is what gave it the wrong time in the first place.
    if (a.heardAtEpoch == 0) {
      undated++;
      if (i < image.batchCount()) batchWhole = false;
      continue;
    }
    // The moment it was heard travels as `heardAtEpoch`; the uptime clock it was heard on is
    // gone, so on this boot's clock it was heard "now" - which only the batch-due timer reads.
    a.heardAtMillis = nowMs;
    ring_.push(a);
  }
  if (undated > 0) {
    LOG_W("kept: %u advert(s) in the image carry no time at all; they are dropped rather than stamped with now",
          static_cast<unsigned>(undated));
  }
  if (batchWhole) {
    // The batch goes out again under the id it was built with, and the server de-duplicates on
    // it: the post the sleep lost the answer to costs nothing twice.
    std::memcpy(batchId_, image.batchId(), std::strlen(image.batchId()) + 1);
    batchCount_ = image.batchCount();
    batchOldestSeq_ = ring_.oldestSeq();
    LOG_I("kept: the batch of %u that was waiting for an answer came back with the image; it goes out again under "
          "the id it was built with",
          static_cast<unsigned>(batchCount_));
  } else if (image.batchCount() > 0) {
    LOG_W("kept: the batch of %u the image named is not the ring's oldest after the restore; its id is forgotten "
          "and a new batch is built",
          static_cast<unsigned>(image.batchCount()));
  }
  results.addDropped(image.resultsDropped());
  ring_.addDropped(image.observationsDropped() + static_cast<uint32_t>(undated));
  imagesRefused_ += image.imagesRefused();
  imageKnown_ = true;
  lastImageCrc_ = image.crc();
  LOG_I("kept: %u result(s) and %u advert(s) read back from the store (%u bytes); %lu result(s) and %lu advert(s) "
        "were dropped before the sleep",
        static_cast<unsigned>(image.resultCount()), static_cast<unsigned>(image.advertCount()),
        static_cast<unsigned>(image.length()), static_cast<unsigned long>(image.resultsDropped()),
        static_cast<unsigned long>(image.observationsDropped()));
  return true;
}

void AgentLoop::keepAcrossSleep(WakeReport& report) {
  if (retained_ == nullptr) return;
  const size_t cap = imageCap();
  KeptImageWriter image(imageScratch_, cap);
  // The batch still waiting for an answer, before a record is added, because the writer holds
  // room back for its id from here on (task p1.13-55). It is the ring's oldest `batchCount_`
  // adverts, which the image writes first, and `finish` drops it if the image did not hold them
  // all - a batch missing an advert is not that batch, and the next wake builds a new one.
  // A batch id that did not fit the image's block would come back cut, and a cut id is another
  // batch to the server; the two sizes are held together here rather than hoped about.
  static_assert(sizeof batchId_ <= kKeptBatchIdLen, "the kept image's block must hold a whole batch id");
  image.setPendingBatch(batchId_, batchCount_);

  // The results first, oldest first, whole ones only, stopping at the first that does not fit:
  // a lost result leaves a job leased, a lost advert is heard again.
  ResultBuffer& results = jobs_->results();
  size_t keptResults = 0;
  for (; keptResults < results.count(); keptResults++) {
    long long jobId = 0;
    size_t len = 0;
    const char* body = results.at(keptResults, jobId, len);
    if (body == nullptr || !image.addResult(jobId, body, len)) break;
  }
  const size_t resultsOut = results.count() - keptResults;

  // Then the adverts, with the moment each was heard: the one it came back from a sleep with, or
  // the clock's reading of the uptime it was heard at.
  //
  // **An advert neither of those can date is dropped here** (task p1.7-25). With no clock there
  // is no epoch to write and no age to carry: `heardAtMillis` is this boot's uptime, the sleep
  // is of unknown length, and the next boot's `restoreKept` would stamp the advert with the
  // moment of the restore - which is the wake that keeps adverts, the one where the heartbeat
  // failed, so it is wrong by the whole outage and not by seconds. An observation with the wrong
  // time is worse than none: it is what the server draws a coverage map from. So it is dropped
  // and counted in `observationsDropped`, where the heartbeat says so once a clock is back, and
  // the sleep is not asked to carry a duration no part of this image can bound.
  //
  // Every undatable advert is newer than every datable one - the restore gives each advert it
  // reads back an epoch, so only an advert heard on *this* boot can be without one - which is
  // why `dropNewest` below drops exactly these and the ones the store had no room for.
  const uint32_t nowMs = millis();
  const bool haveClock = clock_->hasTime();
  size_t keptAdverts = 0;
  size_t undated = 0;
  for (size_t i = 0; i < ring_.size(); i++) {
    const HeardAdvert& a = ring_.at(i);
    uint32_t epoch = a.heardAtEpoch;
    if (epoch == 0 && haveClock) epoch = epochOf(a.heardAtMillis, nowMs);
    if (epoch == 0) {
      undated++;
      // An advert of the pending batch that nothing can date is dropped like any other, and the
      // batch is short of it: the id is not kept, and the room held back for it goes back to the
      // records.
      if (i < batchCount_) image.forgetPendingBatch();
      continue;
    }
    if (!image.addAdvert(a, epoch)) break;
    keptAdverts++;
  }
  const size_t advertsOut = ring_.size() - keptAdverts;

  // What the store cannot hold is lost at the sleep, so it is dropped now and counted once, in
  // the heartbeat's own figures, and said once.
  if (resultsOut > 0 || advertsOut > 0) {
    results.dropNewest(resultsOut);
    ring_.dropNewest(advertsOut);
    report.resultsNotKept = static_cast<int>(resultsOut);
    report.observationsNotKept = static_cast<int>(advertsOut);
    if (undated > 0) {
      LOG_W("kept: %u advert(s) were heard on a boot that never got the time and nothing can date them; "
            "they are dropped rather than kept with the time of the next restore",
            static_cast<unsigned>(undated));
    }
    const size_t advertsTooMany = advertsOut - undated;
    if (resultsOut > 0 || advertsTooMany > 0) {
      LOG_W("kept: %u result(s) and %u advert(s) do not fit the %u bytes of the store and are dropped "
            "(%lu result(s), %lu advert(s) dropped in all)",
            static_cast<unsigned>(resultsOut), static_cast<unsigned>(advertsTooMany),
            static_cast<unsigned>(cap), static_cast<unsigned long>(results.dropped()),
            static_cast<unsigned long>(ring_.dropped()));
    }
  }

  const size_t len = image.finish(results.dropped(), ring_.dropped(), imagesRefused_);
  if (batchCount_ > 0 && image.batchCount() == 0) {
    LOG_W("kept: the batch of %u that is waiting for an answer did not fit the image whole; the boot after the "
          "sleep builds a new batch of what is left",
          static_cast<unsigned>(batchCount_));
  }
  if (imageKnown_ && image.crc() == lastImageCrc_) {
    // The store already holds this - the same results, the same adverts, the same counters - so
    // nothing is written: a wake that posted everything and keeps nothing costs no wear at all.
    LOG_D("kept: the store already holds this image; nothing written");
    return;
  }
  if (!retained_->write(imageScratch_, len)) {
    // What the store holds now is anybody's guess, so the next wake writes again regardless.
    imageKnown_ = false;
    LOG_E("kept: the store would not take an image of %u bytes; what the next boot finds is unknown",
          static_cast<unsigned>(len));
    return;
  }
  imageKnown_ = true;
  lastImageCrc_ = image.crc();
  report.keptImageWritten = true;
  LOG_I("kept: %u result(s), %u advert(s) and %u of them as a batch still waiting written to the store, "
        "%u bytes of %u",
        static_cast<unsigned>(image.resultCount()), static_cast<unsigned>(image.advertCount()),
        static_cast<unsigned>(image.batchCount()), static_cast<unsigned>(len), static_cast<unsigned>(cap));
}

void AgentLoop::report(TextOut& out) const {
  const uint32_t now = millis();
  char when[24];

  if (halted_) {
    out.println("state     halted: the server refused the token (http 401). Set meshmaster.token again.");
  } else if (!server_->configured()) {
    out.println("state     not configured: meshmaster.token is needed");
  } else if (!server_->link().up) {
    out.println("state     waiting for wifi");
  } else if (!elapsed(now, holdUntil_)) {
    out.printf("state     holding off for %lu s\r\n", static_cast<unsigned long>((holdUntil_ - now) / 1000));
  } else {
    out.println("state     running");
  }

  if (everHeartbeated_) {
    formatClock(lastHeartbeatAtEpoch_, when, sizeof when);
    out.printf("heartbeat last %s (%lu s ago), %lu answered; jobs waiting %s\r\n", when,
               static_cast<unsigned long>((now - lastHeartbeatAtMillis_) / 1000),
               static_cast<unsigned long>(counters_.heartbeats), lastJobsWaiting_ ? "yes" : "no");
  } else {
    out.println("heartbeat none answered yet");
  }
  if (heartbeatScheduled_) {
    const int32_t due = static_cast<int32_t>(nextHeartbeatAt_ - now);
    out.printf("next      in %ld s (poll %d s, budget %d/min gap %d s)\r\n",
               static_cast<long>(due > 0 ? due / 1000 : 0), pollIntervalS_, budget_.maxTransactionsPerMinute,
               budget_.minGapSeconds);
  } else {
    out.println("next      not scheduled");
  }

  if (counters_.batches > 0) {
    formatClock(lastBatchAtEpoch_, when, sizeof when);
    out.printf("batch     last %s, %d item(s); %lu batch(es), %lu observation(s) posted\r\n", when, lastBatchCount_,
               static_cast<unsigned long>(counters_.batches), static_cast<unsigned long>(counters_.observationsPosted));
  } else {
    out.println("batch     none posted yet");
  }
  out.printf("pending   %u of %u in the ring, %lu dropped, %lu heard in all\r\n",
             static_cast<unsigned>(ring_.size()), static_cast<unsigned>(ObservationRing::kCapacity),
             static_cast<unsigned long>(ring_.dropped()), static_cast<unsigned long>(ring_.heard()));
  // A batch that went out and was never answered goes out again under the same id, across a
  // sleep as well (task p1.13-55): a person at the port can see which of the waiting adverts
  // that is, and that the id did not change.
  if (batchCount_ > 0) {
    out.printf("batchid   %s: the oldest %u of them went out under it and are waiting for an answer\r\n",
               batchId_, static_cast<unsigned>(batchCount_));
  }
  out.printf("jobs      %lu claim(s), %lu job(s) run, %lu claim(s) unanswered; `jobs` prints the last ten\r\n",
             static_cast<unsigned long>(jobs_->claims()), static_cast<unsigned long>(jobs_->ran()),
             static_cast<unsigned long>(counters_.claimFailures));
  out.printf("errors    overheard %lu, wifiReconnects %lu, httpFailures %lu, observationsDropped %lu, "
             "resultsDropped %lu, reboots %lu; `errors` has the rest\r\n",
             static_cast<unsigned long>(mesh_->overheard()), static_cast<unsigned long>(counters_.wifiReconnects),
             static_cast<unsigned long>(counters_.httpFailures), static_cast<unsigned long>(ring_.dropped()),
             static_cast<unsigned long>(jobs_->resultsDropped()), static_cast<unsigned long>(platform_->selfReboots()));
  out.printf("requests  %u in the last minute of the 120 the policy allows, %lu held back; %lu batch(es) refused\r\n",
             static_cast<unsigned>(server_->limiter().inWindow(now)), static_cast<unsigned long>(server_->limiter().held()),
             static_cast<unsigned long>(counters_.observationsRefused));
}

void AgentLoop::reportErrors(TextOut& out) const {
  // The six the heartbeat carries, first and by their wire names, so that a figure on the exit
  // node's page can be found here without a translation - and then whatever else the consumer
  // keeps, by the names it gives them (task p1.32-94).
  const IUplink::LinkState link = server_->link();
  out.println("heartbeat the six counters the heartbeat reports, by the names the server shows");
  out.printf("  overheard            %lu  (mesh messages counted and dropped unread - a busy channel, not a fault)\r\n",
             static_cast<unsigned long>(mesh_->overheard()));
  out.printf("  wifiReconnects       %lu  (%u link(s) in all, %u drop(s))\r\n",
             static_cast<unsigned long>(counters_.wifiReconnects), static_cast<unsigned>(link.connects),
             static_cast<unsigned>(link.drops));
  out.printf("  httpFailures         %lu  (%lu in a row now, failing for %lu min; it restarts itself at %lu in "
             "a row and %lu min)\r\n",
             static_cast<unsigned long>(counters_.httpFailures),
             static_cast<unsigned long>(counters_.consecutiveFailures),
             static_cast<unsigned long>(
                 counters_.consecutiveFailures == 0 ? 0 : (millis() - firstFailureAtMillis_) / 60000),
             static_cast<unsigned long>(kRebootAfterFailures),
             static_cast<unsigned long>(kRebootAfterFailingMs / 60000));
  out.printf("  observationsDropped  %lu  (adverts the ring overwrote; %u of %u waiting, %lu heard in all)\r\n",
             static_cast<unsigned long>(ring_.dropped()), static_cast<unsigned>(ring_.size()),
             static_cast<unsigned>(ObservationRing::kCapacity), static_cast<unsigned long>(ring_.heard()));
  out.printf("  resultsDropped       %lu  (job results the buffer overwrote; %d waiting, %lu posted late)\r\n",
             static_cast<unsigned long>(jobs_->resultsDropped()), jobs_->queueDepth(),
             static_cast<unsigned long>(counters_.resultsPosted));
  out.printf("  reboots              %lu  (restarts this firmware asked for; `reboots` says why)\r\n",
             static_cast<unsigned long>(platform_->selfReboots()));
  // And the consumer's own, by the same wire names and under the same heading (task p1.32-94):
  // the server keeps a row for a counter it has never seen exactly as it keeps one for these,
  // and the exit node's page lists it beside them.
  if (extraCounters_ != nullptr) {
    ExtraCounter extra[kExtraCounterCap];
    const int asked = extraCounters_->fillCounters(extra, kExtraCounterCap);
    for (int i = 0; i < asked && i < kExtraCounterCap; i++) {
      if (extra[i].name == nullptr || extra[i].name[0] == '\0') continue;
      out.printf("  %-20s %lld  (%s)\r\n", extra[i].name, extra[i].value,
                 extra[i].note != nullptr ? extra[i].note : "this board's own");
    }
  }
  out.println("beside    counters the server does not get, for a person at the port");
  out.printf("  claims unanswered    %lu\r\n", static_cast<unsigned long>(counters_.claimFailures));
  out.printf("  results not taken    %lu  (at the first attempt)\r\n",
             static_cast<unsigned long>(jobs_->postFailures()));
  out.printf("  batches refused      %lu  (the server would not have them, ever)\r\n",
             static_cast<unsigned long>(counters_.observationsRefused));
  out.printf("  observations posted  %lu in %lu batch(es)\r\n",
             static_cast<unsigned long>(counters_.observationsPosted), static_cast<unsigned long>(counters_.batches));
  out.printf("  heartbeats answered  %lu\r\n", static_cast<unsigned long>(counters_.heartbeats));
  out.printf("  undecodable adverts  %lu\r\n", static_cast<unsigned long>(mesh_->counters().advertsDropped));
}

void AgentLoop::describe(char* out, size_t cap) const {
  if (halted_) {
    std::snprintf(out, cap, "halted: http 401, the token was refused");
    return;
  }
  if (!everHeartbeated_) {
    std::snprintf(out, cap, "no heartbeat answered yet; %u advert(s) waiting", static_cast<unsigned>(ring_.size()));
    return;
  }
  char when[24];
  formatClock(lastHeartbeatAtEpoch_, when, sizeof when);
  std::snprintf(out, cap, "last at %s, %lu answered, poll %d s; %lu observation(s) posted, %u waiting, %lu dropped",
                when, static_cast<unsigned long>(counters_.heartbeats), pollIntervalS_,
                static_cast<unsigned long>(counters_.observationsPosted), static_cast<unsigned>(ring_.size()),
                static_cast<unsigned long>(ring_.dropped()));
}

bool AgentLoop::online() const {
  if (!everHeartbeated_ || counters_.consecutiveFailures != 0 || halted_) return false;
  // `holdUntil_` is set to `millis()` by every success, so `elapsed` is true the moment a call
  // is answered and this is only ever false while a wait is actually running.
  return elapsed(millis(), holdUntil_);
}

uint32_t AgentLoop::retrySeconds() const {
  const int32_t left = static_cast<int32_t>(holdUntil_ - millis());
  return left > 0 ? static_cast<uint32_t>(left) / 1000 : 0;
}

}  // namespace mm
