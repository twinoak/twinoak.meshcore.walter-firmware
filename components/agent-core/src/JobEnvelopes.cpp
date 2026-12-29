#include <agent/JobEnvelopes.h>

#include <agent/Json.h>

#include <cstdio>
#include <cstring>
#include <new>

#include <agent/Iso8601.h>
#include <agent/JsonWriter.h>

namespace mm {

namespace {

void say(char* err, size_t cap, const char* text) {
  if (err == nullptr || cap == 0) return;
  std::snprintf(err, cap, "%s", text);
}

void copyText(const char* from, char* to, size_t cap) {
  if (from == nullptr) {
    to[0] = '\0';
    return;
  }
  std::snprintf(to, cap, "%s", from);
}

// Two public keys as hex, compared case-folded and whole (task p1.36-102): the claim writes a key
// in whichever case the server holds it and this board's own is written once at start-up, so a
// comparison that is not folded would read *somebody else's key* off the same bytes.
bool sameKeyHex(const char* a, const char* b) {
  if (a == nullptr || b == nullptr || a[0] == '\0' || b[0] == '\0') return false;
  size_t i = 0;
  for (; a[i] != '\0' && b[i] != '\0'; i++) {
    const char x = (a[i] >= 'A' && a[i] <= 'Z') ? static_cast<char>(a[i] - 'A' + 'a') : a[i];
    const char y = (b[i] >= 'A' && b[i] <= 'Z') ? static_cast<char>(b[i] - 'A' + 'a') : b[i];
    if (x != y) return false;
  }
  return a[i] == '\0' && b[i] == '\0';
}

}  // namespace

const char* const kJobTypes[kJobTypeCount] = {"status",       "telemetry", "neighbours", "config.read",    "config.apply",
                                              "cli",          "trace",     "discover",   "advert.request", "clock.sync",
                                              "password.set", "acl.set",   "reboot",     "route.flood"};

const char* passwordFieldName(PasswordField f) {
  switch (f) {
    case PasswordField::Admin: return "adminPassword";
    case PasswordField::Guest: return "guestPassword";
    case PasswordField::None:
    default: return "";
  }
}

bool isKnownJobType(const char* type) {
  if (type == nullptr) return false;
  for (int i = 0; i < kJobTypeCount; i++) {
    if (std::strcmp(type, kJobTypes[i]) == 0) return true;
  }
  return false;
}

const char* outcomeName(Outcome o) {
  switch (o) {
    case Outcome::Ok: return "ok";
    case Outcome::Unreachable: return "unreachable";
    case Outcome::Unauthorized: return "unauthorized";
    case Outcome::Unsupported: return "unsupported";
    case Outcome::Timeout: return "timeout";
    case Outcome::Failed:
    default: return "failed";
  }
}

namespace {

// JobTypes.CredentialClasses on the server, as a predicate.
bool typeAllowsClass(const char* type, CredentialClass c) {
  if (std::strcmp(type, "trace") == 0) return c == CredentialClass::None;
  // The three any login is answered. `neighbours` joined them in task p1.2-10, read from the
  // firmware this project pins: examples/simple_repeater/MyMesh.cpp at a2921870 guards
  // REQ_TYPE_GET_ACCESS_LIST with `sender->isAdmin()` (line 262) and REQ_TYPE_GET_NEIGHBOURS
  // with nothing at all (line 276), so a guest login gets the neighbour list. The server sends
  // the job at class `guest` for a guest-only pair since its task p4.7-94
  // (EXIT-NODES §7's table), and this board answered `unsupported` where the Pi agent answered
  // the list. `guest` with a grant on the repeater is still refused, below.
  if (std::strcmp(type, "status") == 0 || std::strcmp(type, "telemetry") == 0 ||
      std::strcmp(type, "neighbours") == 0) {
    return c == CredentialClass::Guest || c == CredentialClass::Acl || c == CredentialClass::Admin;
  }
  // `discover` at the guest door. The server sends the pairing step of a guest pair at class
  // `guest` since its task p4.7-94 (`JobTypes.CredentialClasses`: `Discover => [Guest, Admin]`),
  // because a guest login teaches the path like any other and a repeater whose owner never set a
  // guest password answers a blank one *at guest* (DECISIONS A-4, task p4.5-81) - and this board
  // answered `unsupported` where the .NET agent logged in, which ended meshmaster.dk's
  // association 9 `failed` on 11 October 2026 before anything went on the air. `admin` is still
  // the class a discover nobody chose one for gets (`LowestCredentialClass`), and `acl` and
  // `none` stay refused: at either the login carries no password, which is the ACL login, and a
  // repeater that has not granted our key an entry answers that with silence (task p3.5-40).
  if (std::strcmp(type, "discover") == 0) {
    return c == CredentialClass::Guest || c == CredentialClass::Admin;
  }
  // `route.flood` is a measurement and not a read: the login **is** the whole job, and the class
  // is the one the claim says (task p1.29-86; meshmaster.dk's task p4.58-282, `acl` where this
  // exit node holds an entry on the repeater and `guest` where it holds none). `admin` is not one
  // of them - it would put the admin password on the air to measure a route, and rewrite the
  // entry of this key to admin while doing it - and neither is `none`, which has no login to make
  // and so no reply to read a route out of.
  if (std::strcmp(type, "route.flood") == 0) {
    return c == CredentialClass::Guest || c == CredentialClass::Acl;
  }
  // acl.set, config.read, and everything that writes: the admin password, and nothing less.
  return c == CredentialClass::Admin;
}

}  // namespace

bool canRun(const ClaimedJob& job, char* why, size_t whyCap) {
  if (!isKnownJobType(job.type)) {
    if (why != nullptr && whyCap > 0) {
      std::snprintf(why, whyCap, "no handler for job type '%s' in this firmware", job.type);
    }
    return false;
  }
  if (!typeAllowsClass(job.type, job.credentialClass)) {
    if (why != nullptr && whyCap > 0) {
      std::snprintf(why, whyCap, "a %s job cannot run at class %s on this firmware", job.type,
                    credentialClassName(job.credentialClass));
    }
    return false;
  }
  if (job.credentialClass == CredentialClass::Guest && job.hasAclLevel) {
    // The claim refuses to hand the guest password to an exit node that holds a grant on the
    // repeater (task p4.1-60), and so does this board when a claim carries both anyway: a guest
    // login from this key would rewrite the granted entry to guest.
    if (why != nullptr && whyCap > 0) {
      std::snprintf(why, whyCap,
                    "this exit node holds a grant on this repeater and will not log in with the guest password, "
                    "which would demote the entry (task p4.1-60)");
    }
    return false;
  }
  if (job.repeaterKey[0] == '\0') {
    if (why != nullptr && whyCap > 0) std::snprintf(why, whyCap, "the repeater has no public key; nothing to address");
    return false;
  }
  if (why != nullptr && whyCap > 0) why[0] = '\0';
  return true;
}

bool readsOwnerInfo(const ClaimedJob& job) {
  if (std::strcmp(job.type, "status") != 0) return false;
  return job.statusVersion;
}

bool servedWholeAtGuest(const char* type) {
  if (type == nullptr) return false;
  return std::strcmp(type, "status") == 0 || std::strcmp(type, "neighbours") == 0;
}

bool guestIsEnough(const char* type, CredentialClass credentialClass, uint8_t grantedRole) {
  return credentialClass == CredentialClass::Acl && servedWholeAtGuest(type) &&
         (grantedRole & kPermRoleMask) == kPermGuest;
}

// The server's `AccessListJobs.LevelNeeded`, which is a reading of `MyMesh` at the pin: the three
// reads need an entry at any level, the five console lines need admin, and everything else is
// never sent without a login (agent/JobEnvelopes.h has the reason for each).
uint8_t levelNeededOnTheEntry(const char* type) {
  if (type == nullptr) return 0;
  if (std::strcmp(type, "status") == 0 || std::strcmp(type, "telemetry") == 0 ||
      std::strcmp(type, "neighbours") == 0) {
    return kPermReadOnly;
  }
  if (std::strcmp(type, "config.read") == 0 || std::strcmp(type, "config.apply") == 0 ||
      std::strcmp(type, "cli") == 0 || std::strcmp(type, "advert.request") == 0 ||
      std::strcmp(type, "reboot") == 0 || std::strcmp(type, "clock.sync") == 0 ||
      std::strcmp(type, "acl.set") == 0) {
    return kPermAdmin;
  }
  return 0;
}

bool entryMeetsTheNeed(const ClaimedJob& job, const char* ownKeyHex) {
  if (!job.loginNone) return false;
  const uint8_t needed = levelNeededOnTheEntry(job.type);
  if (needed == 0) return false;
  if (!job.hasAclLevel) return false;
  // The level as the claim wrote it, compared as a number and not masked: a value above admin is
  // not a role to fold back into one, and 0 - *this key should hold nothing* - meets nothing.
  if (job.aclLevel < static_cast<int>(needed)) return false;
  // **The one form of `acl.set` that may be run with no login** (task p1.36-102): the removal of
  // this exit node's own key, which is the revoke. Anything else is somebody else's entry, or our
  // own at a level that leaves the line unconfirmable without a blank login.
  if (std::strcmp(job.type, "acl.set") != 0) return true;
  if (!job.hasAclSet || job.aclSetLevel != 0) return false;
  return sameKeyHex(job.aclSetKey, ownKeyHex);
}

bool sharesLogin(const ClaimedJob& a, const ClaimedJob& b) {
  if (a.id == b.id) return false;
  for (int i = 0; i < a.groupCount; i++) {
    if (a.groupWith[i] == b.id) return true;
  }
  for (int i = 0; i < b.groupCount; i++) {
    if (b.groupWith[i] == a.id) return true;
  }
  return false;
}

bool leaseLapsed(uint32_t leaseUntil, bool hasTime, uint32_t nowEpoch) {
  if (leaseUntil == 0 || !hasTime) return false;
  return nowEpoch >= leaseUntil;
}

size_t writeClaimRequest(int max, char* out, size_t cap, int transactionsLeft, const long long* holding,
                         int holdingCount) {
  JsonWriter w(out, cap);
  w.beginObject();
  w.key("max");
  w.integer(max);
  // After `max`, and only when there is something to say: the member is left out for the first
  // claim of a wake and for every claim of a wake that proposed no cap, so those bodies carry
  // nothing of it (API §3).
  if (transactionsLeft >= 0) {
    w.key("transactionsLeft");
    w.integer(transactionsLeft);
  }
  // And `holding` last (task p1.20-70). A count below 0 leaves the member out - *this agent does
  // not say* - and 0 writes `[]`, which says *nothing is held*; the server reads the two
  // differently, so the distinction is the writer's to keep. The list is bounded here as well as
  // by its caller: a claim is never cut in half for want of room, and a longer list than this
  // library can hold is a bug in the caller and not a request the server should have to read.
  if (holdingCount >= 0) {
    const int count = holdingCount > kClaimHoldingMax ? kClaimHoldingMax : holdingCount;
    w.key("holding");
    w.beginArray();
    for (int i = 0; i < count && holding != nullptr; i++) {
      w.comma();
      w.integer(holding[i]);
    }
    w.endArray();
  }
  w.endObject();
  return w.overflowed() ? 0 : w.length();
}

bool resultReplySaysJobsWaiting(const char* json, size_t len) {
  if (json == nullptr || len == 0) return false;
  JsonDocument doc;
  if (deserializeJson(doc, json, len)) return false;
  JsonObjectConst root = doc.as<JsonObjectConst>();
  if (root.isNull()) return false;
  JsonVariantConst waiting = root["jobsWaiting"];
  // Absent, or a member of another type, is nothing - and nothing is false: the server writes
  // this only to an exit node that paces itself, and a reply that does not carry it is not a
  // reply that says there is more.
  return waiting.is<bool>() && waiting.as<bool>();
}

bool resultIsTheServersVerdict(int httpStatus) {
  // Written out rather than as a range, because the half of the list that matters is the statuses
  // that are **not** here: a 401, a 403, a 408, a 429 and every 5xx are about the token, the
  // pause, the clock or the server, and the result they did not take is posted again when that is
  // over. Anything this function does not know keeps the result, which is this firmware's
  // behaviour since the offline buffer was written: a result dropped is gone, and a result kept
  // too long is counted, said, and bounded by the buffer.
  switch (httpStatus) {
    case 400:  // the envelope, or the job type's own contract
    case 404:  // no such job, or this exit node never attempted it
    case 409:  // the clientId belongs to another job
    case 410:
    case 413:  // larger than the server will read
    case 422:
      return true;
    default:
      return false;
  }
}

bool parseClaimResponse(char* json, size_t len, ClaimedJob* jobs, int max, int& count, uint32_t& serverTime, char* err,
                        size_t errCap) {
  count = 0;
  serverTime = 0;
  // Two jobs with a path, an idempotency key and a label is about a kilobyte; this is the one
  // reply of the protocol that is read rather than written here. The input is a `char*`, which
  // puts ArduinoJson in zero-copy mode: every string the document holds points into `json`
  // itself and the pool keeps no copy, so a password in the claim is in the caller's buffer and
  // in the job's credential and nowhere else once this returns.
  JsonDocument doc;
  const DeserializationError e = deserializeJson(doc, json, len);
  if (e) {
    char msg[96];
    std::snprintf(msg, sizeof msg, "not JSON: %s", e.c_str());
    say(err, errCap, msg);
    return false;
  }
  JsonObjectConst root = doc.as<JsonObjectConst>();
  if (root.isNull()) {
    say(err, errCap, "not a JSON object");
    return false;
  }
  const char* when = root["serverTime"];
  if (when == nullptr || !parseUtc(when, serverTime)) {
    say(err, errCap, "missing or malformed: serverTime");
    return false;
  }
  JsonArrayConst list = root["jobs"];
  if (list.isNull()) {
    say(err, errCap, "missing: jobs");
    return false;
  }

  for (JsonObjectConst j : list) {
    if (count >= max) break;  // the server was asked for `max`; anything past it is not taken
    // Built in place, in the caller's slot: a job holds a password, and a local copy of it on
    // this stack frame would be one more thing to wipe.
    ClaimedJob& job = jobs[count];
    job.credential.wipe();
    new (&job) ClaimedJob();

    JsonVariantConst id = j["id"];
    if (!id.is<long long>()) {
      say(err, errCap, "a job has no id");
      return false;
    }
    job.id = id.as<long long>();

    const char* type = j["type"];
    if (type == nullptr) {
      say(err, errCap, "a job has no type");
      return false;
    }
    copyText(type, job.type, sizeof job.type);

    JsonObjectConst repeater = j["repeater"];
    if (repeater.isNull()) {
      say(err, errCap, "a job has no repeater");
      return false;
    }
    job.repeaterId = repeater["id"] | 0LL;
    copyText(repeater["label"], job.repeaterLabel, sizeof job.repeaterLabel);
    copyText(repeater["publicKey"], job.repeaterKey, sizeof job.repeaterKey);

    if (!parseCredentialClass(j["credentialClass"] | "none", job.credentialClass)) {
      say(err, errCap, "a job has a credential class this firmware does not know");
      return false;
    }

    const char* lease = j["leaseUntil"];
    if (lease == nullptr || !parseUtc(lease, job.leaseUntil)) {
      say(err, errCap, "a job has no leaseUntil");
      return false;
    }

    JsonObjectConst timeouts = j["timeouts"];
    if (!timeouts.isNull()) {
      job.perHopMs = timeouts["perHopMs"] | job.perHopMs;
      job.loginMs = timeouts["loginMs"] | job.loginMs;
    }

    JsonObjectConst credential = j["credential"];
    if (!credential.isNull()) {
      JsonVariantConst acl = credential["acl"];
      if (acl.is<int>()) {
        job.hasAclLevel = true;
        job.aclLevel = acl.as<int>();
      } else if (acl.is<bool>() && acl.as<bool>()) {
        // The pre-task-60 shape, `{"acl": true}`: a grant whose level the server did not say.
        job.hasAclLevel = true;
        job.aclLevel = kPermReadOnly;
      }
      // The passwords: the material of the job's class, straight from the buffer into the
      // job's fixed credential (Credentials.h), and the buffer is the caller's to wipe. The new
      // password of a password.set travels here too, never in the payload (task p4-55).
      job.credential.setAdminPassword(credential["adminPassword"].as<const char*>());
      job.credential.setGuestPassword(credential["guestPassword"].as<const char*>());
      job.credential.setNewPassword(credential["newPassword"].as<const char*>());
      copyText(credential["candidate"].as<const char*>(), job.credentialCandidate, sizeof job.credentialCandidate);
    }

    // **A region load may be open on this repeater** (task p1.33-96): `true` or absent, never
    // `false`, and read for every type - a job that sends no console line ignores it by sending
    // none. A claim from a server that has never heard of the member says nothing, and nothing is
    // false, which is what every claim said before meshmaster.dk's task p4.64-294.
    job.closeRegionLoad = j["closeRegionLoad"] | false;

    // **This job logs in to nobody** (task p1.33-97): `login`, whose one value is `none`. Anything
    // else - another word, a number, a server that has never heard of the member - is read as
    // absent, which is the claim every exit node got before this task. Read for every type: what
    // the word may be said for is the server's business, and what it is obeyed for is
    // `entryMeetsTheNeed`'s.
    job.loginNone = std::strcmp(j["login"] | "", kJobLoginNone) == 0;

    // **The repeater's firmware level** (task p1.36-103): `firmwareLevel`, a number or absent,
    // read for every type - which job the server says it for is its business, and what it is used
    // for is `nextCliPrefix`'s. Anything that is not a number - a word, a null, a server that has
    // never heard of the member - is read as absent, and so is a number outside a byte, because
    // `FIRMWARE_VER_LEVEL` is one.
    const JsonVariantConst level = j["firmwareLevel"];
    if (level.is<int>()) {
      const int value = level.as<int>();
      if (value >= 0 && value <= 255) {
        job.hasFirmwareLevel = true;
        job.firmwareLevel = static_cast<uint8_t>(value);
      }
    }

    // The payload, for the two types whose payload says something. Anything else - `{}` for
    // the reads, a record this firmware does not know - is read by nobody.
    JsonObjectConst payload = j["payload"];
    if (!payload.isNull() && std::strcmp(job.type, "config.read") == 0) {
      JsonArrayConst keys = payload["keys"];
      if (!keys.isNull()) {
        for (JsonVariantConst k : keys) {
          const char* text = k.as<const char*>();
          if (text == nullptr || text[0] == '\0') continue;
          if (job.configKeyCount >= kMaxConfigKeys) {
            say(err, errCap, "a config.read asks for more keys than this firmware can read in one job");
            return false;
          }
          copyText(text, job.configKeys[job.configKeyCount], sizeof job.configKeys[0]);
          job.configKeyCount++;
        }
        job.hasConfigKeys = job.configKeyCount > 0;
      }
      // **`facts`** (task p1.39-107): only a `false` is read. Whatever else the member holds, and
      // no member at all, is the read that asks `ver` and `board` after its keys - which is what
      // an agent that has never heard of the member does with it too, so the two cannot disagree
      // about anything but two exchanges.
      const JsonVariantConst facts = payload["facts"];
      job.configFacts = !(facts.is<bool>() && !facts.as<bool>());
    }
    if (!payload.isNull() && std::strcmp(job.type, "acl.set") == 0) {
      const char* key = payload["publicKey"].as<const char*>();
      JsonVariantConst level = payload["level"];
      if (key != nullptr && key[0] != '\0' && level.is<int>()) {
        job.hasAclSet = true;
        copyText(key, job.aclSetKey, sizeof job.aclSetKey);
        for (char* p = job.aclSetKey; *p != '\0'; p++) {
          if (*p >= 'A' && *p <= 'F') *p = static_cast<char>(*p - 'A' + 'a');
        }
        job.aclSetLevel = level.as<int>();
      }
    }

    // The writes' payloads (task 05). A plan this firmware cannot hold is refused inside the
    // plan, by name, and the job is reported `failed` at no transaction rather than the whole
    // claim being refused: the other job of the claim is not this one's business.
    job.apply.clear();
    if (std::strcmp(job.type, "config.apply") == 0) {
      JsonArrayConst commands = payload.isNull() ? JsonArrayConst() : payload["commands"].as<JsonArrayConst>();
      if (commands.isNull() || commands.size() == 0) {
        job.apply.refuse("config.apply carries no plan: nothing to send");
      } else {
        for (JsonObjectConst c : commands) {
          if (!job.apply.addCommand(c["key"].as<const char*>(), c["command"].as<const char*>())) break;
          JsonArrayConst lines = c["lines"];
          if (lines.isNull()) continue;
          bool ok = true;
          for (JsonObjectConst l : lines) {
            JsonVariantConst expect = l["expect"];
            const char* expectText = expect.is<const char*>() ? expect.as<const char*>() : nullptr;
            if (!job.apply.addLine(l["line"].as<const char*>(), expectText, l["escape"] | false)) {
              ok = false;
              break;
            }
          }
          if (!ok) break;
        }
      }
      if (!payload.isNull()) copyText(payload["planHash"].as<const char*>(), job.apply.planHash, sizeof job.apply.planHash);
    }
    if (!payload.isNull() && std::strcmp(job.type, "cli") == 0) {
      const char* command = payload["command"].as<const char*>();
      if (command != nullptr) {
        while (*command == ' ' || *command == '\t') command++;
        size_t n = std::strlen(command);
        while (n > 0 && (command[n - 1] == ' ' || command[n - 1] == '\t' || command[n - 1] == '\r' || command[n - 1] == '\n')) n--;
        if (n > 0) {
          job.hasCliCommand = true;
          job.cliCommandTooLong = n > kMaxCliCommandLen;
          std::snprintf(job.cliCommand, sizeof job.cliCommand, "%.*s",
                        static_cast<int>(n > kMaxCliCommandLen ? kMaxCliCommandLen : n), command);
        }
      }
    }
    if (!payload.isNull() && std::strcmp(job.type, "advert.request") == 0) {
      job.advertFlood = payload["flood"] | true;
    }
    if (!payload.isNull() && std::strcmp(job.type, "status") == 0) {
      // A payload that says nothing is an older server, and that still means "read the version":
      // tests/fixtures/contracts/StatusPayload.json is `{}` for exactly that reason.
      job.statusVersion = payload["version"] | true;
    }
    if (!payload.isNull() && std::strcmp(job.type, "route.flood") == 0) {
      // RouteFloodPayload.Scope (task p1.29-86): optional, and what is **not** done here is any
      // judgement of it. A name that is no region's - `*`, a private `$name`, a character the
      // firmware's name alphabet has not got - is kept exactly as it came and refused at the
      // mesh, where the only thing that knows what a region's key is lives: dropping it here
      // would turn "a scope this board cannot send in" into "no scope was named", and the flood
      // would go out in this board's own scope and be reported `ok`. An **empty** string is a
      // named scope too, and is kept as one: `""` is the member present and saying nothing,
      // which the mesh refuses like any other name it cannot send in. Only a payload with no
      // `scope` member at all is *absent*, and that one floods in this board's own scope.
      const char* scope = payload["scope"].as<const char*>();
      if (scope != nullptr) {
        job.hasFloodScope = true;
        copyText(scope, job.floodScope, sizeof job.floodScope);
      }
    }
    if (!payload.isNull() && std::strcmp(job.type, "password.set") == 0) {
      const char* field = payload["field"].as<const char*>();
      if (field != nullptr && std::strcmp(field, "adminPassword") == 0) job.passwordField = PasswordField::Admin;
      if (field != nullptr && std::strcmp(field, "guestPassword") == 0) job.passwordField = PasswordField::Guest;
    }

    JsonObjectConst path = j["path"];
    if (!path.isNull()) {
      JsonArrayConst hops = path["hops"];
      if (!hops.isNull()) {
        job.hasPath = true;
        for (JsonVariantConst hop : hops) {
          const char* text = hop.as<const char*>();
          if (text == nullptr || job.pathCount >= kMaxClaimPathHops) continue;
          copyText(text, job.pathHops[job.pathCount], sizeof job.pathHops[0]);
          job.pathCount++;
        }
      }
      // **`path.home`** (task p1.34-98): `PathInfo.Home`, the member of the very same record,
      // read exactly as `hops` is - the hops in the order travelled, at the width they came in,
      // and an empty list kept as the way home of no hops it is. The member is **last** of the
      // record (`hops`, `source`, `learnedAt`, `home`), which is where a C# record puts a
      // property declared after its positional parameters.
      JsonArrayConst home = path["home"];
      if (!home.isNull()) {
        job.hasPathHome = true;
        for (JsonVariantConst hop : home) {
          const char* text = hop.as<const char*>();
          if (text == nullptr || job.pathHomeCount >= kMaxClaimPathHops) continue;
          copyText(text, job.pathHomeHops[job.pathHomeCount], sizeof job.pathHomeHops[0]);
          job.pathHomeCount++;
        }
      }
    }

    copyText(j["idempotencyKey"], job.idempotencyKey, sizeof job.idempotencyKey);

    JsonArrayConst group = j["groupWith"];
    if (!group.isNull()) {
      for (JsonVariantConst other : group) {
        if (job.groupCount >= kMaxGroupWith) break;
        job.groupWith[job.groupCount++] = other.as<long long>();
      }
    }

    count++;
  }
  return true;
}

const char kFailedAtLogin[] = "login";
const char kFailedAtRequest[] = "request";

// The claim's one word and the result's two (task p1.33-97; the server's `JobLogins`).
const char kJobLoginNone[] = "none";
const char kJobLoginAfterSilence[] = "afterSilence";

size_t writeJobResult(const JobReport& r, char* out, size_t cap) {
  JsonWriter w(out, cap);
  char when[24];
  w.beginObject();
  w.key("clientId");
  w.string(r.clientId);
  w.key("outcome");
  w.string(outcomeName(r.outcome));
  w.key("startedAt");
  formatUtc(r.startedAt, when, sizeof when);
  w.string(when);
  w.key("finishedAt");
  formatUtc(r.finishedAt, when, sizeof when);
  w.string(when);
  if (r.hasPathUsed) {
    w.key("pathUsed");
    w.beginArray();
    for (int i = 0; i < r.pathCount; i++) {
      w.comma();
      w.string(r.pathUsed[i]);
    }
    w.endArray();
  }
  if (r.hasHops) {
    w.key("hops");
    w.integer(r.hops);
  }
  if (r.hasRttMs) {
    w.key("rttMs");
    w.integer(r.rttMs);
  }
  w.key("transactions");
  w.integer(r.transactions);
  if (r.data != nullptr && r.data[0] != '\0') {
    // **The data may live in `out` itself** (task p1.32-93): JobRunner::Scratch keeps it in the
    // tail of the same body, so that a V3 does not hold 8 192 bytes twice. `JsonWriter::raw`
    // copies one byte at a time from front to back, which reads the data unharmed as long as the
    // writer's own position is still behind it - and `kJobResultPrefixCap` is the bound that
    // keeps it behind. An envelope that ran past the data all the same would copy bytes it had
    // already written over, so the result is refused whole instead: a result that did not fit is
    // a case every caller already handles, and a result quietly made of its own first half is
    // not.
    if (r.data > out && r.data < out + cap && w.length() >= static_cast<size_t>(r.data - out)) return 0;
    w.key("data");
    w.raw(r.data);
  }
  if (r.log != nullptr) {
    // The **last** 4 000 characters, as the .NET runner bounds it: what a job did last is what
    // a reader of the job's page wants, and a job that went wrong says so at the end.
    w.key("log");
    const size_t n = std::strlen(r.log);
    w.string(n > kMaxJobLogChars ? r.log + (n - kMaxJobLogChars) : r.log, kMaxJobLogChars);
  }
  if (r.failedAt != nullptr) {
    w.key("failedAt");
    w.string(r.failedAt);
  }
  // Last but two, as `JobResultReport`'s own parameter order has it (meshmaster.dk's task
  // p4.30-180).
  if (r.loggedInAs != nullptr) {
    w.key("loggedInAs");
    w.string(r.loggedInAs);
  }
  // And the pair the login showed, last of all and **together or not at all** (meshmaster.dk's
  // task p4.37-210): one of them alone is a 400 on `repeaterClockS`, so the one flag writes both.
  if (r.hasClock) {
    w.key("repeaterClockS");
    w.integer(r.repeaterClockS);
    w.key("agentClockS");
    w.integer(r.agentClockS);
  }
  // **What the line that ends a region load came to**, last of all (task p1.33-96): `state`,
  // `tries`, and `regions` only where a load really was open. Absent is *no such line was sent*,
  // which is every job that sends no console line, every repeater nothing is suspected of, and
  // every apply whose own load ended at the first try.
  if (r.regionLoad.has) {
    w.key("regionLoad");
    w.beginObject();
    w.key("state");
    w.string(regionLoadStateName(r.regionLoad.state));
    w.key("tries");
    w.integer(r.regionLoad.tries);
    if (r.regionLoad.hasRegions) {
      w.key("regions");
      w.integer(r.regionLoad.regions);
    }
    w.endObject();
  }
  // **What this job did about logging in**, last of all (task p1.33-97): `none` - no login was
  // made - or `afterSilence`, the one blank login an unanswered first packet earns. Absent is
  // *it logged in as before*, which is almost every job.
  if (r.login != nullptr) {
    w.key("login");
    w.string(r.login);
  }
  // **The way back this job told, and where its hops came from** (task p1.34-99), last but one:
  // `pathUsed` above is the way out and this is the way home, in the order travelled and never
  // reversed. The two are written **together or not at all** - a `pathHome` with no
  // `pathHomeFrom` is a 400 - so the one flag writes both, and an empty array with the word is a
  // way back of no hops, which a repeater stores as *direct*. A report that set the flag and no
  // word writes **neither**, for the same reason: `agent/IMesh.h`'s `wayHomeName()` is where the
  // three words live and this file does not keep a fourth copy of one of them.
  if (r.hasPathHome && r.pathHomeFrom != nullptr) {
    w.key("pathHome");
    w.beginArray();
    for (int i = 0; i < r.pathHomeCount; i++) {
      w.comma();
      w.string(r.pathHome[i]);
    }
    w.endArray();
    w.key("pathHomeFrom");
    w.string(r.pathHomeFrom);
  }
  // **And what the first hop was heard doing with this job's own packets**, last of all (task
  // p1.34-99). Absent from a job that sent nothing through a hop and from every mesh that does
  // not listen for a relay, which is what `JobAir::has()` answers.
  if (r.air.has()) {
    w.key("air");
    w.beginObject();
    w.key("sent");
    w.integer(r.air.sent);
    w.key("relayHeard");
    w.integer(r.air.relayHeard);
    w.key("asked");
    w.integer(r.air.asked);
    w.key("answered");
    w.integer(r.air.answered);
    w.endObject();
  }
  // **And the level this job's own answered login carried**, last of all (task p1.37-104;
  // meshmaster.dk's task p4.66-301): one byte of the login reply, which the server keeps with the
  // pair and hands back in the claim of a job that makes no login, so that such a job's console
  // lines carry the prefix the repeater reflects. Absent from a job that made no login of its own,
  // from a login nobody answered, and from an answer that carried no level.
  if (r.hasFirmwareLevel) {
    w.key("firmwareLevel");
    w.integer(r.firmwareLevel);
  }
  w.endObject();
  return w.overflowed() ? 0 : w.length();
}

// ---------------------------------------------------------------------------------------------
// extend and progress (task p1.5-15)

namespace {

// The `{jobId, <when>}` answer both calls give: the id as a number, the time as the server
// writes it, kept as sent and as parsed.
bool parseJobStamp(const char* json, size_t len, const char* whenKey, long long& jobId, char* when, size_t whenCap,
                   uint32_t& whenUnix, char* err, size_t errCap) {
  JsonDocument doc;
  const DeserializationError e = deserializeJson(doc, json, len);
  if (e) {
    char msg[96];
    std::snprintf(msg, sizeof msg, "not JSON: %s", e.c_str());
    say(err, errCap, msg);
    return false;
  }
  JsonObjectConst root = doc.as<JsonObjectConst>();
  if (root.isNull()) {
    say(err, errCap, "not a JSON object");
    return false;
  }
  JsonVariantConst id = root["jobId"];
  if (id.isNull() || !id.is<long long>()) {
    say(err, errCap, "missing or not a number: jobId");
    return false;
  }
  const char* text = root[whenKey];
  uint32_t epoch = 0;
  if (text == nullptr || !parseUtc(text, epoch)) {
    char msg[64];
    std::snprintf(msg, sizeof msg, "missing or malformed: %s", whenKey);
    say(err, errCap, msg);
    return false;
  }
  jobId = id.as<long long>();
  std::snprintf(when, whenCap, "%s", text);
  whenUnix = epoch;
  return true;
}

}  // namespace

size_t writeExtendRequest(int seconds, char* out, size_t cap) {
  JsonWriter w(out, cap);
  w.beginObject();
  w.key("seconds");
  w.integer(seconds);
  w.endObject();
  return w.overflowed() ? 0 : w.length();
}

bool parseExtendReply(const char* json, size_t len, ExtendReply& out, char* err, size_t errCap) {
  ExtendReply r;
  if (!parseJobStamp(json, len, "leaseUntil", r.jobId, r.leaseUntil, sizeof r.leaseUntil, r.leaseUntilUnix, err,
                     errCap)) {
    return false;
  }
  out = r;
  return true;
}

size_t writeProgressReport(const char* dataJson, const char* note, char* out, size_t cap) {
  JsonWriter w(out, cap);
  w.beginObject();
  if (dataJson != nullptr) {
    w.key("data");
    w.raw(dataJson);
  }
  if (note != nullptr) {
    w.key("note");
    w.string(note);
  }
  w.endObject();
  return w.overflowed() ? 0 : w.length();
}

bool parseProgressReply(const char* json, size_t len, ProgressReply& out, char* err, size_t errCap) {
  ProgressReply r;
  if (!parseJobStamp(json, len, "recordedAt", r.jobId, r.recordedAt, sizeof r.recordedAt, r.recordedAtUnix, err,
                     errCap)) {
    return false;
  }
  out = r;
  return true;
}

}  // namespace mm
