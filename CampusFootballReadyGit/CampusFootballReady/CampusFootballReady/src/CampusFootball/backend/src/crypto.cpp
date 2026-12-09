#include "crypto.h"

#include <array>
#include <cstdint>
#include <cstring>

namespace campus_football::crypto {
namespace {

constexpr std::array<std::uint32_t, 64> K = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

inline std::uint32_t rotr(std::uint32_t x, unsigned n) { return (x >> n) | (x << (32 - n)); }

void processBlock(std::array<std::uint32_t, 8>& h, const unsigned char* block) {
    std::uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
        w[i] = (static_cast<std::uint32_t>(block[i * 4]) << 24) | (static_cast<std::uint32_t>(block[i * 4 + 1]) << 16) |
               (static_cast<std::uint32_t>(block[i * 4 + 2]) << 8) | static_cast<std::uint32_t>(block[i * 4 + 3]);
    }
    for (int i = 16; i < 64; ++i) {
        const std::uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const std::uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; ++i) {
        const std::uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
        const std::uint32_t ch = (e & f) ^ (~e & g);
        const std::uint32_t t1 = hh + S1 + ch + K[static_cast<std::size_t>(i)] + w[i];
        const std::uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
        const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        const std::uint32_t t2 = S0 + maj;
        hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
}

} // namespace

std::string sha256(const std::string& data) {
    std::array<std::uint32_t, 8> h = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                      0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    const auto* bytes = reinterpret_cast<const unsigned char*>(data.data());
    const std::size_t fullBlocks = data.size() / 64;
    for (std::size_t i = 0; i < fullBlocks; ++i) processBlock(h, bytes + i * 64);

    // Final block(s): remaining bytes, 0x80, zero padding, 64-bit big-endian bit length.
    unsigned char tail[128] = {0};
    const std::size_t rest = data.size() - fullBlocks * 64;
    if (rest) std::memcpy(tail, bytes + fullBlocks * 64, rest);
    tail[rest] = 0x80;
    const std::size_t tailLen = (rest < 56) ? 64 : 128;
    const std::uint64_t bitLen = static_cast<std::uint64_t>(data.size()) * 8ULL;
    for (int i = 0; i < 8; ++i) tail[tailLen - 1 - static_cast<std::size_t>(i)] = static_cast<unsigned char>(bitLen >> (8 * i));
    processBlock(h, tail);
    if (tailLen == 128) processBlock(h, tail + 64);

    std::string out(32, '\0');
    for (std::size_t i = 0; i < 8; ++i) {
        out[i * 4] = static_cast<char>(h[i] >> 24);
        out[i * 4 + 1] = static_cast<char>(h[i] >> 16);
        out[i * 4 + 2] = static_cast<char>(h[i] >> 8);
        out[i * 4 + 3] = static_cast<char>(h[i]);
    }
    return out;
}

std::string hmacSha256(const std::string& key, const std::string& message) {
    constexpr std::size_t blockSize = 64;
    std::string k = key.size() > blockSize ? sha256(key) : key;
    k.resize(blockSize, '\0');
    std::string inner(blockSize, '\0'), outer(blockSize, '\0');
    for (std::size_t i = 0; i < blockSize; ++i) {
        inner[i] = static_cast<char>(static_cast<unsigned char>(k[i]) ^ 0x36);
        outer[i] = static_cast<char>(static_cast<unsigned char>(k[i]) ^ 0x5c);
    }
    return sha256(outer + sha256(inner + message));
}

std::string toHex(const std::string& bytes) {
    static const char* digits = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (unsigned char c : bytes) { out.push_back(digits[c >> 4]); out.push_back(digits[c & 0x0F]); }
    return out;
}

bool constantTimeEquals(const std::string& a, const std::string& b) {
    unsigned char diff = static_cast<unsigned char>(a.size() != b.size());
    const std::size_t n = a.size() < b.size() ? a.size() : b.size();
    for (std::size_t i = 0; i < n; ++i) diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    return diff == 0;
}

} // namespace campus_football::crypto
