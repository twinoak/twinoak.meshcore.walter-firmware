// What the modem sends, and the ways its bytes can reach the library's parser (task p26-01).
//
// A `Wire` is a stream of bytes together with **what the command task has to be handed for it**:
// one entry a line or an answer, written down when the bytes are, by the test and not by a run of
// the parser. The sentence every case holds is then one comparison - for this way of cutting the
// stream into reads, the command task saw exactly those lines - and "does not depend on where the
// reads were cut" is that comparison over every way of cutting it.
//
// The ways are the receive task's own (walter-modem 1.5.0, `_handleRxData`): it reads one byte
// when the driver has nothing buffered, and otherwise what the driver has, at most UART_BUF_SIZE
// (128) a read. So a read can end anywhere, and where it ends on a board is decided by how the
// driver hands bytes over: in lumps of 120, by the two lengths that failed on the units
// (tasks/phase-26/README.md, *What was found*).
#pragma once

#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

#include "library.h"

namespace wire {

using modem_library::Parser;

// The two ways a GM02SP may end a payload: the record of 31 December does not say which.
enum class Ending { kEmptyLineThenOk, kOkAtOnce };
inline const Ending kBothEndings[] = {Ending::kEmptyLineThenOk, Ending::kOkAtOnce};
inline const char* named(Ending e) {
  return e == Ending::kEmptyLineThenOk ? "payload CRLF CRLF OK CRLF" : "payload CRLF OK CRLF";
}

// The lumps the board's driver hands bytes over in. Read off two lengths, not off the driver.
constexpr std::size_t kBoardLump = 120;

class Wire {
 public:
  // A line of its own, as the modem frames every one: CRLF, the text, CRLF. An event, an answer's
  // line, `OK`, `ERROR`.
  Wire& line(const std::string& text) {
    bytes_ += "\r\n" + text + "\r\n";
    lines_.push_back(text);
    return *this;
  }
  Wire& ok() { return line("OK"); }

  // The answer to AT+SQNSRECV: the header with the count, that many bytes of anything, and the
  // `OK` in one of the two ways. The command task is handed the header and the payload as one
  // buffer - it copies the payload out from behind the header's CRLF - and then the `OK`.
  Wire& receive(int socket, const std::string& payload, Ending ending) {
    const std::string header = "+SQNSRECV: " + std::to_string(socket) + "," + std::to_string(payload.size());
    bytes_ += "\r\n" + header + "\r\n" + payload + "\r\n";
    lines_.push_back(header + "\r\n" + payload);
    bytes_ += ending == Ending::kEmptyLineThenOk ? "\r\nOK\r\n" : "OK\r\n";
    lines_.push_back("OK");
    return *this;
  }

  // The prompt of a send (AT+SQNSSENDEXT, AT+SQNSNVW): CRLF, `> `, and no CRLF after it. The
  // modem then waits for the bytes, so nothing follows until the command task has written them.
  Wire& prompt() {
    bytes_ += "\r\n> ";
    lines_.push_back("> ");
    return later();
  }

  // Bytes with no line of their own to expect, for the cases that say what is *not* held.
  Wire& raw(const std::string& bytes) {
    bytes_ += bytes;
    return *this;
  }
  Wire& expect(const std::string& text) {
    lines_.push_back(text);
    return *this;
  }

  // What follows arrives later: everything before it has been read by then, so a read ends here
  // and the driver's lumps begin again with the next byte.
  Wire& later() {
    if (!bytes_.empty() && (gaps_.empty() || gaps_.back() != bytes_.size())) gaps_.push_back(bytes_.size());
    return *this;
  }

  // The command the library has out while these bytes arrive.
  Wire& during(const std::vector<const char*>& command) {
    command_ = command;
    return *this;
  }

  const std::string& bytes() const { return bytes_; }
  const std::vector<std::string>& lines() const { return lines_; }
  const std::vector<std::size_t>& gaps() const { return gaps_; }
  const std::vector<const char*>& command() const { return command_; }
  std::size_t size() const { return bytes_.size(); }

 private:
  std::string bytes_;
  std::vector<std::string> lines_;
  std::vector<std::size_t> gaps_;
  std::vector<const char*> command_ = {"AT"};
};

// How far the command task is behind the receive task: it takes its queue after every read, or
// after every third. The library's pool is eight buffers and neither may run it dry.
enum class CommandTask { kAfterEveryRead = 1, kAfterEveryThirdRead = 3 };
using Paces = std::vector<CommandTask>;
inline const Paces kBothPaces = {CommandTask::kAfterEveryRead, CommandTask::kAfterEveryThirdRead};
// For a wire with more lines in three reads than the pool has buffers: a command task that far
// behind runs the pool dry, which is the pool's size and no matter of where a read was cut.
inline const Paces kAtOnce = {CommandTask::kAfterEveryRead};

// Where reads end, as positions in the stream. A gap of the wire is always one of them, and no
// read is longer than the library's largest; run() adds both.
using Cuts = std::vector<std::size_t>;

inline Cuts noCut() { return {}; }
inline Cuts oneCutAt(std::size_t position) { return {position}; }

// The board's rhythm: one byte, then the rest of the lump the driver had, from the first byte of
// everything that arrives after a silence. Reads end at lump * k and at lump * k + 1.
inline Cuts boardRhythm(const Wire& w, std::size_t lump = kBoardLump) {
  Cuts cuts;
  std::vector<std::size_t> starts = {0};
  starts.insert(starts.end(), w.gaps().begin(), w.gaps().end());
  for (std::size_t s = 0; s < starts.size(); ++s) {
    const std::size_t end = s + 1 < starts.size() ? starts[s + 1] : w.size();
    for (std::size_t at = starts[s]; at < end; at += lump) {
      cuts.push_back(at);
      cuts.push_back(at + 1);
    }
  }
  return cuts;
}

// Reads of 1 to the largest read's bytes, by a generator the caller seeded.
inline Cuts cutsBy(std::mt19937& generator, std::size_t size) {
  Cuts cuts;
  for (std::size_t at = 0; at < size;) {
    at += 1 + generator() % modem_library::kLargestRead;
    cuts.push_back(at);
  }
  return cuts;
}

struct Seen {
  std::vector<std::string> lines;
  unsigned complaints = 0;  // a buffer the parser said it dropped
  std::size_t reads = 0;
};

// The wire through the library's parser, cut there.
inline Seen run(const Wire& w, const Cuts& cuts, CommandTask pace = CommandTask::kAfterEveryRead) {
  std::vector<bool> ends(w.size() + 1, false);
  for (std::size_t c : cuts) {
    if (c < w.size()) ends[c] = true;
  }
  for (std::size_t g : w.gaps()) ends[g] = true;
  ends[w.size()] = true;

  Parser::reset();
  Parser::commandOut(w.command());
  Seen seen;
  std::size_t from = 0;
  for (std::size_t at = 1; at <= w.size(); ++at) {
    if (!ends[at] && at - from < modem_library::kLargestRead) continue;
    Parser::read(w.bytes().data() + from, at - from);
    from = at;
    ++seen.reads;
    if (seen.reads % static_cast<std::size_t>(pace) == 0) Parser::commandTaskRuns();
  }
  Parser::commandTaskRuns();
  seen.lines = Parser::lines();
  seen.complaints = Parser::complaints();
  return seen;
}

inline std::string shown(const std::string& text, std::size_t most = 48) {
  std::string out;
  for (std::size_t i = 0; i < text.size() && out.size() < most; ++i) {
    const char c = text[i];
    if (c == '\r') {
      out += "\\r";
    } else if (c == '\n') {
      out += "\\n";
    } else if (c < 0x20 || c > 0x7e) {
      out += "?";
    } else {
      out += c;
    }
  }
  if (text.size() > most) out += "... (" + std::to_string(text.size()) + " bytes)";
  return out;
}

inline bool held(const Wire& w, const Seen& seen) {
  if (seen.complaints != 0) return false;
  return seen.lines == w.lines();
}

// What the command task was handed where it should have been handed the wire's lines: the first
// line that differs, with the lines either side of it. Empty when the wire was held.
inline std::string difference(const Wire& w, const Seen& seen) {
  if (held(w, seen)) return "";
  std::string out;
  if (seen.complaints != 0) out += "the parser dropped a buffer " + std::to_string(seen.complaints) + " time(s); ";
  const std::vector<std::string>& want = w.lines();
  std::size_t at = 0;
  while (at < want.size() && at < seen.lines.size() && want[at] == seen.lines[at]) ++at;
  out += "line " + std::to_string(at + 1) + " of " + std::to_string(want.size()) + " should be [";
  out += at < want.size() ? shown(want[at]) : std::string("nothing more");
  out += "] and the command task was handed";
  if (at >= seen.lines.size()) out += " nothing more";
  for (std::size_t i = at; i < seen.lines.size() && i < at + 3; ++i) out += " [" + shown(seen.lines[i]) + "]";
  return out;
}

// The tally of one case: how many ways of cutting were tried, how many were not held, and the
// first of those in words. One check at the end of a case reads it - a doctest macro for every
// cut would be most of the suite's time.
struct Tally {
  std::size_t tried = 0;
  std::size_t lost = 0;
  std::string first;

  void count(const Wire& w, const Cuts& cuts, CommandTask pace, const std::string& how) {
    ++tried;
    const Seen seen = run(w, cuts, pace);
    if (held(w, seen)) return;
    ++lost;
    if (first.empty()) first = how + ": " + difference(w, seen);
  }

  std::string said() const {
    return std::to_string(lost) + " of " + std::to_string(tried) + " ways of cutting were not held; the first, " + first;
  }
};

inline std::string cutAt(std::size_t position, const Wire& w) {
  const std::size_t from = position > 6 ? position - 6 : 0;
  return "a read ending after byte " + std::to_string(position) + " (after '" +
         shown(w.bytes().substr(from, position - from)) + "')";
}

inline std::string named(CommandTask pace) {
  return pace == CommandTask::kAfterEveryRead ? "" : ", the command task three reads behind";
}

// One forced cut at every position of the wire, the largest reads otherwise, at both paces.
inline void everySingleCut(const Wire& w, Tally& tally, const Paces& paces = kBothPaces) {
  for (CommandTask pace : paces) {
    for (std::size_t position = 1; position < w.size(); ++position) {
      tally.count(w, oneCutAt(position), pace, cutAt(position, w) + named(pace));
    }
  }
}

// An HTTP/1.1 answer of exactly `total` bytes in the shape meshmaster.dk's have: the head, one
// chunk of JSON, the last chunk. What a receive's payload is on a unit, CRLFs and all.
inline std::string httpAnswer(std::size_t total) {
  const std::string head =
      "HTTP/1.1 200 OK\r\nContent-Type: application/json; charset=utf-8\r\n"
      "Date: Thu, 31 Dec 2026 10:25:54 GMT\r\nServer: Microsoft-IIS/10.0\r\n"
      "Connection: close\r\nTransfer-Encoding: chunked\r\n\r\n";
  const std::string tail = "\r\n0\r\n\r\n";
  const std::size_t json = total - head.size() - tail.size() - 5;  // "xxx\r\n", the chunk's size
  static const char kHex[] = "0123456789abcdef";
  std::string size = {kHex[(json >> 8) & 15], kHex[(json >> 4) & 15], kHex[json & 15], '\r', '\n'};
  std::string body(json, 'j');
  body.front() = '{';
  body.back() = '}';
  return head + size + body + tail;
}

// `count` bytes of a payload that is nothing in particular: letters, with a CRLF now and then.
inline std::string payloadOf(std::size_t count) {
  std::string out(count, 'p');
  for (std::size_t i = 61; i + 1 < count; i += 97) {
    out[i] = '\r';
    out[i + 1] = '\n';
  }
  return out;
}

}  // namespace wire
