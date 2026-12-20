#pragma once
// kernel/rng/lanes.h — several xoshiro256++ generators side by side, filling a buffer in turn:
// number i comes from lane i % Lanes. With AVX2 one instruction steps four lanes at once, so a
// buffer fills about 2.6 times faster than from one generator (0.27 against 0.69 ns a number,
// docs/design/studies/2026-12-20T1410Z-shipped-id-engine/); without it, the same lanes step one at a
// time (1.50 ns) and give the same numbers, bit for bit. Which path runs is decided once, by the CPU.
//
// The choice is between two complete implementations of one function, by the processor's
// architecture and the compiler's way of asking for AVX2: build portability, not a system's rules.
//
//   pygim::rng::lanes<4> l{{derive_stream(seed, 0), derive_stream(seed, 1), ...}};
//   l.fill(out, n);             // out[i] from lane (start + i) % 4

#include <array>
#include <cstddef>
#include <cstdint>

#include "xoshiro.h"

#if defined(__x86_64__) || defined(_M_X64)
#define PYGIM_RNG_X86 1
#include <immintrin.h>
#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#define PYGIM_RNG_AVX2_FN   // MSVC compiles AVX2 intrinsics in any function
#else
#define PYGIM_RNG_AVX2_FN __attribute__((target("avx2")))
#endif
#endif

namespace pygim::rng {

/// Whether this CPU runs AVX2 (and the system saves its registers), asked once.
[[nodiscard]] inline bool cpu_has_avx2() noexcept {
#if defined(PYGIM_RNG_X86) && defined(_MSC_VER) && !defined(__clang__)
    static const bool has = [] {
        int r[4];
        __cpuid(r, 1);
        const bool os_saves_ymm = (r[2] & (1 << 27)) && (r[2] & (1 << 28)) && ((_xgetbv(0) & 6) == 6);
        __cpuidex(r, 7, 0);
        return os_saves_ymm && (r[1] & (1 << 5));
    }();
    return has;
#elif defined(PYGIM_RNG_X86)
    static const bool has = __builtin_cpu_supports("avx2") != 0;
    return has;
#else
    return false;
#endif
}

template <std::size_t Lanes>
struct lanes {
    static_assert(Lanes >= 1);
    std::array<xoshiro256pp, Lanes> s{};
    std::size_t next_lane = 0;   ///< the lane the next number comes from

    /// Lanes from `seed`, stream `first_stream` onwards.
    [[nodiscard]] static constexpr lanes from_seed(std::uint64_t seed, std::uint64_t first_stream = 0) noexcept {
        lanes l{};
        for (std::size_t k = 0; k < Lanes; ++k) l.s[k] = derive_stream(seed, first_stream + k);
        return l;
    }

    /// `n` numbers into `out`, one lane at a time: the reference every faster path equals.
    constexpr void fill_scalar(std::uint64_t* out, std::size_t n) noexcept {
        for (std::size_t i = 0; i < n; ++i) {
            out[i] = s[next_lane].next();
            next_lane = next_lane + 1 == Lanes ? 0 : next_lane + 1;
        }
    }

    /// `n` numbers into `out`: the same numbers as fill_scalar, four lanes a step where the CPU can.
    void fill(std::uint64_t* out, std::size_t n) noexcept {
#if defined(PYGIM_RNG_X86)
        if constexpr (Lanes % 4 == 0) {
            if (cpu_has_avx2() && n >= 2 * Lanes) {
                std::size_t head = (Lanes - next_lane) % Lanes;   // one lane at a time up to lane 0
                fill_scalar(out, head);
                const std::size_t rows = (n - head) / Lanes;
                fill_rows_avx2(out + head, rows);
                fill_scalar(out + head + rows * Lanes, n - head - rows * Lanes);
                return;
            }
        }
#endif
        fill_scalar(out, n);
    }

private:
#if defined(PYGIM_RNG_X86)
    PYGIM_RNG_AVX2_FN static __m256i rotl(__m256i x, int k) noexcept {
        return _mm256_or_si256(_mm256_slli_epi64(x, k), _mm256_srli_epi64(x, 64 - k));
    }
    /// `rows` rows of Lanes numbers, lane 0 first in each; requires next_lane == 0, keeps it so.
    PYGIM_RNG_AVX2_FN void fill_rows_avx2(std::uint64_t* out, std::size_t rows) noexcept {
        constexpr std::size_t groups = Lanes / 4;
        for (std::size_t g = 0; g < groups; ++g) {
            const xoshiro256pp* l = &s[4 * g];
            __m256i s0 = _mm256_set_epi64x(static_cast<long long>(l[3].s[0]), static_cast<long long>(l[2].s[0]), static_cast<long long>(l[1].s[0]), static_cast<long long>(l[0].s[0]));
            __m256i s1 = _mm256_set_epi64x(static_cast<long long>(l[3].s[1]), static_cast<long long>(l[2].s[1]), static_cast<long long>(l[1].s[1]), static_cast<long long>(l[0].s[1]));
            __m256i s2 = _mm256_set_epi64x(static_cast<long long>(l[3].s[2]), static_cast<long long>(l[2].s[2]), static_cast<long long>(l[1].s[2]), static_cast<long long>(l[0].s[2]));
            __m256i s3 = _mm256_set_epi64x(static_cast<long long>(l[3].s[3]), static_cast<long long>(l[2].s[3]), static_cast<long long>(l[1].s[3]), static_cast<long long>(l[0].s[3]));
            std::uint64_t* dst = out + 4 * g;
            for (std::size_t r = 0; r < rows; ++r, dst += Lanes) {
                const __m256i result = _mm256_add_epi64(rotl(_mm256_add_epi64(s0, s3), 23), s0);
                const __m256i t = _mm256_slli_epi64(s1, 17);
                s2 = _mm256_xor_si256(s2, s0);
                s3 = _mm256_xor_si256(s3, s1);
                s1 = _mm256_xor_si256(s1, s2);
                s0 = _mm256_xor_si256(s0, s3);
                s2 = _mm256_xor_si256(s2, t);
                s3 = rotl(s3, 45);
                _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst), result);
            }
            alignas(32) std::uint64_t w[4][4];
            _mm256_store_si256(reinterpret_cast<__m256i*>(w[0]), s0);
            _mm256_store_si256(reinterpret_cast<__m256i*>(w[1]), s1);
            _mm256_store_si256(reinterpret_cast<__m256i*>(w[2]), s2);
            _mm256_store_si256(reinterpret_cast<__m256i*>(w[3]), s3);
            for (std::size_t lane = 0; lane < 4; ++lane)
                for (std::size_t k = 0; k < 4; ++k) s[4 * g + lane].s[k] = w[k][lane];
        }
    }
#endif
};

// Caller-shaped: the id table fills its words from four lanes, and two fills continue one sequence.
static_assert([] {
    auto a = lanes<4>::from_seed(1), b = lanes<4>::from_seed(1);
    std::uint64_t one[10]{}, two[10]{};
    a.fill_scalar(one, 3);
    a.fill_scalar(one + 3, 7);
    b.fill_scalar(two, 10);
    for (int i = 0; i < 10; ++i) if (one[i] != two[i]) return false;
    return one[0] != one[1];
}());

}  // namespace pygim::rng
