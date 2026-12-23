// A claimed job as the server writes one (task p1.5-17).
//
// `tests/fixtures/contracts/ClaimedJob.json` is the shape, member for member, and this builder
// writes it: a test names the id, the type, the class, the lease, the payload and the credential,
// and `FakeUplink::queue` hands the result to `mm::parseClaimResponse` - the firmware's own
// parser - so nothing here is a second reading of the envelope.
//
// The one thing a test must change from the fixture is the repeater's **public key**: the
// fixture's is `a1b2`, four hex characters, which is all the server's own round-trip test needed
// and which `AgentMesh::beginJob` (and `FakeMesh`'s reading of it) refuses, because a key that is
// not 64 hex characters is not an identity to address. So the keys below are whole ones.

#pragma once

#include <cstdio>
#include <string>
#include <vector>

#include <agent/Iso8601.h>

namespace fake {

// The repeater this mesh has, the exit node's own key, and a third key for an `acl.set` on
// somebody else's entry. Whole keys, lowercase, as a claim carries them.
inline const std::string& repeaterKey() {
  static const std::string key = "7f8e9dacbbcad9e8" + std::string(48, '3');
  return key;
}
inline const std::string& selfKey() {
  static const std::string key = "c3d4e5f607182900" + std::string(48, '7');
  return key;
}
inline const std::string& strangerKey() {
  static const std::string key = "beef0011223344aa" + std::string(48, '9');
  return key;
}

inline std::string iso(uint32_t epoch) {
  char out[24];
  mm::formatUtc(epoch, out, sizeof out);
  return out;
}

class Job {
 public:
  Job(long long id, std::string type) : id_(id), type_(std::move(type)) {}

  Job& forRepeater(long long id, std::string label, std::string key) {
    repeaterId_ = id;
    label_ = std::move(label);
    key_ = std::move(key);
    return *this;
  }
  Job& atClass(std::string credentialClass) {
    class_ = std::move(credentialClass);
    return *this;
  }
  Job& leasedUntil(uint32_t epoch) {
    lease_ = epoch;
    return *this;
  }
  Job& withTimeouts(int perHopMs, int loginMs) {
    perHopMs_ = perHopMs;
    loginMs_ = loginMs;
    return *this;
  }
  Job& withPayload(std::string json) {
    payload_ = std::move(json);
    return *this;
  }
  Job& withAdminPassword(std::string password) {
    adminPassword_ = std::move(password);
    hasAdmin_ = true;
    return *this;
  }
  Job& withGuestPassword(std::string password) {
    guestPassword_ = std::move(password);
    hasGuest_ = true;
    return *this;
  }
  Job& withNewPassword(std::string password) {
    newPassword_ = std::move(password);
    hasNew_ = true;
    return *this;
  }
  Job& withAclLevel(int level) {
    aclLevel_ = level;
    hasAcl_ = true;
    return *this;
  }
  Job& withCandidate(std::string which) {
    candidate_ = std::move(which);
    return *this;
  }
  // The path reachability knows: the hop hashes as hex, in order.
  Job& alongPath(std::vector<std::string> hops) {
    hops_ = std::move(hops);
    hasPath_ = true;
    return *this;
  }
  // A direct neighbour: a known path of zero hops, which is not the same as no path at all.
  Job& asDirectNeighbour() {
    hops_.clear();
    hasPath_ = true;
    return *this;
  }
  Job& withNoPath() {
    hops_.clear();
    hasPath_ = false;
    return *this;
  }
  // **`path.home`: the way back the claim names** (task p1.34-98), beside `hops`, which is the
  // way out. The hops in the order travelled homewards, and **not** to be reversed. An empty list
  // is a way home of no hops at all, which is why this takes a vector and a switch of its own.
  Job& withWayHome(std::vector<std::string> hops) {
    home_ = std::move(hops);
    hasHome_ = true;
    return *this;
  }
  Job& groupedWith(long long other) {
    group_.push_back(other);
    return *this;
  }
  Job& idempotency(std::string key) {
    idempotency_ = std::move(key);
    return *this;
  }
  // **The server saying a region load may be open on this repeater** (task p1.33-96): `true` or
  // absent on the wire, never `false`, which is why this is a switch and not a setter.
  Job& closingTheRegionLoad() {
    closeRegionLoad_ = true;
    return *this;
  }
  // **The server saying this job logs in to nobody** (task p1.33-97): `login: none`, whose one
  // value is the only one the claim carries - so this is a switch and not a setter, as the region
  // load's is.
  Job& loggingInToNobody() {
    loginNone_ = true;
    return *this;
  }
  // **The repeater's firmware level, as the claim says it** (task p1.36-103): `firmwareLevel`,
  // a number or absent, which the server writes beside `login: none` and nowhere else. A setter
  // and not a switch, because the value is what decides whether a line carries a prefix.
  Job& sayingFirmwareLevel(int level) {
    firmwareLevel_ = level;
    hasFirmwareLevel_ = true;
    return *this;
  }
  // A word the claim may carry that this firmware does not know, for the rule that anything but
  // `none` is read as absent.
  Job& withLoginWord(std::string word) {
    loginWord_ = std::move(word);
    return *this;
  }

  std::string json() const {
    std::string out = "{";
    out += "\"id\":" + std::to_string(id_);
    out += ",\"type\":\"" + type_ + "\"";
    out += ",\"repeater\":{\"id\":" + std::to_string(repeaterId_) + ",\"label\":\"" + label_ +
           "\",\"publicKey\":\"" + key_ + "\"}";
    out += ",\"credentialClass\":\"" + class_ + "\"";
    out += ",\"leaseUntil\":\"" + iso(lease_) + "\"";
    out += ",\"timeouts\":{\"perHopMs\":" + std::to_string(perHopMs_) + ",\"loginMs\":" +
           std::to_string(loginMs_) + "}";
    out += ",\"payload\":" + payload_;
    const bool credential = hasAdmin_ || hasGuest_ || hasNew_ || hasAcl_ || !candidate_.empty();
    if (credential) {
      out += ",\"credential\":{";
      bool first = true;
      if (hasGuest_) {
        out += std::string(first ? "" : ",") + "\"guestPassword\":\"" + guestPassword_ + "\"";
        first = false;
      }
      if (hasAdmin_) {
        out += std::string(first ? "" : ",") + "\"adminPassword\":\"" + adminPassword_ + "\"";
        first = false;
      }
      if (hasAcl_) {
        out += std::string(first ? "" : ",") + "\"acl\":" + std::to_string(aclLevel_);
        first = false;
      }
      if (hasNew_) {
        out += std::string(first ? "" : ",") + "\"newPassword\":\"" + newPassword_ + "\"";
        first = false;
      }
      if (!candidate_.empty()) {
        out += std::string(first ? "" : ",") + "\"candidate\":\"" + candidate_ + "\"";
      }
      out += "}";
    }
    if (hasPath_) {
      out += ",\"path\":{\"hops\":[";
      for (size_t i = 0; i < hops_.size(); i++) {
        if (i > 0) out += ",";
        out += "\"" + hops_[i] + "\"";
      }
      out += "],\"source\":\"advert\",\"learnedAt\":\"" + iso(lease_ - 120);
      // Last of the record, as `PathInfo` has it: a C# record puts a property declared after its
      // positional parameters after them all (task p1.34-98).
      if (hasHome_) {
        out += "\",\"home\":[";
        for (size_t i = 0; i < home_.size(); i++) {
          if (i > 0) out += ",";
          out += "\"" + home_[i] + "\"";
        }
        out += "]}";
      } else {
        out += "\"}";
      }
    }
    out += ",\"idempotencyKey\":\"" + idempotency_ + "\"";
    if (!group_.empty()) {
      out += ",\"groupWith\":[";
      for (size_t i = 0; i < group_.size(); i++) {
        if (i > 0) out += ",";
        out += std::to_string(group_[i]);
      }
      out += "]";
    }
    // Last, as `ClaimedJobCloseRegionLoad.json` has it.
    if (closeRegionLoad_) out += ",\"closeRegionLoad\":true";
    // And `login` after it, as `ClaimedJobLoginNone.json` has it (task p1.33-97).
    if (loginNone_) {
      out += ",\"login\":\"none\"";
    } else if (!loginWord_.empty()) {
      out += ",\"login\":\"" + loginWord_ + "\"";
    }
    // And the firmware level after it, as `ClaimedJobFirmwareLevel.json` has it (task p1.36-103).
    if (hasFirmwareLevel_) out += ",\"firmwareLevel\":" + std::to_string(firmwareLevel_);
    out += "}";
    return out;
  }

  operator std::string() const { return json(); }

 private:
  long long id_;
  std::string type_;
  long long repeaterId_ = 17;
  std::string label_ = "Grenaa Chimney #1";
  std::string key_ = repeaterKey();
  std::string class_ = "none";
  uint32_t lease_ = 0;
  int perHopMs_ = 4000;
  int loginMs_ = 8000;
  std::string payload_ = "{}";
  std::vector<std::string> home_;
  bool hasHome_ = false;
  std::string adminPassword_;
  std::string guestPassword_;
  std::string newPassword_;
  std::string candidate_;
  int aclLevel_ = 0;
  bool hasAdmin_ = false;
  bool hasGuest_ = false;
  bool hasNew_ = false;
  bool hasAcl_ = false;
  bool hasPath_ = true;
  std::vector<std::string> hops_ = {"a1", "7f"};
  std::vector<long long> group_;
  std::string idempotency_ = "schedule:17:job:2026-09-18T10:00Z";
  bool closeRegionLoad_ = false;
  bool loginNone_ = false;
  std::string loginWord_;
  int firmwareLevel_ = 0;
  bool hasFirmwareLevel_ = false;
};

}  // namespace fake
