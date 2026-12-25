#include "doc/sha256.hpp"

#include <cstring>

namespace esquisse {
namespace {

constexpr std::uint32_t kRoundConstants[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
    0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
    0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
    0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

inline std::uint32_t rotr(std::uint32_t x, std::uint32_t n) noexcept {
    return (x >> n) | (x << (32u - n));
}

inline std::uint32_t ch(std::uint32_t x, std::uint32_t y, std::uint32_t z) noexcept {
    return (x & y) ^ (~x & z);
}

inline std::uint32_t maj(std::uint32_t x, std::uint32_t y, std::uint32_t z) noexcept {
    return (x & y) ^ (x & z) ^ (y & z);
}

inline std::uint32_t bigSig0(std::uint32_t x) noexcept {
    return rotr(x, 2u) ^ rotr(x, 13u) ^ rotr(x, 22u);
}

inline std::uint32_t bigSig1(std::uint32_t x) noexcept {
    return rotr(x, 6u) ^ rotr(x, 11u) ^ rotr(x, 25u);
}

inline std::uint32_t smallSig0(std::uint32_t x) noexcept {
    return rotr(x, 7u) ^ rotr(x, 18u) ^ (x >> 3u);
}

inline std::uint32_t smallSig1(std::uint32_t x) noexcept {
    return rotr(x, 17u) ^ rotr(x, 19u) ^ (x >> 10u);
}

inline int hexValue(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

} // namespace

Sha256::Sha256() noexcept {
    reset();
}

void Sha256::reset() noexcept {
    state_[0] = 0x6a09e667u;
    state_[1] = 0xbb67ae85u;
    state_[2] = 0x3c6ef372u;
    state_[3] = 0xa54ff53au;
    state_[4] = 0x510e527fu;
    state_[5] = 0x9b05688cu;
    state_[6] = 0x1f83d9abu;
    state_[7] = 0x5be0cd19u;
    bitCount_ = 0;
    bufLen_ = 0;
}

void Sha256::transform(const std::uint8_t block[64]) noexcept {
    std::uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
        w[i] = (static_cast<std::uint32_t>(block[i * 4]) << 24u) |
               (static_cast<std::uint32_t>(block[i * 4 + 1]) << 16u) |
               (static_cast<std::uint32_t>(block[i * 4 + 2]) << 8u) |
               static_cast<std::uint32_t>(block[i * 4 + 3]);
    }
    for (int i = 16; i < 64; ++i) {
        w[i] = smallSig1(w[i - 2]) + w[i - 7] + smallSig0(w[i - 15]) + w[i - 16];
    }

    std::uint32_t a = state_[0];
    std::uint32_t b = state_[1];
    std::uint32_t c = state_[2];
    std::uint32_t d = state_[3];
    std::uint32_t e = state_[4];
    std::uint32_t f = state_[5];
    std::uint32_t g = state_[6];
    std::uint32_t h = state_[7];

    for (int i = 0; i < 64; ++i) {
        const std::uint32_t t1 = h + bigSig1(e) + ch(e, f, g) + kRoundConstants[i] + w[i];
        const std::uint32_t t2 = bigSig0(a) + maj(a, b, c);
        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }

    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
    state_[4] += e;
    state_[5] += f;
    state_[6] += g;
    state_[7] += h;
}

void Sha256::update(const void* data, std::size_t len) noexcept {
    if (data == nullptr || len == 0) {
        return;
    }
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    bitCount_ += static_cast<std::uint64_t>(len) * 8u;

    if (bufLen_ > 0) {
        const std::size_t space = 64u - bufLen_;
        const std::size_t copy = len < space ? len : space;
        std::memcpy(buf_ + bufLen_, bytes, copy);
        bufLen_ += copy;
        bytes += copy;
        len -= copy;
        if (bufLen_ == 64u) {
            transform(buf_);
            bufLen_ = 0;
        }
    }

    while (len >= 64u) {
        transform(bytes);
        bytes += 64u;
        len -= 64u;
    }

    if (len > 0) {
        std::memcpy(buf_, bytes, len);
        bufLen_ = len;
    }
}

void Sha256::updateU8(std::uint8_t v) noexcept {
    update(&v, 1u);
}

void Sha256::updateU16Le(std::uint16_t v) noexcept {
    const std::uint8_t b[2] = {
        static_cast<std::uint8_t>(v & 0xffu),
        static_cast<std::uint8_t>((v >> 8u) & 0xffu),
    };
    update(b, 2u);
}

void Sha256::updateU32Le(std::uint32_t v) noexcept {
    const std::uint8_t b[4] = {
        static_cast<std::uint8_t>(v & 0xffu),
        static_cast<std::uint8_t>((v >> 8u) & 0xffu),
        static_cast<std::uint8_t>((v >> 16u) & 0xffu),
        static_cast<std::uint8_t>((v >> 24u) & 0xffu),
    };
    update(b, 4u);
}

void Sha256::updateU64Le(std::uint64_t v) noexcept {
    const std::uint8_t b[8] = {
        static_cast<std::uint8_t>(v & 0xffu),
        static_cast<std::uint8_t>((v >> 8u) & 0xffu),
        static_cast<std::uint8_t>((v >> 16u) & 0xffu),
        static_cast<std::uint8_t>((v >> 24u) & 0xffu),
        static_cast<std::uint8_t>((v >> 32u) & 0xffu),
        static_cast<std::uint8_t>((v >> 40u) & 0xffu),
        static_cast<std::uint8_t>((v >> 48u) & 0xffu),
        static_cast<std::uint8_t>((v >> 56u) & 0xffu),
    };
    update(b, 8u);
}

void Sha256::finalize(std::uint8_t out[32]) noexcept {
    const std::uint64_t bits = bitCount_;
    buf_[bufLen_++] = 0x80u;
    if (bufLen_ > 56u) {
        std::memset(buf_ + bufLen_, 0, 64u - bufLen_);
        transform(buf_);
        bufLen_ = 0;
    }
    std::memset(buf_ + bufLen_, 0, 56u - bufLen_);
    for (int i = 0; i < 8; ++i) {
        buf_[56 + i] = static_cast<std::uint8_t>((bits >> (56 - i * 8)) & 0xffu);
    }
    transform(buf_);

    for (int i = 0; i < 8; ++i) {
        out[i * 4]     = static_cast<std::uint8_t>((state_[i] >> 24u) & 0xffu);
        out[i * 4 + 1] = static_cast<std::uint8_t>((state_[i] >> 16u) & 0xffu);
        out[i * 4 + 2] = static_cast<std::uint8_t>((state_[i] >> 8u) & 0xffu);
        out[i * 4 + 3] = static_cast<std::uint8_t>(state_[i] & 0xffu);
    }
    reset();
}

Digest256 Sha256::finalize() noexcept {
    Digest256 out{};
    finalize(out.data());
    return out;
}

Digest256 Sha256::hash(const void* data, std::size_t len) noexcept {
    Sha256 h;
    h.update(data, len);
    return h.finalize();
}

Digest256 Sha256::hash(std::string_view s) noexcept {
    return hash(s.data(), s.size());
}

std::string Sha256::toHex(const std::uint8_t digest[32]) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out(64u, '0');
    for (std::size_t i = 0; i < 32u; ++i) {
        out[i * 2u]      = kHex[(digest[i] >> 4u) & 0x0fu];
        out[i * 2u + 1u] = kHex[digest[i] & 0x0fu];
    }
    return out;
}

std::string Sha256::toHex(const Digest256& digest) {
    return toHex(digest.data());
}

bool Sha256::fromHex(std::string_view hex, Digest256& out) noexcept {
    if (hex.size() != 64u) {
        return false;
    }
    for (std::size_t i = 0; i < 32u; ++i) {
        const int hi = hexValue(hex[i * 2u]);
        const int lo = hexValue(hex[i * 2u + 1u]);
        if (hi < 0 || lo < 0) {
            return false;
        }
        out[i] = static_cast<std::uint8_t>((hi << 4) | lo);
    }
    return true;
}

bool Sha256::constantTimeEqual(const Digest256& a, const Digest256& b) noexcept {
    std::uint8_t diff = 0;
    for (std::size_t i = 0; i < 32u; ++i) {
        diff |= static_cast<std::uint8_t>(a[i] ^ b[i]);
    }
    return diff == 0;
}

} // namespace esquisse
