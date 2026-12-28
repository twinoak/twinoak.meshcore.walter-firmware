#include <agent/LoginSequence.h>

#include <cstdio>
#include <cstring>

#include <agent/CliReplies.h>
#include <agent/ReplyCodec.h>

namespace mm {

namespace {

void note(char* out, size_t cap, const char* text) {
  if (out == nullptr || cap == 0) return;
  std::snprintf(out, cap, "%s", text);
}

void noteCut(char* out, size_t cap, const char* which) {
  if (out == nullptr || cap == 0) return;
  std::snprintf(out, cap, "the %s password is longer than %u bytes; the first %u are sent, as a companion sends them",
                which, static_cast<unsigned>(kMaxPasswordLen), static_cast<unsigned>(kMaxPasswordLen));
}

}  // namespace

const char* loginMaterialFor(const ClaimedJob& job, bool answeredLocally, char* out, size_t cap) {
  if (out != nullptr && cap > 0) out[0] = '\0';
  if (answeredLocally) {
    // The local door answers this login itself, at admin, and never looks at what it carried
    // (IMesh::answersLocally, task p1.10-41): the empty material at **every** class, so a job for
    // a unit's own repeater needs no stored password, and a password the claim did carry is not
    // sent to a door that would ignore it. Asked before the class, which is the whole fix: at
    // `admin` the answer below is `nullptr` and the caller refuses the job without sending
    // anything.
    if (out != nullptr && cap > 0) {
      std::snprintf(out, cap, "answered by the board, no password needed: the empty material at class %s",
                    credentialClassName(job.credentialClass));
    }
    return "";
  }
  switch (job.credentialClass) {
    case CredentialClass::Admin:
      if (!job.credential.hasAdminPassword) {
        // **The blank login at admin** (task p1.33-97): a pair the repeater's access list already
        // holds at admin needs no password, because `handleLoginReq`'s first branch answers a
        // blank password out of the access list alone and at the entry's own level - so the login
        // the server leaves this job is the blank one, answered at admin and raising nothing
        // (meshmaster.dk's task p4.64-296, its `AccessListJobs.NoPassword`). It is the day's
        // login: the one a day this server keeps for the repeater's clock and the level the entry
        // is actually at. Answered below admin it is `unauthorized` with the tier, which is the
        // evidence that the grant is gone or demoted.
        if (blankLoginAtAdmin(job)) {
          note(out, cap,
               "no admin password in the claim and the access list grants this key admin: the blank login, which a "
               "repeater answers at the level of the entry it holds (task p1.33-97)");
          return "";
        }
        note(out, cap, "the claim carried no admin material; nothing to log in with");
        return nullptr;
      }
      if (job.credential.adminPasswordCut) noteCut(out, cap, "admin");
      return job.credential.adminPassword;
    case CredentialClass::Guest:
      if (!job.credential.hasGuestPassword) {
        note(out, cap,
             "no guest password in the claim: the blank login, which a repeater with no guest password answers at "
             "guest");
        return "";
      }
      if (job.credential.guestPasswordCut) noteCut(out, cap, "guest");
      return job.credential.guestPassword;
    default:
      // Empty material at class none or acl is not missing material either: it is the ACL login,
      // which offers the repeater our own key and nothing else.
      return "";
  }
}

bool blankLoginAtAdmin(const ClaimedJob& job) {
  return job.credentialClass == CredentialClass::Admin && !job.credential.hasAdminPassword && job.hasAclLevel &&
         job.aclLevel >= static_cast<int>(kPermAdmin);
}

bool probesBetweenTries(const char* credentialCandidate, const char* material) {
  return credentialCandidate != nullptr && std::strcmp(credentialCandidate, "new") == 0 && material != nullptr &&
         material[0] != '\0';
}

LoginVerdict loginSequence(LoginExchange& exchange, bool probes) {
  LoginVerdict verdict;
  bool reachable = false;
  // **Three tries, the number every packet of a job has** (task p1.38-105; `kMaxTries`). It was
  // two until then, where a job that logs in to nobody had three of its own packet - and on a path
  // that answers one exchange in three a login lost twice was the end of the job.
  for (int attempt = 1; attempt <= kMaxTries; attempt++) {
    switch (exchange.login(attempt)) {
      case LoginTry::Ok:
        verdict.outcome = Outcome::Ok;
        return verdict;
      case LoginTry::Refused:
        verdict.outcome = Outcome::Unauthorized;
        return verdict;
      case LoginTry::Failed:
        verdict.outcome = Outcome::Failed;
        return verdict;
      case LoginTry::Timeout:
        verdict.outcome = Outcome::Timeout;
        return verdict;
      case LoginTry::NoReply:
        break;  // once more
    }
    if (probes && attempt == 1) {
      // The blank login, between the first silence and the second try: answered at any level,
      // the repeater is listening, and the tries after it are judged in that light. A login reply
      // or silence, and nothing in between (task p1.10-47). **Once**, after the first silence and
      // not after the second (task p1.38-105): what it asks has been answered or it has not, and
      // a second probe would be a packet sent to be surer.
      uint8_t role = 0;
      switch (exchange.probe(role)) {
        case ProbeAnswer::Answered:
          reachable = true;
          verdict.probeAnsweredRole = static_cast<uint8_t>(role & kPermRoleMask);
          break;
        case ProbeAnswer::NoReply:
          break;
      }
    }
  }
  if (reachable) {
    verdict.silentAfterReachable = true;
    verdict.outcome = Outcome::Unauthorized;
    char line[240];
    std::snprintf(line, sizeof line,
                  "the repeater answered a blank login at %s and then said nothing to the new candidate: on stock "
                  "firmware that silence is a refusal of the password (task p4.7-95); the server will try the old "
                  "candidate next",
                  probeAnsweredAs(verdict));
    exchange.log(line);
    return verdict;
  }
  // Three tries and then `unreachable` - the .NET agent reports the same after its two: on stock
  // firmware a refused key is silence, and silence is all a board can see.
  verdict.outcome = Outcome::Unreachable;
  return verdict;
}

const char* probeAnsweredAs(const LoginVerdict& verdict) { return permissionName(verdict.probeAnsweredRole); }

}  // namespace mm
