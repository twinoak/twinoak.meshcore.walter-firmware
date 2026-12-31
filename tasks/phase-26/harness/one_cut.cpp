#include "mock.h"
#include "parser_lifted.inc"
#include <map>
static std::vector<std::string> g_seen;
static void consume() {
  for (WalterModemBuffer* b : g_queued) {
    size_t n = b->size; const uint8_t* d = b->data; size_t off = 0;
    if (n >= 2 && d[0] == '\r' && d[1] == '\n') { off = 2; n -= 2; }
    if (n >= 2 && d[off + n - 2] == '\r' && d[off + n - 1] == '\n') n -= 2;
    g_seen.emplace_back((const char*)d + off, n); b->free = true;
  }
  g_queued.clear();
}
static void resetAll() {
  WalterModem::_receivingPayload = false; WalterModem::_receivedPayloadSize = 0; WalterModem::_parserData = {};
  for (auto& b : WalterModem::_bufferPool) { b.free = true; b.size = 0; memset(b.data, 0, sizeof b.data); }
  g_queued.clear(); g_seen.clear();
}
static std::string esc(const std::string& s, size_t max = 46) {
  std::string o; for (size_t i = 0; i < s.size() && o.size() < max; ++i) { char c = s[i]; if (c == '\r') o += "\\r"; else if (c == '\n') o += "\\n"; else o += c; }
  if (s.size() > max) o += "...(" + std::to_string(s.size()) + ")"; return o;
}
// Feed the stream with boundaries every `step` bytes from `phase`, plus one forced boundary at `cut`.
static size_t run(const std::string& stream, size_t cut, size_t step, size_t phase) {
  resetAll();
  static WalterModemCmd cmd; cmd.atCmd[0] = "AT+SQNSRECV="; WalterModem::_curCmd = &cmd;
  size_t at = 0;
  while (at < stream.size()) {
    size_t next = at + step; if (at == 0 && phase) next = phase;
    if (cut > at && cut < next) next = cut;
    if (next > stream.size()) next = stream.size();
    char buf[UART_BUF_SIZE]; size_t n = next - at; memcpy(buf, stream.data() + at, n);
    WalterModem::_parseRxData(buf, n); consume(); at = next;
  }
  size_t ok = 0; for (auto& s : g_seen) if (s == "OK") ok++; return ok;
}
int main() {
  // One answer alone, as in the unit's record: the read of 220 bytes after the close.
  std::string json(213, 'j'); json[0] = '{'; json[212] = '}';
  std::string payload = json + "\r\n0\r\n\r\n";                      // 220 bytes: the chunk's end and the last chunk
  std::string head = "\r\n+SQNSRECV: 6,220\r\n";
  for (int variant = 0; variant < 2; ++variant) {
    std::string stream = head + payload + (variant == 0 ? "\r\n\r\nOK\r\n" : "\r\nOK\r\n");
    printf("variant %d: stream of %zu bytes; header ends at %zu, payload at %zu\n", variant, stream.size(), head.size(), head.size() + payload.size());
    std::map<size_t,int> bad;
    for (size_t cut = 1; cut < stream.size(); ++cut) {
      size_t ok = run(stream, cut, 128, 0);
      if (ok != 1) bad[cut]++;
    }
    printf("  a single extra cut that loses the OK (128-byte chunks otherwise): ");
    for (auto& kv : bad) printf("%zu ", kv.first); printf("\n");
    // show what the command task saw for the first few bad cuts
    int shown = 0;
    for (auto& kv : bad) { if (shown++ >= 3) break; run(stream, kv.first, 128, 0);
      printf("  cut at %zu (after '%s'):\n", kv.first, esc(stream.substr(kv.first > 6 ? kv.first - 6 : 0, kv.first > 6 ? 6 : kv.first)).c_str());
      for (auto& s : g_seen) printf("      saw: %s\n", esc(s).c_str()); }
  }
  return 0;
}
