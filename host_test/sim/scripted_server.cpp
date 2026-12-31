#include "sim/scripted_server.h"

#include <cstdio>
#include <cstring>

#include "core/settings/keys.h"

namespace sim {

namespace {

std::string lower(std::string s) {
  for (char& c : s) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return s;
}

std::string trim(const std::string& s) {
  std::size_t a = 0;
  std::size_t b = s.size();
  while (a < b && (s[a] == ' ' || s[a] == '\t')) ++a;
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) --b;
  return s.substr(a, b - a);
}

}  // namespace

bool SeenRequest::has(const char* name) const { return headers.count(lower(name)) != 0; }

std::string SeenRequest::header(const char* name) const {
  const auto it = headers.find(lower(name));
  return it == headers.end() ? std::string() : it->second;
}

ScriptedServer::ScriptedServer() {
  hosts.push_back(ScriptedHost{"server.example", core::net::kRootIsrgX1});
  // And **the host `server.url` falls back to** (task p20-01, core/settings/keys.h), with the root
  // meshmaster.dk's own chain ends at: a test of a unit nobody has typed a URL on reaches this
  // one, and a connection to a host this script does not know is refused at the handshake.
  hosts.push_back(ScriptedHost{core::settings::kDefaultServerHost, core::net::kRootIsrgX1});
}

bool ScriptedServer::rootOf(const std::string& host, std::uint8_t* root) const {
  for (const ScriptedHost& h : hosts) {
    if (lower(h.name) == lower(host)) {
      if (root != nullptr) *root = h.root;
      return true;
    }
  }
  return false;
}

void ScriptedServer::serve(const std::string& path, const std::vector<std::uint8_t>& bytes,
                           const std::string& etag, const std::string& last_modified) {
  ServedFile f;
  f.bytes = bytes;
  f.etag = etag;
  f.last_modified = last_modified;
  files[path] = f;
}

std::string ScriptedServer::statusText(int status) {
  switch (status) {
    case 200: return "OK";
    case 204: return "No Content";
    case 206: return "Partial Content";
    case 301: return "Moved Permanently";
    case 302: return "Found";
    case 303: return "See Other";
    case 307: return "Temporary Redirect";
    case 308: return "Permanent Redirect";
    case 304: return "Not Modified";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 416: return "Range Not Satisfiable";
    case 429: return "Too Many Requests";
    case 500: return "Internal Server Error";
    case 503: return "Service Unavailable";
    default: return "Whatever";
  }
}

void ScriptedServer::append(std::vector<std::uint8_t>& out, const std::string& text) {
  out.insert(out.end(), text.begin(), text.end());
}

std::vector<std::uint8_t> ScriptedServer::response(int status, const std::vector<std::string>& headers,
                                                   const std::uint8_t* body, std::size_t body_size,
                                                   bool with_length) {
  std::vector<std::uint8_t> out;
  append(out, "HTTP/1.1 " + std::to_string(status) + " " + statusText(status) + "\r\n");
  append(out, "Server: scripted/1\r\n");
  for (const std::string& h : headers) append(out, h + "\r\n");
  if (with_length) append(out, "Content-Length: " + std::to_string(body_size) + "\r\n");
  append(out, connectionLine() + "\r\n");
  if (body != nullptr && body_size != 0) out.insert(out.end(), body, body + body_size);
  return out;
}

std::vector<std::uint8_t> ScriptedServer::chunkedResponse(int status, const std::vector<std::string>& headers,
                                                          const std::uint8_t* body, std::size_t body_size,
                                                          std::size_t chunk) {
  std::vector<std::uint8_t> out;
  append(out, "HTTP/1.1 " + std::to_string(status) + " " + statusText(status) + "\r\n");
  for (const std::string& h : headers) append(out, h + "\r\n");
  append(out, "Transfer-Encoding: chunked\r\n" + connectionLine() + "\r\n");
  if (chunk == 0) chunk = 1;
  for (std::size_t at = 0; at < body_size;) {
    const std::size_t n = body_size - at < chunk ? body_size - at : chunk;
    char size[32];
    std::snprintf(size, sizeof size, "%zx\r\n", n);
    append(out, size);
    out.insert(out.end(), body + at, body + at + n);
    append(out, "\r\n");
    at += n;
  }
  append(out, "0\r\n\r\n");
  return out;
}

namespace {

std::string lowered(const std::string& text) {
  std::string out = text;
  for (char& c : out) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return out;
}

// Whether the connection a response went over may carry another request, read off the response
// as it is on the wire (RFC 7230 §6.3 and §3.3.3): HTTP/1.1, no `Connection: close`, and an end
// of its own - a length, chunks, or a status that has no body.
bool persistsAfter(const std::vector<std::uint8_t>& response) {
  const std::string text(response.begin(), response.end());
  const std::size_t head_end = text.find("\r\n\r\n");
  if (head_end == std::string::npos) return false;
  const std::string head = lowered(text.substr(0, head_end + 2));
  if (head.compare(0, 9, "http/1.1 ") != 0) return false;
  const std::size_t connection = head.find("\r\nconnection:");
  if (connection != std::string::npos) {
    const std::size_t line_end = head.find("\r\n", connection + 2);
    if (head.substr(connection, line_end - connection).find("close") != std::string::npos) return false;
  }
  if (head.find("\r\ncontent-length:") != std::string::npos) return true;
  if (head.find("\r\ntransfer-encoding:") != std::string::npos) return true;
  return head.compare(9, 3, "204") == 0 || head.compare(9, 3, "304") == 0;
}

}  // namespace

std::vector<std::uint8_t> ScriptedServer::respond(const std::string& text) {
  // **Does this answer leave the connection open?** (task p26-02.) The server's own choice
  // first - it keeps connections at all, it has not answered its fill on this one, and the
  // request did not ask for the close - and then what the bytes it sends say, which is all the
  // other end has to go by and so all the socket is told.
  ++on_this_connection_;
  const std::size_t head_end = text.find("\r\n\r\n");
  const std::string head = lowered(text.substr(0, head_end == std::string::npos ? text.size() : head_end));
  const std::size_t asked = head.find("\r\nconnection:");
  const bool asked_to_close =
      asked != std::string::npos &&
      head.substr(asked, head.find("\r\n", asked + 2) - asked).find("close") != std::string::npos;
  keep_this_one_ = keeps_connections && !asked_to_close &&
                   (requests_a_connection == 0 || on_this_connection_ < requests_a_connection);
  const std::vector<std::uint8_t> out = answerTo(text);
  closes_after_last_ = !out.empty() && !(keeps_connections && persistsAfter(out));
  return out;
}

std::vector<std::uint8_t> ScriptedServer::answerTo(const std::string& text) {
  // The request line and the headers; the body by Content-Length.
  SeenRequest r;
  std::size_t at = 0;
  std::size_t eol = text.find("\r\n");
  if (eol == std::string::npos) eol = text.size();
  {
    const std::string line = text.substr(0, eol);
    const std::size_t sp1 = line.find(' ');
    const std::size_t sp2 = line.find(' ', sp1 == std::string::npos ? 0 : sp1 + 1);
    if (sp1 != std::string::npos && sp2 != std::string::npos) {
      r.method = line.substr(0, sp1);
      r.path = line.substr(sp1 + 1, sp2 - sp1 - 1);
    }
  }
  at = eol + 2;
  while (at < text.size()) {
    eol = text.find("\r\n", at);
    if (eol == std::string::npos) eol = text.size();
    const std::string line = text.substr(at, eol - at);
    at = eol + 2;
    if (line.empty()) break;
    const std::size_t colon = line.find(':');
    if (colon == std::string::npos) continue;
    r.headers[lower(trim(line.substr(0, colon)))] = trim(line.substr(colon + 1));
  }
  r.host = r.header("Host");
  if (at < text.size()) r.body = text.substr(at);
  requests.push_back(r);

  if (no_response) return {};
  if (!raw_response.empty()) return std::vector<std::uint8_t>(raw_response.begin(), raw_response.end());

  // The agent API's own rule, before any script (task p10-05): `X-Agent-Version` on every
  // request under the prefix, an absent, empty or over-long one refused with the problem details
  // `AgentV1.RequireVersionHeaderAsync` writes through `ApiProblems.WriteAsync`
  // (meshmaster.dk at commit d7b9b3ea9deb: `type`, `title`, `status`, `detail`, as
  // `application/problem+json` with `Cache-Control: no-store`).
  if (agent_version_required && r.path.rfind(kAgentPrefix, 0) == 0) {
    const std::string version = r.header(kAgentVersionHeader);
    if (version.empty() || version.size() > kMaxAgentVersion) {
      ++unversioned_refused;
      static const std::string kProblem =
          "{\"type\":\"bad-request\",\"title\":\"Request not accepted\",\"status\":400,"
          "\"detail\":\"Every request carries X-Agent-Version: the agent's build.\"}";
      return response(400, {"Content-Type: application/problem+json", "Cache-Control: no-store"},
                      reinterpret_cast<const std::uint8_t*>(kProblem.data()), kProblem.size(), true);
    }
  }

  if (on_request) {
    ScriptedReply reply;
    if (on_request(r, &reply)) {
      if (reply.no_response) return {};
      return response(reply.status, reply.headers, reinterpret_cast<const std::uint8_t*>(reply.body.data()),
                      reply.body.size(), true);
    }
  }

  // The path without its query.
  std::string path = r.path;
  const std::size_t q = path.find('?');
  if (q != std::string::npos) path = path.substr(0, q);

  const auto redirect = redirects.find(path);
  if (redirect != redirects.end()) {
    return response(redirect->second.status, {"Location: " + redirect->second.location}, nullptr, 0, true);
  }
  const auto rule = statuses.find(path);
  if (rule != statuses.end()) {
    std::vector<std::string> headers;
    if (!rule->second.retry_after.empty()) headers.push_back("Retry-After: " + rule->second.retry_after);
    headers.push_back("Content-Type: text/plain");
    return response(rule->second.status, headers,
                    reinterpret_cast<const std::uint8_t*>(rule->second.body.data()),
                    rule->second.body.size(), true);
  }
  const auto file = files.find(path);
  if (file == files.end()) {
    static const char kNotFound[] = "not here\n";
    return response(404, {"Content-Type: text/plain"}, reinterpret_cast<const std::uint8_t*>(kNotFound),
                    sizeof kNotFound - 1, true);
  }
  const ServedFile& f = file->second;
  std::vector<std::uint8_t> body = f.bytes;
  for (int i = 0; i < extra_bytes; ++i) body.push_back(0xEE);
  std::vector<std::string> headers;
  headers.push_back("Content-Type: " + f.content_type);
  if (!f.etag.empty()) headers.push_back("ETag: " + f.etag);
  if (!f.last_modified.empty()) headers.push_back("Last-Modified: " + f.last_modified);
  headers.push_back("Accept-Ranges: bytes");

  // A range, when the server honours ranges and the request asked for one, and If-Range (when
  // present and honoured) names the file as it is now.
  if (ranges && r.has("Range") && r.method == "GET") {
    bool ignore = false;
    if (honour_if_range && r.has("If-Range")) {
      const std::string v = r.header("If-Range");
      if (v != f.etag && v != f.last_modified) ignore = true;  // the file changed: send the whole
    }
    if (!ignore) {
      const std::string spec = r.header("Range");
      unsigned long a = 0, b = 0;
      if (std::sscanf(spec.c_str(), "bytes=%lu-%lu", &a, &b) == 2) {
        if (a >= body.size()) {
          headers.push_back("Content-Range: bytes */" + std::to_string(body.size()));
          return response(416, headers, nullptr, 0, true);
        }
        if (b >= body.size()) b = body.size() - 1;
        const unsigned long first = wrong_content_range ? a + 1 : a;
        headers.push_back("Content-Range: bytes " + std::to_string(first) + "-" + std::to_string(b) + "/" +
                          std::to_string(body.size()));
        return response(206, headers, body.data() + a, b - a + 1, true);
      }
    }
  }
  if (f.chunked) return chunkedResponse(200, headers, body.data(), body.size(), f.chunk_size);
  if (f.no_length) return response(200, headers, body.data(), body.size(), false);
  return response(200, headers, body.data(), body.size(), true);
}

}  // namespace sim
