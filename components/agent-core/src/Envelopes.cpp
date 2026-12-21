#include <agent/Envelopes.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <agent/Iso8601.h>
#include <agent/JsonWriter.h>

namespace mm {

namespace {

// Degrees x 1e6 as a decimal: the six places an advert can carry, with trailing zeros dropped,
// and no decimal point at all when there are none - which is what .NET writes for 56.0.
void formatE6(int32_t value, char* out, size_t cap) {
  const bool negative = value < 0;
  const uint32_t magnitude = negative ? static_cast<uint32_t>(-static_cast<int64_t>(value)) : static_cast<uint32_t>(value);
  const uint32_t whole = magnitude / 1000000u;
  uint32_t fraction = magnitude % 1000000u;
  char digits[8] = {0};
  std::snprintf(digits, sizeof digits, "%06lu", static_cast<unsigned long>(fraction));
  size_t n = std::strlen(digits);
  while (n > 0 && digits[n - 1] == '0') digits[--n] = '\0';
  if (n == 0) {
    std::snprintf(out, cap, "%s%lu", negative ? "-" : "", static_cast<unsigned long>(whole));
  } else {
    std::snprintf(out, cap, "%s%lu.%s", negative ? "-" : "", static_cast<unsigned long>(whole), digits);
  }
}

void writeTime(JsonWriter& w, uint32_t epoch) {
  char when[24];
  formatUtc(epoch, when, sizeof when);
  w.string(when);
}

}  // namespace

size_t validUtf8PrefixLength(const char* text, size_t max) {
  if (text == nullptr) return 0;
  const unsigned char* p = reinterpret_cast<const unsigned char*>(text);
  size_t i = 0;
  while (i < max && p[i] != '\0') {
    const unsigned char c = p[i];
    size_t width = 0;
    uint32_t code = 0;
    if (c < 0x20) break;          // a control character is not something to carry across
    if (c < 0x80) { width = 1; code = c; }
    else if ((c & 0xE0) == 0xC0) { width = 2; code = c & 0x1Fu; }
    else if ((c & 0xF0) == 0xE0) { width = 3; code = c & 0x0Fu; }
    else if ((c & 0xF8) == 0xF0) { width = 4; code = c & 0x07u; }
    else break;                   // a continuation byte or 0xF8..0xFF: not a start
    if (i + width > max) break;
    bool ok = true;
    for (size_t k = 1; k < width; k++) {
      const unsigned char cc = p[i + k];
      if ((cc & 0xC0) != 0x80) { ok = false; break; }
      code = (code << 6) | (cc & 0x3Fu);
    }
    if (!ok) break;
    // Overlong encodings, the surrogate range and anything past U+10FFFF are not UTF-8.
    if (width == 2 && code < 0x80) break;
    if (width == 3 && code < 0x800) break;
    if (width == 4 && code < 0x10000) break;
    if (code >= 0xD800 && code <= 0xDFFF) break;
    if (code > 0x10FFFF) break;
    i += width;
  }
  return i;
}

size_t writeHeartbeat(const Heartbeat& hb, char* out, size_t cap) {
  JsonWriter w(out, cap);
  w.beginObject();
  w.key("agentVersion");
  w.string(hb.agentVersion == nullptr ? "" : hb.agentVersion);
  w.key("transport");
  w.string(hb.transport == nullptr ? "" : hb.transport);
  w.key("at");
  writeTime(w, hb.at);
  if (hb.companionPublicKey != nullptr) {
    w.key("companionPublicKey");
    w.string(hb.companionPublicKey);
  }
  if (hb.companionFirmware != nullptr) {
    w.key("companionFirmware");
    w.string(hb.companionFirmware);
  }
  if (hb.hasRadio) {
    w.key("radio");
    w.beginObject();
    w.key("freqMHz");
    w.number(hb.radio.freqMHz);
    w.key("bwKHz");
    w.number(hb.radio.bwKHz);
    w.key("sf");
    w.integer(hb.radio.sf);
    w.key("cr");
    w.integer(hb.radio.cr);
    w.endObject();
  }
  if (hb.hasJobTypes) {
    w.key("jobTypes");
    w.beginArray();
    for (int i = 0; i < hb.jobTypeCount; i++) {
      w.comma();
      w.string(hb.jobTypes[i]);
    }
    w.endArray();
  }
  if (hb.hasBudget) {
    w.key("budget");
    w.beginObject();
    w.key("maxTransactionsPerMinute");
    w.integer(hb.budget.maxTransactionsPerMinute);
    w.key("minGapSeconds");
    w.integer(hb.budget.minGapSeconds);
    w.endObject();
  }
  w.key("companionConnected");
  w.boolean(hb.companionConnected);
  w.key("queueDepth");
  w.integer(hb.queueDepth);
  if (hb.errors != nullptr && hb.errorCount > 0) {
    w.key("errors");
    w.beginObject();
    for (int i = 0; i < hb.errorCount; i++) {
      w.key(hb.errors[i].name);
      w.integer(hb.errors[i].value);
    }
    w.endObject();
  }
  if (hb.board != nullptr) {
    w.key("board");
    w.string(hb.board);
  }
  // The two of an agent that paces itself, last, in the record's own order and only when set:
  // the Heltec sets neither and these bytes are not written (EXIT-NODES §6).
  if (hb.hasNextCheckInS) {
    w.key("nextCheckInS");
    w.integer(hb.nextCheckInS);
  }
  if (hb.hasMaxTransactionsThisWake) {
    w.key("maxTransactionsThisWake");
    w.integer(hb.maxTransactionsThisWake);
  }
  // The observer, last, and only for a consumer that gave the loop a provider (D-46): a node
  // with the observer off writes nothing here, which is what every exit node sends until its
  // owner turns one on. `published` and `dropped` are the record's non-nullable longs and are
  // written whatever they are; everything else optional is left out when it is absent.
  if (hb.observer != nullptr) {
    const HeartbeatObserver& o = *hb.observer;
    w.key("observer");
    w.beginObject();
    if (o.iata != nullptr) {
      w.key("iata");
      w.string(o.iata);
    }
    if (o.hasSlots) {
      w.key("slots");
      w.beginArray();
      for (int i = 0; i < o.slotCount; i++) {
        const HeartbeatObserverSlot& s = o.slots[i];
        w.comma();
        w.beginObject();
        w.key("slot");
        w.integer(s.slot);
        if (s.preset != nullptr) {
          w.key("preset");
          w.string(s.preset);
        }
        if (s.host != nullptr) {
          w.key("host");
          w.string(s.host);
        }
        w.key("state");
        w.string(s.state == nullptr ? "" : s.state);
        if (s.since != 0) {
          w.key("since");
          writeTime(w, s.since);
        }
        w.key("published");
        w.integer(s.published);
        w.key("dropped");
        w.integer(s.dropped);
        if (s.lastError != nullptr) {
          w.key("lastError");
          w.string(s.lastError);
        }
        w.endObject();
      }
      w.endArray();
    }
    w.endObject();
  }
  // The flood scope, after the observer and in the record's order (D-47): nothing at all for an
  // exit node that says nothing about scope. `scope` is left out when it is null, which on the
  // wire is *the companion's own*; the bool and the three counts are the record's non-nullable
  // members and are written whatever they are.
  if (hb.flood != nullptr) {
    const HeartbeatFlood& f = *hb.flood;
    w.key("flood");
    w.beginObject();
    if (f.scope != nullptr) {
      w.key("scope");
      w.string(f.scope);
    }
    w.key("unscopedRetry");
    w.boolean(f.unscopedRetry);
    w.key("answeredScoped");
    w.integer(f.answeredScoped);
    w.key("answeredUnscoped");
    w.integer(f.answeredUnscoped);
    w.key("unanswered");
    w.integer(f.unanswered);
    w.endObject();
  }
  // The update, last (task p1.15-61): nothing at all for a consumer that gave the loop no
  // provider, and then the heartbeat is byte for byte what it was. `table` is always written -
  // it is the record's non-nullable string - and the ask's two are written only while there is
  // an ask, which is what the server reads as *an update is in hand here*.
  if (hb.update != nullptr) {
    const HeartbeatUpdate& u = *hb.update;
    w.key("update");
    w.beginObject();
    w.key("table");
    w.string(u.table == nullptr ? "" : u.table);
    if (u.hasAsk) {
      w.key("id");
      w.integer(u.id);
      w.key("step");
      w.string(u.step == nullptr ? "" : u.step);
    }
    w.endObject();
  }
  // The settings, last (task p1.25-77): nothing at all for a consumer that gave the loop no
  // settings provider, and then the heartbeat is byte for byte what it was. `revision` is always
  // written - it is the record's non-nullable string - and `id` only while an ask is in hand,
  // which is all the server hears about one before the result.
  if (hb.settings != nullptr) {
    const HeartbeatSettings& s = *hb.settings;
    w.key("settings");
    w.beginObject();
    w.key("revision");
    w.string(s.revision == nullptr ? "" : s.revision);
    if (s.hasAsk) {
      w.key("id");
      w.integer(s.id);
    }
    w.endObject();
  }
  // The console, last of all (task p1.31-88): nothing at all for a consumer that gave the loop no
  // console provider, and then the heartbeat is byte for byte what it was. `commands` is always
  // written - it is the record's non-nullable list - so a provider with nothing to offer carries
  // an empty array and not an absent member, which is what an empty `jobTypes` is too.
  if (hb.console != nullptr) {
    const HeartbeatConsole& c = *hb.console;
    w.key("console");
    w.beginObject();
    w.key("commands");
    w.beginArray();
    for (int i = 0; i < c.commandCount && c.commands != nullptr; i++) {
      w.comma();
      w.string(c.commands[i] == nullptr ? "" : c.commands[i]);
    }
    w.endArray();
    // And whether this build can have its log followed (task p1.31-89): written only when it
    // can, because the contract's `log` is absent from any other board and a `false` would be
    // a byte every board that cannot sends for ever.
    if (c.log) {
      w.key("log");
      w.boolean(true);
    }
    w.endObject();
  }
  // **A job on the access list**, last of all (task p1.33-97): `true` or nothing at all, never
  // `false` - one shape on the wire, and a heartbeat that says nothing is every heartbeat before
  // this member existed. The server writes `login: none` in a claim to an exit node that says it
  // and to no other.
  if (hb.accessList) {
    w.key("accessList");
    w.boolean(true);
  }
  w.endObject();
  return w.overflowed() ? 0 : w.length();
}

size_t writeSettingsReport(const SettingsReport& report, char* out, size_t cap) {
  JsonWriter w(out, cap);
  w.beginObject();
  w.key("revision");
  w.string(report.revision == nullptr ? "" : report.revision);
  // Every key the consumer lets the server see, in its own order, and always written: the
  // record's list is not nullable, so a consumer with nothing to report carries an empty array
  // and not an absent member. Each key is written before the next is asked for, which is what
  // lets a provider hand back pointers into one buffer of its own.
  w.key("keys");
  w.beginArray();
  const int count = report.keys != nullptr ? report.keys->count() : 0;
  for (int i = 0; i < count; i++) {
    SettingDescription d;
    if (!report.keys->at(i, d)) break;
    w.comma();
    w.beginObject();
    w.key("key");
    w.string(d.key == nullptr ? "" : d.key);
    w.key("kind");
    w.string(d.kind == nullptr ? "" : d.kind);
    // Every member from here is optional and a null is left out entirely, as every null of these
    // records is. Which of them a kind carries is the contract's business and not this writer's:
    // a `secret` whose provider sets no `value` writes none, and one that sets a value writes it
    // and is refused by the server for it.
    if (d.value != nullptr) {
      w.key("value");
      w.string(d.value);
    }
    if (d.hasSet) {
      w.key("set");
      w.boolean(d.set);
    }
    if (d.fallback != nullptr) {
      w.key("fallback");
      w.string(d.fallback);
    }
    if (d.help != nullptr) {
      w.key("help");
      w.string(d.help);
    }
    if (d.hasMin) {
      w.key("min");
      w.number(d.min);
    }
    if (d.hasMax) {
      w.key("max");
      w.number(d.max);
    }
    if (d.hasMinLength) {
      w.key("minLength");
      w.integer(d.minLength);
    }
    if (d.hasMaxLength) {
      w.key("maxLength");
      w.integer(d.maxLength);
    }
    if (d.choices != nullptr && d.choiceCount > 0) {
      w.key("choices");
      w.beginArray();
      for (int c = 0; c < d.choiceCount; c++) {
        w.comma();
        w.string(d.choices[c] == nullptr ? "" : d.choices[c]);
      }
      w.endArray();
    }
    w.endObject();
  }
  w.endArray();
  w.endObject();
  return w.overflowed() ? 0 : w.length();
}

size_t writeSettingsResult(const SettingsResult& result, char* out, size_t cap) {
  JsonWriter w(out, cap);
  w.beginObject();
  w.key("outcome");
  w.string(result.outcome == nullptr ? "" : result.outcome);
  // A real `applied` carries the revision and neither the key nor the reason, and a real
  // `refused` carries those two and no revision - but which is which is the consumer's to say:
  // this writer leaves out whatever is null, as every null of these records is left out.
  if (result.revision != nullptr) {
    w.key("revision");
    w.string(result.revision);
  }
  if (result.key != nullptr) {
    w.key("key");
    w.string(result.key);
  }
  if (result.reason != nullptr) {
    w.key("reason");
    w.string(result.reason);
  }
  w.endObject();
  return w.overflowed() ? 0 : w.length();
}

size_t writeConsoleResult(const ConsoleResult& result, char* out, size_t cap) {
  JsonWriter w(out, cap);
  w.beginObject();
  w.key("at");
  writeTime(w, result.at);
  // The output as the port would have printed it, through the one escaping rule this writer has:
  // console output is lines, so `\r` and `\n` are the bytes that are escaped most, and anything a
  // report could carry that is not well-formed UTF-8 becomes U+FFFD here rather than reaching a
  // document System.Text.Json would refuse. Written by length, because output is not a C string.
  w.key("output");
  w.string(result.output, result.outputLen);
  w.key("cut");
  w.boolean(result.cut);
  w.endObject();
  return w.overflowed() ? 0 : w.length();
}

size_t writeConsoleLog(const ConsoleLog& log, char* out, size_t cap) {
  JsonWriter w(out, cap);
  w.beginObject();
  w.key("at");
  writeTime(w, log.at);
  // The three numbers of the contract, every one of them written: a page reads a restart off
  // `run`, puts the lines in order by `first` and draws the gap `lost` names.
  w.key("run");
  w.integer(static_cast<long long>(log.run));
  w.key("first");
  w.integer(static_cast<long long>(log.first));
  w.key("lost");
  w.integer(static_cast<long long>(log.lost));
  // The lines as the port printed them, through the one escaping rule this writer has - a log
  // line ends in CR LF, so `\r` and `\n` are the bytes it escapes most - and written by
  // length, because a log is lines and not a C string.
  w.key("text");
  w.string(log.text, log.textLen);
  w.endObject();
  return w.overflowed() ? 0 : w.length();
}

size_t writeUpdateResult(const UpdateResult& result, char* out, size_t cap) {
  JsonWriter w(out, cap);
  w.beginObject();
  w.key("outcome");
  w.string(result.outcome == nullptr ? "" : result.outcome);
  w.key("fromVersion");
  w.string(result.fromVersion == nullptr ? "" : result.fromVersion);
  w.key("toVersion");
  w.string(result.toVersion == nullptr ? "" : result.toVersion);
  // A refusal, and the number of the check that refused it, are the two members only a refusal
  // has: a null is left out entirely, as every null of these records is.
  if (result.refusal != nullptr) {
    w.key("refusal");
    w.string(result.refusal);
  }
  if (result.hasCheck) {
    w.key("check");
    w.integer(result.check);
  }
  // The journal, oldest first, and always written: the record's list is not nullable, so a result
  // with nothing to say carries an empty array and not an absent member.
  w.key("journal");
  w.beginArray();
  const int count = result.journal != nullptr ? result.journal->count() : 0;
  for (int i = 0; i < count; i++) {
    uint32_t when = 0;
    const char* step = nullptr;
    const char* note = nullptr;
    if (!result.journal->at(i, when, step, note)) break;
    w.comma();
    w.beginObject();
    w.key("at");
    writeTime(w, when);
    w.key("step");
    w.string(step == nullptr ? "" : step);
    if (note != nullptr && note[0] != '\0') {
      w.key("note");
      w.string(note);
    }
    w.endObject();
  }
  w.endArray();
  w.endObject();
  return w.overflowed() ? 0 : w.length();
}

size_t writeObservationBatch(const char* clientId, const ObservationItem* items, int count, char* out, size_t cap) {
  JsonWriter w(out, cap);
  w.beginObject();
  w.key("clientId");
  w.string(clientId == nullptr ? "" : clientId);
  w.key("items");
  w.beginArray();
  for (int i = 0; i < count; i++) {
    const ObservationItem& it = items[i];
    w.comma();
    w.beginObject();
    w.key("at");
    writeTime(w, it.at);
    w.key("kind");
    w.string(it.kind);
    w.key("publicKey");
    w.string(it.publicKey);
    if (it.hasPath) {
      w.key("path");
      w.beginArray();
      for (int h = 0; h < it.pathCount; h++) {
        w.comma();
        w.string(it.path[h]);
      }
      w.endArray();
    }
    if (it.hasHops) {
      w.key("hops");
      w.integer(it.hops);
    }
    if (it.hasSnr) {
      w.key("snr");
      w.number(it.snr);
    }
    if (it.hasRssi) {
      w.key("rssi");
      w.number(it.rssi);
    }
    if (it.hasFields) {
      const ObservationFields& f = it.fields;
      w.key("fields");
      w.beginObject();
      if (f.name != nullptr) {
        w.key("name");
        w.string(f.name);
      }
      if (f.hasPosition) {
        char buf[24];
        w.key("lat");
        formatE6(f.latE6, buf, sizeof buf);
        w.raw(buf);
        w.key("lon");
        formatE6(f.lonE6, buf, sizeof buf);
        w.raw(buf);
      }
      if (f.role != nullptr) {
        w.key("role");
        w.string(f.role);
      }
      if (f.hasFlags) {
        w.key("flags");
        w.integer(f.flags);
      }
      w.endObject();
    }
    w.endObject();
  }
  w.endArray();
  w.endObject();
  return w.overflowed() ? 0 : w.length();
}

}  // namespace mm
