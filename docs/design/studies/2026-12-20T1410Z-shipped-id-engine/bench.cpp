// The id engine timed from the headers pygim ships, as a Python module built with the extension's own
// flags, so a thread_local costs here what it costs in pygim.utils. measure.py builds and drives it.
//
// Four ways to a fresh number. The first two ship, the others are candidates:
//   table     rng::per_thread_table<>, the default
//   direct    rng::per_thread_direct, one stream and no table
//   fixed     the table, where an array, whose size the compiler knows, skips the copy loop: a uuid
//   streams   the table's four streams with no table between them and the caller
//
// A native time runs from the start signal to the last thread's finish. Starting the threads and
// seeding them, which the first call does, stay outside it.

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include <pthread.h>
#include <sched.h>

#include <pybind11/pybind11.h>

#include "core/primitives/ids.h"
#include "kernel/rng/sources.h"

namespace py = pybind11;
namespace rng = pygim::rng;
using pygim::primitives::id;
using pygim::primitives::uuid;
using numbers = std::span<std::uint64_t>;
using clk = std::chrono::steady_clock;

std::uint64_t forks() { return rng::detail::forks.load(std::memory_order_relaxed); }

struct fixed {
    template <std::size_t N> static void take(std::uint64_t (&out)[N]) {
        state& t = mine();
        if (t.forks != forks() || N > 1024 - t.next) [[unlikely]] return take(numbers(out));
        std::memcpy(out, t.table.data() + t.next, sizeof out);
        t.next += N;
    }
    static void take(numbers out) {
        state& t = mine();
        if (t.forks != forks()) [[unlikely]] t.seed();
        std::size_t done = 0;
        while (done < out.size()) {
            if (t.next == 1024) [[unlikely]] t.refill();
            const std::size_t k = std::min(1024 - t.next, out.size() - done);
            std::memcpy(out.data() + done, t.table.data() + t.next, k * sizeof(std::uint64_t));
            t.next += k;
            done += k;
        }
    }
    struct state {
        rng::lanes<4> l;
        std::array<std::uint64_t, 1024> table;
        std::size_t next = 1024;
        std::uint64_t forks = rng::detail::never;
        void seed() {
            for (auto& g : l.s) g = rng::from_system();
            l.next_lane = 0;
            next = 1024;
            forks = rng::detail::forks_now();
        }
        void refill() noexcept { l.fill(table.data(), 1024); next = 0; }
    };
    static state& mine() {
        thread_local std::unique_ptr<state> t;
        if (!t) [[unlikely]] t = std::make_unique<state>();
        return *t;
    }
};
struct streams {
    static void take(numbers out) {
        thread_local state t;
        if (t.forks != forks()) [[unlikely]] t.seed();
        if (out.size() < 8) t.l.fill_scalar(out.data(), out.size());
        else t.l.fill(out.data(), out.size());
    }
    struct state {
        rng::lanes<4> l{};
        std::uint64_t forks = rng::detail::never;
        void seed() {
            for (auto& g : l.s) g = rng::from_system();
            l.next_lane = 0;
            forks = rng::detail::forks_now();
        }
    };
};
struct none { static void take(numbers out) { for (auto& w : out) w = 1; } };   // what an object costs without a number

void pin(int k, int threads) {   // a core each up to eight threads, then both threads of every core
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(threads <= 8 ? 2 * k : k, &set);
    pthread_setaffinity_np(pthread_self(), sizeof set, &set);
}
template <class Body>   // body(thread, warming up) returns a value the compiler must keep
double timed(int threads, Body body) {
    std::atomic<int> ready{0};
    std::atomic<bool> go{false};
    std::atomic<std::uint64_t> kept{0};
    std::vector<clk::time_point> finish(threads);
    std::vector<std::thread> crew;
    for (int k = 0; k < threads; ++k) crew.emplace_back([&, k] {
        pin(k, threads);
        body(k, true);
        ready++;
        while (!go.load(std::memory_order_acquire)) {}
        kept ^= body(k, false);
        finish[k] = clk::now();
    });
    while (ready.load() != threads) {}
    const auto start = clk::now();
    go.store(true, std::memory_order_release);
    for (auto& t : crew) t.join();
    return std::chrono::duration<double, std::nano>(*std::max_element(finish.begin(), finish.end()) - start).count();
}

template <class S> [[gnu::noinline]] uuid one_uuid() { return uuid::make<S>(); }
template <class S> [[gnu::noinline]] id one_id(std::size_t bits) { return id::make<S>(bits); }

/// `ids` ids over all threads, each from a call of its own, as an object's making is.
template <class S> double one_at_a_time(int threads, std::size_t ids, int bits) {
    return timed(threads, [=](int, bool warming) {
        std::uint64_t kept = 0;
        for (std::size_t i = 0; i < (warming ? 1 : ids / threads); ++i) {
            if (bits == 128) { const uuid u = one_uuid<S>(); kept ^= u.hi() + u.lo(); }
            else { const id u = one_id<S>(bits); kept ^= u.words().front() + u.words().back(); }
            asm volatile("" : "+r"(kept));
        }
        return kept;
    });
}
/// The loop into=bytes runs (utils/ids_adapter.h's write_fresh and Uuid's shape), over any source.
template <class S> void pack(std::uint8_t* out, std::size_t ids) {
    std::uint64_t w[512];
    for (std::size_t done = 0; done < 2 * ids;) {
        const std::size_t k = std::min<std::size_t>(512, 2 * ids - done);
        S::take(numbers(w, k));
        for (std::size_t i = 0; i < k; i += 2) {
            const uuid u = uuid::from_words(w[i], w[i + 1]).as_version_4();
            w[i] = u.hi();
            w[i + 1] = u.lo();
        }
        for (std::size_t i = 0; i < k; ++i) {
            const std::uint64_t be = std::byteswap(w[i]);
            std::memcpy(out + 8 * (done + i), &be, 8);
        }
        done += k;
    }
}
/// `ids` packed ids over all threads, each thread over and over into 256 KiB of its own.
template <class S> double packed(int threads, std::size_t ids, int) {
    constexpr std::size_t room = (1 << 18) / 16;
    std::vector<std::vector<std::uint8_t>> out(threads, std::vector<std::uint8_t>(16 * room, 1));
    return timed(threads, [&](int k, bool warming) {
        for (std::size_t done = 0, all = warming ? 1 : ids / threads; done < all; done += room) pack<S>(out[k].data(), std::min(room, all - done));
        return std::uint64_t{out[k][7]};
    });
}
/// `all` numbers into one buffer of 1024, over and over: the loop per_thread_direct ships, or lanes' own.
double fill(const std::string& way, std::size_t all) {
    std::vector<std::uint64_t> buffer(1024);
    auto four = rng::lanes<4>::from_seed(7);
    auto sixteen = rng::lanes<16>::from_seed(7);
    rng::per_thread_direct::take(buffer);
    const auto start = clk::now();
    for (std::size_t done = 0; done < all; done += buffer.size()) {
        if (way == "one stream") rng::per_thread_direct::take(buffer);
        else if (way == "four, one at a time") four.fill_scalar(buffer.data(), buffer.size());
        else if (way == "four at once") four.fill(buffer.data(), buffer.size());
        else sixteen.fill(buffer.data(), buffer.size());
        asm volatile("" : : "r"(buffer.data()) : "memory");
    }
    return std::chrono::duration<double, std::nano>(clk::now() - start).count();
}
/// One request of `ids` ids, its memory new from the system as a bytes object's is, split over `threads`.
double split(int threads, std::size_t ids) {
    auto* out = static_cast<std::uint8_t*>(std::aligned_alloc(4096, (16 * ids + 4095) / 4096 * 4096));
    const double ns = timed(threads, [&](int k, bool warming) {
        std::uint8_t one[16];
        if (warming) pack<rng::fresh>(one, 1);
        else pack<rng::fresh>(out + 16 * (ids * k / threads), ids * (k + 1) / threads - ids * k / threads);
        return std::uint64_t{warming ? one[0] : out[0]};
    });
    std::free(out);
    return ns;
}
/// rng::seeded_blocks's fill as it ships, the threads it starts included, into memory in use already.
double seeded(int threads, std::size_t words) {
    static std::vector<std::uint64_t> out;
    if (out.size() != words) out.assign(words, 1);
    rng::seeded_blocks source(7);
    const auto start = clk::now();
    source.fill(out, static_cast<unsigned>(threads));
    return std::chrono::duration<double, std::nano>(clk::now() - start).count();
}
double start_and_join(int threads) {
    const auto start = clk::now();
    std::vector<std::thread> crew;
    for (int k = 0; k < threads; ++k) crew.emplace_back([] {});
    for (auto& t : crew) t.join();
    return std::chrono::duration<double, std::nano>(clk::now() - start).count();
}

/// `n` packed ids as bytes: the GIL kept, or let go of and taken back after every `piece` bytes.
py::bytes pack_bytes(py::ssize_t n, std::size_t piece) {
    const std::size_t size = 16 * static_cast<std::size_t>(n);
    auto out = py::reinterpret_steal<py::bytes>(PyBytes_FromStringAndSize(nullptr, static_cast<py::ssize_t>(size)));
    auto* to = reinterpret_cast<std::uint8_t*>(PyBytes_AS_STRING(out.ptr()));
    if (piece == 0) {
        pack<rng::fresh>(to, n);
        return out;
    }
    for (std::size_t at = 0; at < size; at += piece) {
        {
            const py::gil_scoped_release others_run;
            pack<rng::fresh>(to + at, std::min(piece, size - at) / 16);
        }
        if (PyErr_CheckSignals() != 0) throw py::error_already_set();
    }
    return out;
}

template <class S> struct object { uuid u; };
template <class S> void object_of(py::module_& m, const char* name) {
    py::class_<object<S>>(m, name, py::module_local()).def(py::init([] { return object<S>{uuid::make<S>()}; }));
}

PYBIND11_MODULE(IDBENCH, m) {   // a name for each layout it is built in
    using timing = double (*)(int, std::size_t, int);
    auto each_way = [&m](const char* name, timing table, timing direct, timing fixed_, timing streams_) {
        m.def(name, [=](const std::string& way, int threads, std::size_t ids, int bits) {
            const timing f = way == "table" ? table : way == "direct" ? direct : way == "fixed" ? fixed_ : streams_;
            return f(threads, ids, bits);
        }, py::call_guard<py::gil_scoped_release>());
    };
    each_way("one_at_a_time", one_at_a_time<rng::fresh>, one_at_a_time<rng::per_thread_direct>, one_at_a_time<fixed>, one_at_a_time<streams>);
    each_way("packed", packed<rng::fresh>, packed<rng::per_thread_direct>, packed<fixed>, packed<streams>);
    m.def("fill", &fill, py::call_guard<py::gil_scoped_release>());
    m.def("split", &split, py::call_guard<py::gil_scoped_release>());
    m.def("seeded", &seeded, py::call_guard<py::gil_scoped_release>());
    m.def("start_and_join", &start_and_join, py::call_guard<py::gil_scoped_release>());
    m.def("pack_bytes", &pack_bytes);
    object_of<none>(m, "NoNumber");
    object_of<rng::fresh>(m, "Table");
    object_of<rng::per_thread_direct>(m, "Direct");
    object_of<fixed>(m, "Fixed");
    object_of<streams>(m, "Streams");
}
