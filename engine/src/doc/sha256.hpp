#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace esquisse {

using Digest256 = std::array<std::uint8_t, 32>;

/// Implémentation SHA-256 (FIPS 180-4) sans allocation dynamique.
class Sha256 {
public:
    Sha256() noexcept;

    void reset() noexcept;
    void update(const void* data, std::size_t len) noexcept;
    void updateU8(std::uint8_t v) noexcept;
    void updateU16Le(std::uint16_t v) noexcept;
    void updateU32Le(std::uint32_t v) noexcept;
    void updateU64Le(std::uint64_t v) noexcept;

    /// Finalise le contexte dans `out` et remet l'état interne à zéro.
    void finalize(std::uint8_t out[32]) noexcept;
    Digest256 finalize() noexcept;

    static Digest256 hash(const void* data, std::size_t len) noexcept;
    static Digest256 hash(std::string_view s) noexcept;
    static std::string toHex(const std::uint8_t digest[32]);
    static std::string toHex(const Digest256& digest);
    static bool fromHex(std::string_view hex, Digest256& out) noexcept;
    static bool constantTimeEqual(const Digest256& a, const Digest256& b) noexcept;

private:
    void transform(const std::uint8_t block[64]) noexcept;

    std::uint32_t state_[8]{};
    std::uint64_t bitCount_ = 0;
    std::uint8_t buf_[64]{};
    std::size_t bufLen_ = 0;
};

} // namespace esquisse
