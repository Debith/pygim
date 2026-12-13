#pragma once
// kernel/rng/xoshiro.h — the engine every random number in pygim comes from: xoshiro256++
// (Blackman and Vigna, 2019), and SplitMix64 to derive its states from a seed. Kernel: the
// standard library only, never visible to Python; core/primitives' ids and datagen draw from it.
//
// A generator is four 64-bit words of state; each step mixes them with adds, shifts and xors and
// gives one 64-bit number. The all-zero state is the one it cannot leave, and no derivation here
// reaches it. Carried from branch core/rng (pygim.rng), whose known-answer vectors it keeps.
//
//   pygim::rng::xoshiro256pp g = pygim::rng::derive_stream(seed, 0);
//   std::uint64_t x = g.next();

#include <array>
#include <cstdint>

namespace pygim::rng {

inline constexpr std::uint64_t golden = 0x9e3779b97f4a7c15ULL;

/// SplitMix64's finaliser: a bijection on 64 bits that spreads every input bit over the output.
[[nodiscard]] constexpr std::uint64_t splitmix64_mix(std::uint64_t z) noexcept {
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

/// The n-th output of the SplitMix64 stream seeded with `x0`: a pure function of both.
[[nodiscard]] constexpr std::uint64_t splitmix64_at(std::uint64_t x0, std::uint64_t n) noexcept {
    return splitmix64_mix(x0 + (n + 1) * golden);
}

/// xoshiro256++: 256 bits of state, a period of 2^256 - 1, one 64-bit number a step.
struct xoshiro256pp {
    std::array<std::uint64_t, 4> s{};

    [[nodiscard]] static constexpr std::uint64_t rotl(std::uint64_t x, int k) noexcept {
        return (x << k) | (x >> (64 - k));
    }

    [[nodiscard]] constexpr std::uint64_t next() noexcept {
        const std::uint64_t result = rotl(s[0] + s[3], 23) + s[0];
        const std::uint64_t t = s[1] << 17;
        s[2] ^= s[0];
        s[3] ^= s[1];
        s[1] ^= s[2];
        s[0] ^= s[3];
        s[2] ^= t;
        s[3] = rotl(s[3], 45);
        return result;
    }

    friend constexpr bool operator==(const xoshiro256pp&, const xoshiro256pp&) = default;
};

/// Stream `stream`'s starting state for `seed`. The stream counter goes through a mix of its own
/// before it meets the seed: an additive window (mix(seed + counter * golden)) would let seeds a
/// multiple of 4 * golden apart share whole streams, merely re-laned.
[[nodiscard]] constexpr xoshiro256pp derive_stream(std::uint64_t seed, std::uint64_t stream) noexcept {
    xoshiro256pp g{};
    for (std::uint64_t k = 0; k < 4; ++k) {
        g.s[k] = splitmix64_mix(seed + splitmix64_mix((stream * 4 + k + 1) * golden));
    }
    // Unreachable (the mix is a bijection and its four inputs differ, so at most one word is
    // zero); kept so a change to the derivation cannot hand out the state the generator cannot leave.
    if ((g.s[0] | g.s[1] | g.s[2] | g.s[3]) == 0) g.s[0] = golden;
    return g;
}

/// The top 53 bits as a double in [0, 1), the mapping numpy uses.
[[nodiscard]] constexpr double unit_double(std::uint64_t x) noexcept {
    return static_cast<double>(x >> 11) * 0x1.0p-53;
}

// Caller-shaped: datagen draws a stream from its seed and reads numbers from it.
static_assert([] {
    xoshiro256pp g = derive_stream(42, 0);
    const std::uint64_t first = g.next();
    xoshiro256pp again = derive_stream(42, 0);
    return again.next() == first && derive_stream(42, 1) != derive_stream(42, 0) && unit_double(~0ULL) < 1.0;
}());

}  // namespace pygim::rng
