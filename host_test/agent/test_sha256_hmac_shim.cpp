// The SHA-256 shim the copied `src/mesh/TransportScope.cpp` compiles against
// (`host_test/shim/crypto/SHA256.h`, the sync pile's task 03), held to the published vectors.
//
// That file is rweather/Crypto's four methods over `core::image::Sha256`, written here because
// upstream's `test/support/FakeMesh.h` includes `mesh/TransportScope.h` and that .cpp includes
// `<SHA256.h>`, a library this repository does not carry. Two of the six functions in it are
// called by the library's own suites and hash nothing; the four that hash are called by nothing
// here. They are still held to RFC 4231 - a transport code is agreed byte for byte with a
// repeater or it is agreed not at all, and an HMAC that is nearly right says nothing about
// itself.
//
// The plain SHA-256 underneath is held to the FIPS vectors in
// `host_test/core/image/test_sha256.cpp`; what is new here is the truncation `finalize(hash,
// len)` promises and the HMAC of RFC 2104.

#include <doctest.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include <SHA256.h>

namespace {

std::string hex(const std::uint8_t* bytes, std::size_t len) {
  static const char* kDigits = "0123456789abcdef";
  std::string out;
  for (std::size_t i = 0; i < len; i++) {
    out.push_back(kDigits[bytes[i] >> 4]);
    out.push_back(kDigits[bytes[i] & 0x0F]);
  }
  return out;
}

std::string hmacHex(const std::vector<std::uint8_t>& key, const std::vector<std::uint8_t>& data,
                    std::size_t outLen) {
  SHA256 sha;
  sha.resetHMAC(key.data(), key.size());
  if (!data.empty()) sha.update(data.data(), data.size());
  std::uint8_t mac[SHA256::kHashSize] = {0};
  sha.finalizeHMAC(key.data(), key.size(), mac, outLen);
  return hex(mac, outLen);
}

std::vector<std::uint8_t> repeated(std::uint8_t byte, std::size_t count) {
  return std::vector<std::uint8_t>(count, byte);
}

std::vector<std::uint8_t> bytesOf(const char* text) {
  const std::size_t len = std::strlen(text);
  return std::vector<std::uint8_t>(text, text + len);
}

}  // namespace

TEST_CASE("the shim's SHA-256 digests and truncates as rweather's does") {
  SHA256 sha;
  sha.update("abc", 3);
  std::uint8_t digest[SHA256::kHashSize] = {0};
  sha.finalize(digest, sizeof digest);
  CHECK(hex(digest, sizeof digest) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  CHECK(SHA256::kHashSize == 32u);
  CHECK(SHA256::kBlockSize == 64u);

  // `finalize` with a length under the digest keeps the first bytes and writes no more - which is
  // what `floodScopeKey` asks of it for a region's sixteen-byte transport key.
  std::uint8_t sixteen[SHA256::kHashSize];
  std::memset(sixteen, 0xEE, sizeof sixteen);
  SHA256 again;
  again.update("abc", 3);
  again.finalize(sixteen, 16);
  CHECK(hex(sixteen, 16) == "ba7816bf8f01cfea414140de5dae2223");
  const bool tail_untouched = sixteen[16] == 0xEE;
  CHECK(tail_untouched);
}

TEST_CASE("the shim's HMAC-SHA256 is RFC 4231's") {
  // RFC 4231 §4.2: a twenty-byte key of 0x0b over "Hi There".
  CHECK(hmacHex(repeated(0x0b, 20), bytesOf("Hi There"), 32) ==
        "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");

  // §4.3: a key shorter than the block, and a text longer than the key.
  CHECK(hmacHex(bytesOf("Jefe"), bytesOf("what do ya want for nothing?"), 32) ==
        "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");

  // §4.4: fifty bytes of 0xdd, which is more than one block of data.
  CHECK(hmacHex(repeated(0xaa, 20), repeated(0xdd, 50), 32) ==
        "773ea91e36800e46854db8ebd09181a72959098b3ef8c122d9635514ced565fe");

  // §4.6: a key of 131 bytes - longer than the block, so the key is hashed first.
  CHECK(hmacHex(repeated(0xaa, 131), bytesOf("Test Using Larger Than Block-Size Key - Hash Key First"), 32) ==
        "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54");

  // Truncated, as `transportCodeFor` takes it: the first two bytes of the same MAC and no more.
  CHECK(hmacHex(repeated(0x0b, 20), bytesOf("Hi There"), 2) == "b034");
}
