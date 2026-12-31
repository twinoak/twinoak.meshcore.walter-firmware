// The modem library's receive parser, as a test drives it (task p26-01). Behind this header is
// the library's own source - `_getFreeBuffer` to `_parseRxData` of walter-modem's WalterModem.cpp,
// lifted at build time out of the file the firmware compiles (lift.py, library.cpp) - and this is
// the whole of what a test can do to it: hand it one read of the UART, and let the command task
// take what was queued for it.
//
// Nothing of the library's is named here, so the tests are compiled with this repository's own
// flags and the lifted code with the library's.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace modem_library {

// The largest read the library's receive task makes (`UART_BUF_SIZE`), the bytes one response
// buffer holds and the number of them in the pool, read out of the library by lift.py.
extern const std::size_t kLargestRead;
extern const std::size_t kBufferBytes;
extern const std::size_t kBuffers;

class Parser {
 public:
  // As after `begin()`: no buffer in hand, no payload expected, every buffer of the pool free,
  // no command out.
  static void reset();

  // The command the library has out (`_curCmd`), as the elements it was queued with - the parser
  // reads them for two answers that say no length of their own. None for "no command".
  static void commandOut(const std::vector<const char*>& elements);

  // One read of the UART handed to `_parseRxData`, as `_handleRxData` hands it. At most
  // kLargestRead bytes: the library drops a longer one whole, and so no test may make one.
  static void read(const char* bytes, std::size_t count);

  // The command task takes everything queued for it, in order: each buffer loses one leading and
  // one trailing CRLF by `_processModemRSP`'s own first statements and is appended to lines();
  // then it is free again.
  static void commandTaskRuns();

  // What the command task has been handed since reset(), one entry a buffer.
  static const std::vector<std::string>& lines();

  // How many times the parser said it had dropped something: no free buffer, or a full queue.
  static unsigned complaints();

  // Buffers of the pool not free, the one the parser is filling among them.
  static std::size_t buffersOut();
};

}  // namespace modem_library
