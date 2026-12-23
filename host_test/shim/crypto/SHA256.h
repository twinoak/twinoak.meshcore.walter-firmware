// rweather/Crypto's `SHA256`, as much of it as the copied `src/mesh/TransportScope.cpp` asks for
// (the sync pile's task 03), over this firmware's own SHA-256.
//
// **Why there is a shim here at all.** Since the agent core's v0.7.11 upstream's
// `test/support/FakeMesh.h` - the simulated stock repeater the library's own two suites drive -
// includes `mesh/TransportScope.h` for the region-name rules `IMesh::scopeTheNextFloodAs` takes a
// name by, and calls `isFloodScopeValue` and `floodScopeBareName` out of that file's .cpp. Those
// two functions hash nothing; the other four in the same translation unit do, with
// `#include <SHA256.h>` - rweather/Crypto, which upstream's `[env:native]` installs and which
// this repository does not have and has no use for. So the copy carries upstream's two files
// unedited (`tools/sync-agent-core.ps1`) and this header is what the one .cpp compiles against.
//
// **It is not a copy of anything.** The four methods below are rweather/Crypto's names and
// rweather/Crypto's contract - a streaming hash, a digest truncated to the length the caller
// asks for, and HMAC as RFC 2104 defines it - implemented over `core::image::Sha256`
// (`components/core/include/core/image/crypto/sha256.h`, held to the FIPS vectors in
// `host_test/core/image/test_sha256.cpp`). `host_test/shim/crypto/test_sha256_hmac_shim.cpp`
// holds this file's HMAC to RFC 4231's own vectors, because a hash that is nearly right is worse
// than one that is absent: a transport code computed here would differ from the repeater's and
// nothing would say so.
//
// **Nothing of this firmware uses it.** A Walter floods in no region of its own - its mesh is
// `LinkMesh` over the box link and `floodScope()` answers nullptr - so `floodScopeKey` and
// `transportCodeFor` are reached by no test and no board. They are defined because they are in
// the same translation unit as the two functions that are reached, and they are defined
// *correctly* so that a later task which does reach them starts from something true.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include <core/image/crypto/sha256.h>

class SHA256 {
 public:
  static constexpr std::size_t kHashSize = core::image::kSha256Size;  // 32
  static constexpr std::size_t kBlockSize = 64;                       // FIPS PUB 180-4 §6.2

  SHA256() { reset(); }

  std::size_t hashSize() const { return kHashSize; }
  std::size_t blockSize() const { return kBlockSize; }

  void reset() { sha_.reset(); }

  void update(const void* data, std::size_t len) {
    sha_.update(static_cast<const std::uint8_t*>(data), len);
  }

  // The digest of everything fed so far, truncated to `len` as rweather's does; the object is
  // then ready for another message.
  void finalize(void* hash, std::size_t len) {
    std::uint8_t digest[kHashSize];
    sha_.finish(digest);
    std::memcpy(hash, digest, len < kHashSize ? len : kHashSize);
  }

  void clear() { reset(); }

  // HMAC-SHA256, RFC 2104: the key padded to the block and XORed with 0x36 begins the inner hash
  // here, and `finalizeHMAC` closes it and runs the outer one. A key longer than the block is
  // hashed first, which is RFC 2104's own rule and rweather's `formatHMACKey`.
  void resetHMAC(const void* key, std::size_t keyLen) {
    std::uint8_t block[kBlockSize];
    padKey(block, key, keyLen, 0x36);
    reset();
    update(block, sizeof block);
    std::memset(block, 0, sizeof block);
  }

  void finalizeHMAC(const void* key, std::size_t keyLen, void* hash, std::size_t len) {
    std::uint8_t inner[kHashSize];
    finalize(inner, sizeof inner);
    std::uint8_t block[kBlockSize];
    padKey(block, key, keyLen, 0x5C);
    reset();
    update(block, sizeof block);
    update(inner, sizeof inner);
    finalize(hash, len);
    std::memset(block, 0, sizeof block);
    std::memset(inner, 0, sizeof inner);
  }

 private:
  // The key in a block of its own, zero-padded, XORed with `pad`. A key over a block long is its
  // own digest first.
  void padKey(std::uint8_t block[kBlockSize], const void* key, std::size_t keyLen, std::uint8_t pad) {
    std::memset(block, 0, kBlockSize);
    if (keyLen > kBlockSize) {
      core::image::Sha256 of_key;
      of_key.update(static_cast<const std::uint8_t*>(key), keyLen);
      of_key.finish(block);
    } else if (keyLen > 0) {
      std::memcpy(block, key, keyLen);
    }
    for (std::size_t i = 0; i < kBlockSize; i++) block[i] = static_cast<std::uint8_t>(block[i] ^ pad);
  }

  core::image::Sha256 sha_;
};
