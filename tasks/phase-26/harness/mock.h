// Stands in for FreeRTOS and the rest of WalterModem, so the library's receive parser runs on a host.
// Its last line is the signature of the first function lifted (see README.md).
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>
#define ESP_LOGW(...) do{}while(0)
#define ESP_LOGE(...) do{}while(0)
#define ESP_LOGD(...) do{}while(0)
#define WALTER_MODEM_RSP_BUF_SIZE 1540
#define WALTER_MODEM_BUFFER_POOL_SIZE 8
#define UART_BUF_SIZE 128
#define WALTER_MODEM_COMMAND_MAX_ELEMS 63
#define pdTRUE 1
#undef SIZE_MAX
#define SIZE_MAX 0xFFFFFFFFu   // size_t is 32 bits on the ESP32-S3
struct WalterModemBuffer { uint8_t data[WALTER_MODEM_RSP_BUF_SIZE] = {0}; uint16_t size = 0; bool free = true; };
struct WalterModemCmd { const char* atCmd[WALTER_MODEM_COMMAND_MAX_ELEMS + 1] = {0}; };
struct walter_modem_cmd_queue_t { WalterModemCmd* cmd; WalterModemBuffer* rsp; };
struct ParserData { WalterModemBuffer* buf = NULL; int state = 0; };
enum { WALTER_MODEM_RSP_PARSER_END_LF = 1 };
struct TaskQueue { int handle; };
static std::vector<WalterModemBuffer*> g_queued;
static int xQueueSend(int, walter_modem_cmd_queue_t* q, int) { g_queued.push_back(q->rsp); return pdTRUE; }
struct WalterModem {
  static inline bool _receivingPayload = false;
  static inline unsigned int _receivedPayloadSize = 0;   // 32 bits, as on the board
  static inline bool _hardwareReset = false;
  static inline ParserData _parserData = {};
  static inline TaskQueue _taskQueue = {};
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
WalterModemBuffer* WalterModem::_getFreeBuffer(void)
