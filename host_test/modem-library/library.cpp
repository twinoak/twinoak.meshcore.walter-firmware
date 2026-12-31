// The one translation unit that holds the library's lines (task p26-01): the file lift.py makes
// out of walter-modem's WalterModem.cpp - four numbers, library_stand_in.h, eight functions and
// two statements, none of them edited - and behind it the few lines that are this repository's,
// which give a test its hands on them (library.h).
//
// Compiled with the sanitizers of every host test and **without** this repository's warning
// flags: the lines above the marker are the library's, which builds with -Wno-error on the board.
#include "parser_lifted.inc"

// ---- everything below is ours -------------------------------------------------------------------

#include "library.h"

#include <string>
#include <vector>

namespace {

std::vector<WalterModemBuffer*> g_queued;
std::vector<std::string> g_lines;
unsigned g_complaints = 0;
WalterModemCmd g_command;
std::vector<std::string> g_elements;

}  // namespace

void stand_in_complaint() { ++g_complaints; }

// The library sends with a time-out of 0 into a queue of WALTER_MODEM_TASK_QUEUE_MAX_ITEMS; here
// the queue takes whatever it is given, and a test that lets the command task lag is bounded by
// the pool of buffers long before a queue would be.
int xQueueSend(int, const walter_modem_cmd_queue_t* item, int) {
  g_queued.push_back(item->rsp);
  return pdTRUE;
}

namespace modem_library {

const std::size_t kLargestRead = UART_BUF_SIZE;
const std::size_t kBufferBytes = WALTER_MODEM_RSP_BUF_SIZE;
const std::size_t kBuffers = WALTER_MODEM_BUFFER_POOL_SIZE;

void Parser::reset() {
  WalterModem::_receivingPayload = false;
  WalterModem::_receivedPayloadSize = 0;
  WalterModem::_hardwareReset = false;
  WalterModem::_parserData = {};
  WalterModem::_curCmd = NULL;
  for (WalterModemBuffer& buffer : WalterModem::_bufferPool) {
    buffer.free = true;
    buffer.size = 0;
    std::memset(buffer.data, 0, sizeof buffer.data);
  }
  g_queued.clear();
  g_lines.clear();
  g_complaints = 0;
}

void Parser::commandOut(const std::vector<const char*>& elements) {
  if (elements.empty()) {
    WalterModem::_curCmd = NULL;
    return;
  }
  g_elements.assign(elements.begin(), elements.end());
  g_command = WalterModemCmd{};
  for (std::size_t i = 0; i < g_elements.size() && i < WALTER_MODEM_COMMAND_MAX_ELEMS; ++i) {
    g_command.atCmd[i] = g_elements[i].c_str();
  }
  WalterModem::_curCmd = &g_command;
}

void Parser::read(const char* bytes, std::size_t count) {
  // The receive task's own buffer: the parser takes a `char*` and the library's is not const.
  char incoming[UART_BUF_SIZE];
  if (count > sizeof incoming) {
    ++g_complaints;  // a test's mistake, and it must not pass for it
    return;
  }
  std::memcpy(incoming, bytes, count);
  WalterModem::_parseRxData(incoming, count);
}

void Parser::commandTaskRuns() {
  for (WalterModemBuffer* buffer : g_queued) {
    lifted_strip_as_the_command_task_does(buffer);
    g_lines.emplace_back(reinterpret_cast<const char*>(buffer->data), buffer->size);
    buffer->free = true;
  }
  g_queued.clear();
}

const std::vector<std::string>& Parser::lines() { return g_lines; }

unsigned Parser::complaints() { return g_complaints; }

std::size_t Parser::buffersOut() {
  std::size_t out = 0;
  for (const WalterModemBuffer& buffer : WalterModem::_bufferPool) {
    if (!buffer.free) ++out;
  }
  return out;
}

}  // namespace modem_library
