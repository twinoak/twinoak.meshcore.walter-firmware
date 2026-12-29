#include <agent/Sessions.h>

#include <cstdio>
#include <cstring>

namespace mm {

namespace {

bool expired(uint32_t nowMs, uint32_t loggedInAtMs) {
  return static_cast<int32_t>(nowMs - loggedInAtMs) >= static_cast<int32_t>(SessionStore::kLifetimeMs);
}

}  // namespace

// ------------------------------------------- the way back, remembered (task p1.33-97)

bool WayBackTold::samePathAs(const uint8_t* bytes, uint8_t len, bool has) const {
  if (has != hasPath) return false;
  if (!has) return true;
  if (len != pathLen) return false;
  const size_t width = static_cast<size_t>(len & 63) * static_cast<size_t>((len >> 6) + 1);
  if (width == 0) return true;
  if (bytes == nullptr) return false;
  for (size_t i = 0; i < width && i < sizeof path; i++) {
    if (path[i] != bytes[i]) return false;
  }
  return true;
}

int WayBackStore::indexOf(const char* key) const {
  if (key == nullptr || key[0] == '\0') return -1;
  for (size_t i = 0; i < kMaxRemembered; i++) {
    if (used_[i] && std::strcmp(told_[i].key, key) == 0) return static_cast<int>(i);
  }
  return -1;
}

bool WayBackStore::holds(const char* key, const uint8_t* pathBytes, uint8_t pathLen, bool hasPath) const {
  const int i = indexOf(key);
  return i >= 0 && told_[static_cast<size_t>(i)].samePathAs(pathBytes, pathLen, hasPath);
}

void WayBackStore::heard(const char* key) {
  const int i = indexOf(key);
  if (i >= 0) told_[static_cast<size_t>(i)].silentJobs = 0;
}

void WayBackStore::nothingHeard(const char* key) {
  const int i = indexOf(key);
  if (i < 0) return;
  WayBackTold& row = told_[static_cast<size_t>(i)];
  if (row.silentJobs < kSilentJobsBeforeTelling) row.silentJobs++;
}

bool WayBackStore::owedAfterSilentJobs(const char* key) const {
  const int i = indexOf(key);
  return i >= 0 && told_[static_cast<size_t>(i)].silentJobs >= kSilentJobsBeforeTelling;
}

void WayBackStore::note(const char* key, const uint8_t* pathBytes, uint8_t pathLen, bool hasPath) {
  if (key == nullptr || key[0] == '\0') return;
  int i = indexOf(key);
  if (i < 0) {
    for (size_t k = 0; k < kMaxRemembered; k++) {
      if (!used_[k]) {
        i = static_cast<int>(k);
        break;
      }
    }
  }
  if (i < 0) {
    // Every row is taken: the oldest goes, which round-robin is - the rows are written in the
    // order the repeaters were told, so the one `next_` names is the one written longest ago.
    i = next_;
    next_ = static_cast<uint8_t>((next_ + 1) % kMaxRemembered);
  }
  WayBackTold& row = told_[static_cast<size_t>(i)];
  std::snprintf(row.key, sizeof row.key, "%s", key);
  // A fresh telling starts the count of silent jobs again (task p1.36-102): what it counts is
  // jobs since the repeater was last told, so the three that bought this packet are spent.
  row.silentJobs = 0;
  row.hasPath = hasPath;
  row.pathLen = hasPath ? pathLen : 0;
  std::memset(row.path, 0, sizeof row.path);
  if (hasPath && pathBytes != nullptr) {
    size_t width = static_cast<size_t>(pathLen & 63) * static_cast<size_t>((pathLen >> 6) + 1);
    if (width > sizeof row.path) width = sizeof row.path;
    std::memcpy(row.path, pathBytes, width);
  }
  used_[static_cast<size_t>(i)] = true;
}

void WayBackStore::forget(const char* key) {
  const int i = indexOf(key);
  if (i >= 0) used_[static_cast<size_t>(i)] = false;
}

void WayBackStore::clear() {
  for (size_t i = 0; i < kMaxRemembered; i++) used_[i] = false;
  next_ = 0;
}

size_t WayBackStore::count() const {
  size_t n = 0;
  for (size_t i = 0; i < kMaxRemembered; i++) {
    if (used_[i]) n++;
  }
  return n;
}

const WayBackTold* WayBackStore::slot(size_t i) const {
  if (i >= kMaxRemembered || !used_[i]) return nullptr;
  return &told_[i];
}

int SessionStore::indexOf(const char* key) const {
  if (key == nullptr) return -1;
  for (size_t i = 0; i < kMaxSessions; i++) {
    if (used_[i] && std::strcmp(sessions_[i].key, key) == 0) return static_cast<int>(i);
  }
  return -1;
}

const RepeaterSession* SessionStore::get(const char* key, CredentialClass wanted, uint32_t nowMs) {
  const int i = indexOf(key);
  if (i < 0) return nullptr;
  RepeaterSession& s = sessions_[i];
  if (expired(nowMs, s.loggedInAtMs)) {
    used_[i] = false;
    return nullptr;
  }
  if (!s.satisfies(wanted)) return nullptr;
  if (s.credentialClass != wanted && !s.isAdmin()) return nullptr;
  return &s;
}

const RepeaterSession* SessionStore::put(const char* key, CredentialClass credentialClass, uint8_t permissions,
                                         uint32_t nowMs, const uint8_t* pathBytes, uint8_t pathLen, bool hasPath,
                                         bool hasFirmwareLevel, uint8_t firmwareLevel) {
  if (key == nullptr || key[0] == '\0') return nullptr;
  int i = indexOf(key);
  if (i < 0) {
    for (size_t k = 0; k < kMaxSessions; k++) {
      if (!used_[k] || expired(nowMs, sessions_[k].loggedInAtMs)) {
        i = static_cast<int>(k);
        break;
      }
    }
  }
  if (i < 0) i = 0;  // every slot is live: the oldest thing to do is take the first
  RepeaterSession& s = sessions_[i];
  std::snprintf(s.key, sizeof s.key, "%s", key);
  // A session is never held above its level: when what was granted falls short of the class the
  // login was for, it is kept at guest, which any accepted login satisfies.
  s.permissions = permissions;
  s.credentialClass = (permissions & kPermRoleMask) >= roleNeededFor(credentialClass) ? credentialClass
                                                                                      : CredentialClass::Guest;
  s.loggedInAtMs = nowMs;
  // The path this session was opened along (task p1.21-71), which is what the repeater was told
  // the way back from.
  s.hasPath = hasPath;
  s.pathLen = hasPath ? pathLen : 0;
  std::memset(s.path, 0, sizeof s.path);
  if (hasPath && pathBytes != nullptr) {
    size_t width = static_cast<size_t>(pathLen & 63) * static_cast<size_t>((pathLen >> 6) + 1);
    if (width > sizeof s.path) width = sizeof s.path;
    std::memcpy(s.path, pathBytes, width);
  }
  // What this login's reply said of the firmware (task p1.38-105), and nothing of the session it
  // replaces: a legacy reply that names no level leaves none.
  s.hasFirmwareLevel = hasFirmwareLevel;
  s.firmwareLevel = hasFirmwareLevel ? firmwareLevel : 0;
  used_[i] = true;
  return &s;
}

void SessionStore::invalidate(const char* key) {
  const int i = indexOf(key);
  if (i >= 0) used_[i] = false;
}

void SessionStore::clear() {
  for (size_t i = 0; i < kMaxSessions; i++) used_[i] = false;
}

const RepeaterSession* SessionStore::slot(size_t i, uint32_t nowMs) const {
  if (i >= kMaxSessions || !used_[i] || expired(nowMs, sessions_[i].loggedInAtMs)) return nullptr;
  return &sessions_[i];
}

size_t SessionStore::live(uint32_t nowMs) const {
  size_t n = 0;
  for (size_t i = 0; i < kMaxSessions; i++) {
    if (used_[i] && !expired(nowMs, sessions_[i].loggedInAtMs)) n++;
  }
  return n;
}

}  // namespace mm
