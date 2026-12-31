// What stands in for FreeRTOS, ESP-IDF's log and the rest of `WalterModem`, so that the library's
// receive parser runs on a host (task p26-01). Included by the file lift.py generates, after the
// four numbers it read from the library and before the eight functions it lifted; nothing else
// includes it.
//
// The declarations are the library's at walter-modem 1.5.0 (WalterModem.h: `WalterModemBuffer`,
// `WalterModemCmd`, `walter_modem_cmd_queue_t`, `walter_modem_at_parser_data_t`, and the static
// members of `WalterModem` the parser reads), cut down to the members the eight functions touch.
// A member they touch that is not here is a compile error, not a silent difference.
//
// **One thing is not as on a host, on purpose: `size_t` there is 64 bits and on the ESP32-S3 it
// is 32.** The library keeps the count of a payload in a `size_t` and fills it with
// `sscanf("%d")`, which writes four bytes: on the board that is the whole variable, on a host half
// of it, and the reviewer's harness died of exactly that (tasks/phase-26/harness/README.md). So
// the count is 32 bits here and SIZE_MAX, which the parser uses as "not known", is the board's.
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#undef SIZE_MAX
#define SIZE_MAX 0xFFFFFFFFu  // the ESP32-S3's

// The library's three log macros. An error or a warning from the parser is one of two sentences -
// "No free buffers", "unable to queue the buffer" - and either means a buffer was dropped, so the
// tests count them (library.h: Parser::complaints).
void stand_in_complaint();
#define ESP_LOGE(...) stand_in_complaint()
#define ESP_LOGW(...) stand_in_complaint()
#define ESP_LOGD(...) \
  do {                \
  } while(0)

#define pdTRUE 1

struct WalterModemBuffer {
  uint8_t data[WALTER_MODEM_RSP_BUF_SIZE] = { 0 };
  uint16_t size = 0;
  bool free = true;
};

struct WalterModemCmd {
  const char* atCmd[WALTER_MODEM_COMMAND_MAX_ELEMS + 1] = { NULL };
};

typedef struct {
  WalterModemCmd* cmd;
  WalterModemBuffer* rsp;
} walter_modem_cmd_queue_t;

// Only the one enumerator the lifted `_addATByteToBuffer` names; the parser of 1.5.0 never calls
// that function, and it is lifted because it stands between two that it does.
enum WalterModemRspParserState { WALTER_MODEM_RSP_PARSER_START_CR, WALTER_MODEM_RSP_PARSER_END_LF };

typedef struct {
  WalterModemRspParserState state = WALTER_MODEM_RSP_PARSER_START_CR;
  WalterModemBuffer* buf = NULL;
} walter_modem_at_parser_data_t;

struct StandInQueue {
  int handle = 0;
};

// The queue between the receive task and the command task. library.cpp keeps what is sent.
int xQueueSend(int handle, const walter_modem_cmd_queue_t* item, int ticks);

class WalterModem {
 public:
  static inline bool _receivingPayload = false;
  static inline uint32_t _receivedPayloadSize = 0;  // a size_t of 32 bits, as on the board
  static inline bool _hardwareReset = false;
  static inline walter_modem_at_parser_data_t _parserData = {};
  static inline StandInQueue _taskQueue = {};
  static inline WalterModemCmd* _curCmd = NULL;
  static inline WalterModemBuffer _bufferPool[WALTER_MODEM_BUFFER_POOL_SIZE] = {};

  static WalterModemBuffer* _getFreeBuffer(void);
  static void _addATByteToBuffer(char data, bool raw);
  static void _addATBytesToBuffer(const char* data, size_t length);
  static void _queueRxBuffer();
  static bool _getCRLFPosition(const char* rx_data, size_t len, bool findWhole, size_t* pos = nullptr);
  static bool _checkPayloadComplete();
  static bool _expectingPayload();
  static void _parseRxData(char* rx_data, size_t rx_len);
};

void lifted_strip_as_the_command_task_does(WalterModemBuffer* buff);
