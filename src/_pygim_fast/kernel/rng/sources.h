#pragma once
// kernel/rng/sources.h — the ways random numbers leave the engine, each a strategy over the same
// xoshiro256++ lanes: one engine with any number of strategies.
//
//   per_thread_table   fresh numbers for ids: each thread its own table of 1024 numbers, filled
//                      four lanes at a time, its lanes seeded from the system; no lock and nothing
//                      shared on the way to a number; a forked child seeds again. The default.
//   per_thread_direct  the same, made one at a time from one generator, with no table.
//   seeded_blocks      the numbers a seed gives, in order: a caller's buffer filled in blocks of
//                      2^18 numbers, each block its own sixteen lanes derived from the seed and the
//                      block, so any number of threads gives the same buffer.
//
// Fresh numbers are never repeatable and carry no seed; seeded numbers always are. Measured as they
// ship (docs/design/studies/2026-12-20T1410Z-shipped-id-engine/): one 128-bit id 7.2 ns from the
// table and 5.6 made directly, a packed one 1.5 against 2.1; a seeded fill 0.33 ns a number in cache.
//
//   std::uint64_t words[2];
//   pygim::rng::fresh::take(words);                       // two fresh numbers, this thread's
//   pygim::rng::seeded_blocks r(42); r.fill(buffer, 8);   // the seed's numbers, on 8 threads

#include <algorithm>
#include <array>
#include <atomic>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <random>
#include <span>
#include <thread>
#include <vector>

#include "../platform/process.h"
#include "lanes.h"
#include "xoshiro.h"

namespace pygim::rng {

/// One generator's whole state read from the system: 256 bits, so two processes that draw from
/// the system share nothing to collide on. std::random_device is the system's source on every
/// system pygim builds for.
[[nodiscard]] inline xoshiro256pp from_system() {
    std::random_device rd;
    xoshiro256pp g;
    for (auto& w : g.s) w = (static_cast<std::uint64_t>(rd()) << 32) | rd();
    if ((g.s[0] | g.s[1] | g.s[2] | g.s[3]) == 0) g.s[0] = golden;
    return g;
}

/// A fork's count: a child bumps it, so a thread whose numbers predate it seeds again and never
/// hands out its parent's next numbers. Read once a call, written only in a forked child.
namespace detail {
inline std::atomic<std::uint64_t> forks{0};
inline void after_fork_in_child() noexcept { forks.fetch_add(1, std::memory_order_relaxed); }
/// A count no fork reaches: that of numbers not seeded yet, or good for one call only.
inline constexpr std::uint64_t never = ~std::uint64_t{0};
/// The count of a seeding done now. It sets the hook, once a process; where the system had no memory
/// for it a fork goes uncounted, so the count is `never` and every call seeds again: slower, and
/// still nothing a forked child shares with its parent.
[[nodiscard]] inline std::uint64_t forks_now() noexcept {
    static const bool counted = platform::native_process::at_fork(nullptr, nullptr, &after_fork_in_child);
    return counted ? forks.load(std::memory_order_relaxed) : never;
}
}  // namespace detail

/// A strategy that hands out fresh numbers: `S::take(out)` fills `out` from the calling thread.
template <class S>
concept fresh_numbers = requires(std::span<std::uint64_t> out) { S::take(out); };

/// Fresh numbers from a table per thread, refilled `Lanes` lanes at a time.
template <std::size_t Lanes = 4, std::size_t Size = 1024>
struct per_thread_table {
    static_assert(Size % Lanes == 0 && Size >= 2 * Lanes);

    static void take(std::span<std::uint64_t> out) {
        state& t = mine();
        if (t.forks != detail::forks.load(std::memory_order_relaxed)) [[unlikely]] t.seed();
        std::size_t done = 0;
        while (done < out.size()) {
            if (t.next == Size) [[unlikely]] t.refill();
            const std::size_t k = std::min(Size - t.next, out.size() - done);
            std::memcpy(out.data() + done, t.table.data() + t.next, k * sizeof(std::uint64_t));
            t.next += k;
            done += k;
        }
    }

private:
    struct state {
        lanes<Lanes> l;
        std::array<std::uint64_t, Size> table;
        std::size_t next = Size;
        std::uint64_t forks = detail::never;
        void seed() {
            for (auto& g : l.s) g = from_system();
            l.next_lane = 0;
            next = Size;   // a table made before a fork is the parent's: drop it
            forks = detail::forks_now();
        }
        void refill() noexcept { l.fill(table.data(), Size); next = 0; }
    };
    // On the heap: a thread_local this large cannot use the initial-exec TLS model.
    static state& mine() {
        thread_local std::unique_ptr<state> t;
        if (!t) [[unlikely]] t = std::make_unique<state>();
        return *t;
    }
};

/// Fresh numbers made one at a time from the thread's own generator, with no table.
struct per_thread_direct {
    static void take(std::span<std::uint64_t> out) {
        thread_local state t;
        if (t.forks != detail::forks.load(std::memory_order_relaxed)) [[unlikely]] t.seed();
        for (auto& w : out) w = t.g.next();
    }

private:
    struct state {
        xoshiro256pp g{};
        std::uint64_t forks = detail::never;
        void seed() {
            g = from_system();
            forks = detail::forks_now();
        }
    };
};

/// The strategy ids use.
using fresh = per_thread_table<>;

static_assert(fresh_numbers<per_thread_table<>> && fresh_numbers<per_thread_table<16, 256>> &&
              fresh_numbers<per_thread_direct>);

/// The numbers a seed gives, in order, from any number of threads. Number p of the sequence is in
/// block p / block_size, which has lanes of its own derived from the seed and the block; so a
/// block can be made without the ones before it, and splitting the work changes nothing.
class seeded_blocks {
public:
    static constexpr std::size_t lane_count = 16;
    static constexpr std::size_t block_size = std::size_t{1} << 18;   // 2 MiB of numbers

    explicit seeded_blocks(std::uint64_t seed) noexcept : m_seed(seed), m_current(block_lanes(0)) {}

    [[nodiscard]] std::uint64_t seed() const noexcept { return m_seed; }
    /// How many numbers have been handed out.
    [[nodiscard]] std::uint64_t position() const noexcept { return m_position; }

    /// The next `out.size()` numbers, on this thread.
    void fill(std::span<std::uint64_t> out) noexcept { fill(out, 1); }

    /// The next `out.size()` numbers, the whole blocks among them shared by up to `threads`
    /// threads: the same numbers whatever `threads` is.
    void fill(std::span<std::uint64_t> out, unsigned threads) {
        std::size_t done = 0;
        // The rest of the block under way, from its live lanes.
        const std::size_t into = static_cast<std::size_t>(m_position % block_size);
        if (into != 0 || out.size() < block_size) {
            const std::size_t k = std::min(block_size - into, out.size());
            m_current.fill(out.data(), k);
            done = k;
            advance(k);
        }
        // Whole blocks, each from its own lanes.
        const std::size_t whole = (out.size() - done) / block_size;
        if (whole != 0) {
            const std::uint64_t first = m_position / block_size;
            std::uint64_t* base = out.data() + done;
            auto run = [this, first, base](std::size_t b0, std::size_t b1) noexcept {
                for (std::size_t b = b0; b < b1; ++b) {
                    lanes<lane_count> l = block_lanes(first + b);
                    l.fill(base + b * block_size, block_size);
                }
            };
            const std::size_t n = std::clamp<std::size_t>(threads, 1, whole);
            if (n == 1) {
                run(0, whole);
            } else {
                std::vector<std::thread> workers;
                struct joiner {   // a spawn that throws joins the started workers, never terminates
                    std::vector<std::thread>& ts;
                    ~joiner() { for (auto& t : ts) if (t.joinable()) t.join(); }
                } join_all{workers};
                workers.reserve(n - 1);
                const std::size_t per = whole / n, extra = whole % n;
                std::size_t at = 0;
                for (std::size_t t = 0; t + 1 < n; ++t) {
                    const std::size_t count = per + (t < extra ? 1 : 0);
                    workers.emplace_back(run, at, at + count);
                    at += count;
                }
                run(at, whole);   // the caller takes the last share
            }
            done += whole * block_size;
            advance(whole * block_size);
        }
        // The start of the next block.
        if (done < out.size()) {
            const std::size_t k = out.size() - done;
            m_current.fill(out.data() + done, k);
            advance(k);
        }
    }

private:
    [[nodiscard]] lanes<lane_count> block_lanes(std::uint64_t block) const noexcept {
        return lanes<lane_count>::from_seed(m_seed, block * lane_count);
    }
    /// Moves the position on by `k`; at a block's end the live lanes become the next block's.
    void advance(std::size_t k) noexcept {
        const std::uint64_t before = m_position / block_size;
        m_position += k;
        const std::uint64_t now = m_position / block_size;
        if (now != before) m_current = block_lanes(now);
    }

    std::uint64_t m_seed;
    std::uint64_t m_position = 0;
    lanes<lane_count> m_current;
};

}  // namespace pygim::rng
