// Compile-time proofs for kernel/rng/ and core/primitives/ids.h.
//
// This TU is part of the utils extension's SOURCES (ext.utils.toml): it is compiled by every
// build, so a generator that drifts from its published numbers fails the build instead of a test
// run. The runtime half — AVX2 against the scalar path, threads, fork — is the "rng" parts of
// tests/static/threads_stress.cpp.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "../../src/_pygim_fast/core/primitives/ids.h"
#include "../../src/_pygim_fast/kernel/rng/lanes.h"
#include "../../src/_pygim_fast/kernel/rng/xoshiro.h"

namespace {

using pygim::rng::lanes;
using pygim::rng::splitmix64_at;
using pygim::rng::xoshiro256pp;

// xoshiro256++ from the state {1, 2, 3, 4}: the reference implementation's first ten outputs
// (Blackman and Vigna's xoshiro256plusplus.c).
consteval bool xoshiro_gives_the_reference_numbers() {
    xoshiro256pp g{{1, 2, 3, 4}};
    constexpr std::array<std::uint64_t, 10> expected = {
        41943041ULL, 58720359ULL, 3588806011781223ULL, 3591011842654386ULL, 9228616714210784205ULL,
        9973669472204895162ULL, 14011001112246962877ULL, 12406186145184390807ULL, 15849039046786891736ULL,
        10450023813501588000ULL};
    for (std::uint64_t want : expected)
        if (g.next() != want) return false;
    return true;
}
static_assert(xoshiro_gives_the_reference_numbers());

// SplitMix64 from 1477776061723855037: the reference implementation's first five outputs.
consteval bool splitmix_gives_the_reference_numbers() {
    constexpr std::array<std::uint64_t, 5> expected = {1985237415132408290ULL, 2979275885539914483ULL,
                                                       13511426838097143398ULL, 8488337342461049707ULL,
                                                       15141737807933549159ULL};
    for (std::uint64_t n = 0; n < expected.size(); ++n)
        if (splitmix64_at(1477776061723855037ULL, n) != expected[n]) return false;
    return true;
}
static_assert(splitmix_gives_the_reference_numbers());

// Four lanes deal their numbers round: number i is lane i % 4's, and a fill split in two
// continues the same sequence.
consteval bool lanes_deal_round_and_continue() {
    auto whole = lanes<4>::from_seed(7);
    auto split = lanes<4>::from_seed(7);
    std::array<std::uint64_t, 22> a{}, b{};
    whole.fill_scalar(a.data(), a.size());
    split.fill_scalar(b.data(), 5);
    split.fill_scalar(b.data() + 5, b.size() - 5);
    auto lane2 = pygim::rng::derive_stream(7, 2);
    (void)lane2.next();   // lane 2 dealt number 2; number 6 is its second
    return a == b && a[6] == lane2.next();
}
static_assert(lanes_deal_round_and_continue());

// A new id takes its words from its source of numbers: a version 4 uuid keeps its version and
// variant whatever the words were, and an id's words are the words, all of them.
struct all_ones {
    static constexpr void take(std::span<std::uint64_t> out) noexcept {
        for (auto& w : out) w = ~0ULL;
    }
};
static_assert(pygim::rng::fresh_numbers<all_ones>);
static_assert([] {
    const auto u = pygim::primitives::uuid::make<all_ones>();
    return u.version() == 4 && u.hi() == 0xffff'ffff'ffff'4fffULL && u.lo() == 0xbfff'ffff'ffff'ffffULL;
}());
static_assert([] {
    const auto i = pygim::primitives::id::make<all_ones>(1024);
    return i.bits() == 1024 && i.words().size() == 16 && i.words()[15] == ~0ULL;
}());

}  // namespace
