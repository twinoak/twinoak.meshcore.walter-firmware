#include <agent/ConfigReply.h>

#include <agent/Json.h>

#include <cstdio>
#include <cstring>

#include <agent/Iso8601.h>

namespace mm {

namespace {

void say(char* err, size_t cap, const char* text) {
  if (err == nullptr || cap == 0) return;
  std::snprintf(err, cap, "%s", text);
}

bool takeInt(JsonObjectConst obj, const char* name, int& out, char* err, size_t cap) {
  JsonVariantConst v = obj[name];
  if (v.isNull() || !v.is<int>()) {
    char msg[96];
    std::snprintf(msg, sizeof msg, "missing or not a whole number: %s", name);
    say(err, cap, msg);
    return false;
  }
  out = v.as<int>();
  return true;
}

bool takeBudget(JsonObjectConst obj, AgentBudget& out, char* err, size_t cap) {
  JsonObjectConst b = obj["budget"];
  if (b.isNull()) {
    say(err, cap, "missing: budget");
    return false;
  }
  return takeInt(b, "maxTransactionsPerMinute", out.maxTransactionsPerMinute, err, cap) &&
         takeInt(b, "minGapSeconds", out.minGapSeconds, err, cap);
}

// `epoch` and not `unix`: GCC predefines `unix` as 1 in every `gnu++` dialect on a Linux host, so
// a consumer compiling this file as `gnu++17` got fifteen errors here (the first consumer did -
// twinoak.meshcore.walter-firmware, its p4-01). tools/check-library-host.py greps the library for
// every such name now, and compiles it in both dialects, so the next one fails here.
bool takeTime(JsonObjectConst obj, char* text, size_t textCap, uint32_t& epoch, char* err, size_t cap) {
  const char* s = obj["serverTime"];
  if (s == nullptr) {
    say(err, cap, "missing: serverTime");
    return false;
  }
  std::snprintf(text, textCap, "%s", s);
  if (!parseUtc(s, epoch)) {
    say(err, cap, "serverTime is not a UTC timestamp");
    return false;
  }
  return true;
}

bool takeString(JsonObjectConst obj, const char* name, char* out, size_t outCap, char* err, size_t cap) {
  const char* s = obj[name];
  if (s == nullptr) {
    char msg[96];
    std::snprintf(msg, sizeof msg, "missing: %s", name);
    say(err, cap, msg);
    return false;
  }
  std::snprintf(out, outCap, "%s", s);
  return true;
}

bool parseDocument(const char* json, size_t len, JsonDocument& doc, char* err, size_t cap) {
  const DeserializationError e = deserializeJson(doc, json, len);
  if (e) {
    char msg[96];
    std::snprintf(msg, sizeof msg, "not JSON: %s", e.c_str());
    say(err, cap, msg);
    return false;
  }
  if (!doc.is<JsonObjectConst>()) {
    say(err, cap, "not a JSON object");
    return false;
  }
  return true;
}

// One name or value of an ask into the store's text block, NUL-terminated, and its offset.
// False when it does not fit, which makes the whole ask `truncated`.
bool keepText(SettingsAskKeys& store, const char* text, size_t bound, uint16_t& at) {
  size_t len = std::strlen(text);
  if (len > bound) len = bound;  // the server's own bound; a longer one is not stored
  if (store.textLen + len + 1 > SettingsAskKeys::kTextCap) return false;
  at = store.textLen;
  std::memcpy(&store.text[store.textLen], text, len);
  store.text[store.textLen + len] = '\0';
  store.textLen = static_cast<uint16_t>(store.textLen + len + 1);
  return true;
}

}  // namespace

void SettingsAskKeys::wipe() {
  // A write that is not optimised away: the values of an ask are a secret's as far as this
  // library knows, and `memset` on a buffer nothing reads again is what a compiler may drop.
  volatile char* at = text;
  for (size_t i = 0; i < kTextCap; i++) at[i] = '\0';
  count = 0;
  textLen = 0;
}

bool parseHeartbeatReply(const char* json, size_t len, HeartbeatReply& out, char* err, size_t errCap) {
  JsonDocument doc;
  if (!parseDocument(json, len, doc, err, errCap)) return false;
  JsonObjectConst obj = doc.as<JsonObjectConst>();

  HeartbeatReply r;
  // The one field of the reply the caller fills: where an ask's keys are to be copied. It is
  // carried across the assignment at the end of this function, because the store is the caller's
  // and this parser only writes into it.
  r.settingsStore = out.settingsStore;
  if (!takeTime(obj, r.serverTime, sizeof r.serverTime, r.serverTimeUnix, err, errCap)) return false;
  if (!takeBudget(obj, r.budget, err, errCap)) return false;
  if (!takeInt(obj, "pollIntervalS", r.pollIntervalS, err, errCap)) return false;
  JsonVariantConst jw = obj["jobsWaiting"];
  if (jw.isNull() || !jw.is<bool>()) {
    say(err, errCap, "missing or not a boolean: jobsWaiting");
    return false;
  }
  r.jobsWaiting = jw.as<bool>();
  // The ask, when there is one (task p1.15-61). Every member is required inside the object, and
  // an object that is missing one is **dropped with the reply still taken**: the header says why.
  JsonObjectConst u = obj["update"];
  if (!u.isNull()) {
    UpdateAsk ask;
    JsonVariantConst id = u["id"];
    JsonVariantConst releaseId = u["releaseId"];
    JsonVariantConst size = u["size"];
    const char* product = u["product"];
    const char* version = u["version"];
    const char* base = u["base"];
    const char* sha = u["expectedSha256"];
    if (!id.is<long long>() || !releaseId.is<long long>() || !size.is<long long>() || product == nullptr ||
        version == nullptr || base == nullptr || sha == nullptr) {
      r.updateRefused = true;
    } else {
      ask.id = id.as<long long>();
      ask.releaseId = releaseId.as<long long>();
      const long long bytes = size.as<long long>();
      ask.size = bytes > 0 ? static_cast<uint32_t>(bytes) : 0;
      std::snprintf(ask.product, sizeof ask.product, "%s", product);
      std::snprintf(ask.version, sizeof ask.version, "%s", version);
      std::snprintf(ask.base, sizeof ask.base, "%s", base);
      std::snprintf(ask.expectedSha256, sizeof ask.expectedSha256, "%s", sha);
      r.hasUpdate = true;
      r.update = ask;
    }
  }
  // The settings, last (task p1.25-77; meshmaster.dk's task p4.52-271): *post me a report*, an
  // ask, or both. As with the update above, an object that is not of the shape is **dropped with
  // the reply still taken** - a member the server is free not to send must never be a heartbeat
  // that failed - and the member comes again in the next reply.
  JsonObjectConst s = obj["settings"];
  if (!s.isNull()) {
    JsonVariantConst wantsReport = s["report"];
    JsonObjectConst a = s["ask"];
    if (!wantsReport.is<bool>()) {
      r.settingsRefused = true;
    } else {
      SettingsReply reply;
      reply.report = wantsReport.as<bool>();
      if (a.isNull()) {
        r.hasSettings = true;
        r.settings = reply;
      } else if (r.settingsStore == nullptr) {
        // Nowhere to put the keys: a caller that gave the loop no store takes no ask, and the
        // member goes with it rather than arriving half read.
        r.settingsRefused = true;
      } else {
        JsonVariantConst id = a["id"];
        JsonArrayConst set = a["set"];
        if (!id.is<long long>() || set.isNull()) {
          r.settingsRefused = true;
        } else {
          SettingsAskKeys& store = *r.settingsStore;
          store.wipe();
          bool shape = true;
          bool fits = true;
          for (JsonObjectConst one : set) {
            const char* key = one["key"];
            if (key == nullptr) {
              shape = false;
              break;
            }
            if (store.count >= SettingsAskKeys::kMaxKeys) {
              fits = false;
              break;
            }
            uint16_t keyAt = 0;
            if (!keepText(store, key, kMaxSettingKeyLen, keyAt)) {
              fits = false;
              break;
            }
            // An absent `value` is *unset it*: this serializer leaves a null member out, so
            // absent is how a null reaches this end, and it is a key of the ask like any other.
            uint16_t valueAt = SettingsAskKeys::kNoValue;
            JsonVariantConst value = one["value"];
            if (!value.isNull()) {
              const char* text = value.as<const char*>();
              if (text == nullptr) {
                shape = false;
                break;
              }
              if (!keepText(store, text, kMaxSettingValueLen, valueAt)) {
                fits = false;
                break;
              }
            }
            store.keyAt[store.count] = keyAt;
            store.valueAt[store.count] = valueAt;
            store.count++;
          }
          if (!shape) {
            store.wipe();
            r.settingsRefused = true;
          } else {
            reply.hasAsk = true;
            reply.ask.id = id.as<long long>();
            reply.ask.keys = &store;
            reply.ask.count = store.count;
            reply.ask.truncated = !fits;
            r.hasSettings = true;
            r.settings = reply;
          }
        }
      }
    }
  }
  // The console, last of all (task p1.31-88; meshmaster.dk's task p4.63-291): one ask, or nothing.
  // As with the two above, an object that is not of the shape is **dropped with the reply still
  // taken** - a member the server is free not to send must never be a heartbeat that failed - and
  // the ask comes again in the next reply.
  //
  // What *of the shape* means here is the whole of this end's reading: an `id`, and a command that
  // is one line of text, not empty, within the bound and with no control character in it. A board
  // matches it against its own list and nothing cleverer, and a line nobody could have offered is
  // refused there - but a command that could not even be logged or printed is refused here, before
  // it reaches a provider at all.
  //
  // Since task p1.31-89 the member carries a second thing, `follow`, which is a **state**: true
  // in every reply while a person is following this board's log. It is read whether an ask is
  // there or not, and a member whose `ask` is not of the shape takes the follow down with it -
  // such a member says nothing at all, and the loop then leaves a follow exactly as it was
  // rather than ending it on a member it could not read.
  JsonObjectConst c = obj["console"];
  if (!c.isNull()) {
    ConsoleReply reply;
    bool ofTheShape = true;
    JsonVariantConst follow = c["follow"];
    if (!follow.isNull()) {
      if (follow.is<bool>()) {
        reply.follow = follow.as<bool>();
      } else {
        ofTheShape = false;
      }
    }
    JsonObjectConst a = c["ask"];
    // The member with no ask in it is what every reply of a follow carries, and what a server
    // that has nothing to ask sends: taken, and `hasAsk` false.
    if (ofTheShape && !a.isNull()) {
      JsonVariantConst id = a["id"];
      const char* command = a["command"];
      if (!id.is<long long>() || command == nullptr) {
        ofTheShape = false;
      } else {
        const size_t len = std::strlen(command);
        bool printable = len > 0 && len <= kMaxConsoleCommandLen;
        for (size_t i = 0; printable && i < len; i++) {
          if (static_cast<unsigned char>(command[i]) < 0x20 || static_cast<unsigned char>(command[i]) == 0x7F) {
            printable = false;
          }
        }
        if (!printable) {
          ofTheShape = false;
        } else {
          reply.hasAsk = true;
          reply.ask.id = id.as<long long>();
          std::snprintf(reply.ask.command, sizeof reply.ask.command, "%s", command);
        }
      }
    }
    if (ofTheShape) {
      r.hasConsole = true;
      r.console = reply;
    } else {
      r.consoleRefused = true;
    }
  }
  out = r;
  return true;
}

bool parseObservationsReply(const char* json, size_t len, ObservationsReply& out, char* err, size_t errCap) {
  JsonDocument doc;
  if (!parseDocument(json, len, doc, err, errCap)) return false;
  JsonObjectConst obj = doc.as<JsonObjectConst>();

  ObservationsReply r;
  if (!takeInt(obj, "accepted", r.accepted, err, errCap)) return false;
  JsonVariantConst dup = obj["duplicate"];
  if (dup.isNull() || !dup.is<bool>()) {
    say(err, errCap, "missing or not a boolean: duplicate");
    return false;
  }
  r.duplicate = dup.as<bool>();
  out = r;
  return true;
}

bool parseAgentConfig(const char* json, size_t len, AgentConfig& out, char* err, size_t errCap) {
  JsonDocument doc;
  if (!parseDocument(json, len, doc, err, errCap)) return false;
  JsonObjectConst obj = doc.as<JsonObjectConst>();

  AgentConfig c;
  JsonVariantConst id = obj["agentId"];
  if (id.isNull() || !id.is<long long>()) {
    say(err, errCap, "missing or not a whole number: agentId");
    return false;
  }
  c.agentId = id.as<long long>();
  if (!takeString(obj, "label", c.label, sizeof c.label, err, errCap)) return false;
  if (!takeString(obj, "transport", c.transport, sizeof c.transport, err, errCap)) return false;
  if (!takeBudget(obj, c.budget, err, errCap)) return false;
  if (!takeInt(obj, "pollIntervalS", c.pollIntervalS, err, errCap)) return false;
  if (!takeTime(obj, c.serverTime, sizeof c.serverTime, c.serverTimeUnix, err, errCap)) return false;
  out = c;
  return true;
}

}  // namespace mm
