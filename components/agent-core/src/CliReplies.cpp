#include <agent/CliReplies.h>

#include <cstddef>
#include <cstring>

namespace mm {

namespace {

bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

char fold(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

// The prefixes MeshMaster.Contracts' CliReplies.HardErrorPrefixes holds, in its order.
const char* const kHardErrorPrefixes[] = {"error", "err", "(err", "??:", "unknown config", "unknown command"};

// The two commands whose reply `CommonCLI::handleRegionCmd` writes with
// `RegionMap::exportTo(reply, 160)`, which is the whole of the repeater's reply window: a prefix
// takes three bytes off the front of that window and a full map would then write past
// `onPeerDataRecv`'s `temp[166]`. `region` is the bare listing and `region def` is the one-line
// form of it; `region default`, `region home`, `region save` and the rest answer a sentence.
bool fillsTheReplyWindow(const char* command) {
  if (std::strcmp(command, "region") == 0) return true;
  return std::strncmp(command, "region def", 10) == 0 && (command[10] == '\0' || command[10] == ' ');
}

char hexDigit(uint8_t nibble) { return static_cast<char>(nibble < 10 ? '0' + nibble : 'a' + (nibble - 10)); }

// The line is exactly this word, with nothing after it.
bool isTheWord(const char* line, const char* word) { return std::strcmp(line, word) == 0; }

// The line is this word and an argument after one space. `after` receives what follows the space.
bool wordWithArgument(const char* line, const char* word, const char** after = nullptr) {
  const size_t n = std::strlen(word);
  if (std::strncmp(line, word, n) != 0 || line[n] != ' ') return false;
  if (after != nullptr) *after = line + n + 1;
  return true;
}

// `setperm <key> <level>`: whether the key is this board's own and the level is exactly 0. The key
// is case-folded, as `cliSilenceIsTheAnswer` folds it, and is the whole of the first word.
bool takesOurOwnKeyOff(const char* line, const char* ownKeyHex) {
  if (ownKeyHex == nullptr || ownKeyHex[0] == '\0') return false;
  const char* key = nullptr;
  if (!wordWithArgument(line, "setperm", &key)) return false;
  size_t i = 0;
  for (; ownKeyHex[i] != '\0'; i++) {
    if (fold(key[i]) != fold(ownKeyHex[i])) return false;
  }
  if (key[i] != ' ') return false;
  const char* level = key + i + 1;
  while (*level == ' ') level++;
  return level[0] == '0' && level[1] == '\0';
}

}  // namespace

bool cliReplyIsConfirmed(const char* reply, const char* expect) {
  if (reply == nullptr) return false;
  if (expect == nullptr) expect = "OK";
  while (isSpace(*reply)) reply++;
  return std::strncmp(reply, expect, std::strlen(expect)) == 0;
}

bool cliReplyIsHardError(const char* reply) {
  if (reply == nullptr) return false;
  while (isSpace(*reply)) reply++;
  for (const char* prefix : kHardErrorPrefixes) {
    size_t i = 0;
    while (prefix[i] != '\0' && reply[i] != '\0' && fold(reply[i]) == prefix[i]) i++;
    if (prefix[i] == '\0') return true;
  }
  return false;
}

void cliPrefixFor(uint8_t n, char* out, size_t cap) {
  if (out == nullptr || cap <= kCliPrefixLen) {
    if (out != nullptr && cap > 0) out[0] = '\0';
    return;
  }
  out[0] = hexDigit(static_cast<uint8_t>(n >> 4));
  out[1] = hexDigit(static_cast<uint8_t>(n & 0x0F));
  out[2] = '|';
  out[3] = '\0';
}

bool cliLineTakesPrefix(const char* command) {
  if (command == nullptr) return false;
  // handleCommand's own condition, on the line as it would go out: `strlen(command) > 4` with
  // the prefix already on it, which is two characters of command or more.
  if (std::strlen(command) + kCliPrefixLen <= 4) return false;
  return !fillsTheReplyWindow(command);
}

bool cliSilenceIsTheAnswer(const char* command, const char* ownKeyHex) {
  if (command == nullptr) return false;
  const char* line = command;
  while (*line == ' ') line++;  // handleCommand skips the indent before it reads anything
  // `reboot` is memcmp(command, "reboot", 6) there, so anything that begins with it reboots.
  if (std::strncmp(line, "reboot", 6) == 0) return true;
  // `region load` and nothing else of the region commands: `region save` answers OK, `region` and
  // `region default` answer a listing, and `region put` answers OK.
  if (std::strcmp(line, "region load") == 0) return true;
  if (ownKeyHex == nullptr || ownKeyHex[0] == '\0') return false;
  if (std::strncmp(line, "setperm ", 8) != 0) return false;
  const char* key = line + 8;
  size_t i = 0;
  for (; ownKeyHex[i] != '\0'; i++) {
    const char a = fold(key[i]);
    const char b = fold(ownKeyHex[i]);
    if (a != b) return false;
  }
  // The key is the whole of the first word: `setperm <key> <level>`.
  return key[i] == ' ' || key[i] == '\0';
}

bool cliLineMayBeRepeated(const char* command, const char* ownKeyHex) {
  if (command == nullptr) return false;
  const char* line = command;
  while (*line == ' ') line++;  // handleCommand skips the indent before it reads anything
  // The reads, each of them a branch of `handleCommand` that writes a reply and touches nothing.
  if (isTheWord(line, "ver") || isTheWord(line, "clock") || isTheWord(line, "neighbors") ||
      isTheWord(line, "board")) {
    return true;
  }
  if (isTheWord(line, "get") || wordWithArgument(line, "get")) return true;
  // The region forms that only read: the whole map, one region, and the bare `home` and `default`.
  if (isTheWord(line, "region") || wordWithArgument(line, "region get") || isTheWord(line, "region home") ||
      isTheWord(line, "region default")) {
    return true;
  }
  // The two adverts: a second one is the advert that was asked for, which the contract prices at
  // one more advert and lets be repeated for it.
  if (isTheWord(line, "advert") || isTheWord(line, "advert.zerohop")) return true;
  // `time <secs>`: the clock ends where one send left it, whatever the second send is answered.
  if (wordWithArgument(line, "time")) return true;
  // `set <key> <value>`, except the one line that is this repeater's identity and no preference.
  const char* key = nullptr;
  if (wordWithArgument(line, "set", &key)) {
    return !(isTheWord(key, "prv.key") || wordWithArgument(key, "prv.key"));
  }
  return takesOurOwnKeyOff(line, ownKeyHex);
}

bool cliLineWritesAValue(const char* command) {
  if (command == nullptr) return false;
  const char* line = command;
  while (*line == ' ') line++;  // as the table above reads a line
  return wordWithArgument(line, "set") || wordWithArgument(line, "time") || wordWithArgument(line, "setperm");
}

const char* cliReplyBehindPrefix(const char* reply, const char* prefix) {
  if (reply == nullptr) return nullptr;
  if (prefix == nullptr || prefix[0] == '\0') return reply;
  if (std::strncmp(reply, prefix, kCliPrefixLen) != 0) return nullptr;
  return reply + kCliPrefixLen;
}

}  // namespace mm
