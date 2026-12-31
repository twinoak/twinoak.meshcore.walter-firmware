#include "mock.h"
#include "parser_lifted.inc"
#include <random>
#include <map>

static std::vector<std::string> g_seen;   // buffers as the command task would see them (CRLF stripped as _processModemRSP does)
static void consume() {
  for (WalterModemBuffer* b : g_queued) {
    size_t n = b->size; const uint8_t* d = b->data; size_t off = 0;
    if (n >= 2 && d[0] == '\r' && d[1] == '\n') { off = 2; n -= 2; }
    if (n >= 2 && d[off + n - 2] == '\r' && d[off + n - 1] == '\n') n -= 2;
    g_seen.emplace_back((const char*)d + off, n);
    b->free = true;
  }
  g_queued.clear();
}
static void resetAll() {
  WalterModem::_receivingPayload = false; WalterModem::_receivedPayloadSize = 0;
  WalterModem::_parserData = {};
  for (auto& b : WalterModem::_bufferPool) { b.free = true; b.size = 0; memset(b.data, 0, sizeof b.data); }
  g_queued.clear(); g_seen.clear();
}
static std::string httpPayload(size_t total, size_t firstPart) {
  // An HTTP/1.1 chunked answer of `total` bytes, like the server's: headers, one chunk of JSON, the last chunk.
  std::string head = "HTTP/1.1 200 OK\r\nContent-Type: application/json; charset=utf-8\r\nDate: Thu, 31 Dec 2026 10:25:54 GMT\r\nServer: Microsoft-IIS/10.0\r\nConnection: close\r\nTransfer-Encoding: chunked\r\n\r\n";
  std::string tail = "\r\n0\r\n\r\n";
  size_t jsonLen = total - head.size() - tail.size() - 5; // "xxx\r\n" chunk size line of 3 hex digits
  char sz[8]; snprintf(sz, sizeof sz, "%03zx\r\n", jsonLen);
  std::string json(jsonLen, 'j'); json[0] = '{'; json[jsonLen - 1] = '}';
  return head + sz + json + tail;
}
struct Outcome { bool ok1 = false, ok2 = false; size_t okCount = 0; };
static Outcome run(const std::string& stream, const std::vector<size_t>& cuts, bool lagConsumer) {
  resetAll();
  static WalterModemCmd cmd; cmd.atCmd[0] = "AT+SQNSRECV="; WalterModem::_curCmd = &cmd;
  size_t at = 0; size_t k = 0; int chunkNo = 0;
  while (at < stream.size()) {
    size_t n = cuts[k % cuts.size()]; k++;
    if (n > UART_BUF_SIZE) n = UART_BUF_SIZE;
    if (at + n > stream.size()) n = stream.size() - at;
    char buf[UART_BUF_SIZE]; memcpy(buf, stream.data() + at, n);
    WalterModem::_parseRxData(buf, n);
    at += n; chunkNo++;
    if (!lagConsumer || chunkNo % 3 == 0) consume();
  }
  consume();
  Outcome o;
  for (auto& s : g_seen) if (s == "OK") o.okCount++;
  return o;
}
int main(int argc, char** argv) {
  const int sock = 6;
  // What the modem sent in the failed claim of wake 54: rings 1500, 215, 5, the close, then the two reads' answers.
  for (int variant = 0; variant < 2; ++variant) {            // 0: payload CRLF then CRLF OK CRLF; 1: payload then CRLF OK CRLF only
    for (size_t second : {220u, 379u, 381u, 5u, 815u, 100u, 219u, 221u}) {
      size_t total = 1500 + second;
      std::string body = httpPayload(total, 1500);
      auto resp = [&](const std::string& pl) {
        char h[40]; snprintf(h, sizeof h, "\r\n+SQNSRECV: %d,%zu\r\n", sock, pl.size());
        return std::string(h) + pl + (variant == 0 ? "\r\n\r\nOK\r\n" : "\r\nOK\r\n");
      };
      std::string urcs = "\r\n+SQNSRING: 6,1500\r\n\r\n+SQNSRING: 6," + std::to_string(second - 5) + "\r\n\r\n+SQNSRING: 6,5\r\n\r\n+SQNSH: 6\r\n";
      std::string stream = urcs + resp(body.substr(0, 1500)) + resp(body.substr(1500));
      std::mt19937 rng(12345);
      int fails = 0, runs = 0; std::map<size_t,int> hist;
      // structured: the receive task's own rhythm (1 byte, then what a 120-byte hardware lump left)
      for (int lag = 0; lag < 2; ++lag) {
        for (size_t lump : {120u, 121u, 122u, 127u, 128u, 64u, 32u, 16u, 8u, 1u}) {
          std::vector<size_t> cuts = {1, lump > 1 ? lump - 1 : 1};
          Outcome o = run(stream, cuts, lag); runs++; if (o.okCount != 2) { fails++; hist[o.okCount]++; }
          std::vector<size_t> cuts2 = {lump};
          o = run(stream, cuts2, lag); runs++; if (o.okCount != 2) { fails++; hist[o.okCount]++; }
        }
        for (int i = 0; i < 20000; ++i) {
          std::vector<size_t> cuts(64); for (auto& c : cuts) c = 1 + rng() % 128;
          Outcome o = run(stream, cuts, lag); runs++; if (o.okCount != 2) { fails++; hist[o.okCount]++; }
        }
      }
      printf("variant %d, second read %4zu bytes: %d of %d chunkings lose an OK", variant, second, fails, runs);
      for (auto& kv : hist) printf("  [%zu OK seen: %d]", kv.first, kv.second);
      printf("\n");
    }
  }
  return 0;
}
