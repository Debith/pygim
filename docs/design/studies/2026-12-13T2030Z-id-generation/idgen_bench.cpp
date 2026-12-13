// How long one random id takes, made on the fly against taken from a table, and other ways.
// Each way hands out ids of W 64-bit words (2 = 128 bits, 4 = 256, 16 = 1024); a Uuid is W = 2 with
// the version and variant bits fixed. Time per id per thread: wall time / ids each thread took,
// best of REPS runs. "+work" puts about 50 ns of other work between ids, as making an object does.
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>
#include <immintrin.h>
#include <sys/random.h>

using u64 = std::uint64_t;
template <int W> using id = std::array<u64, W>;

static inline u64 rotl(u64 x, int k) { return (x << k) | (x >> (64 - k)); }
static void os_bytes(void* p, std::size_t n) {
    auto* c = static_cast<char*>(p);
    while (n) { ssize_t r = getrandom(c, n, 0); if (r > 0) { c += r; n -= r; } }
}
template <int W> static inline void fix_v4(id<W>& x) {          // what makes the first 128 bits a Uuid v4
    x[0] = (x[0] & 0xFFFFFFFFFFFF0FFFull) | 0x0000000000004000ull;
    x[1] = (x[1] & 0x3FFFFFFFFFFFFFFFull) | 0x8000000000000000ull;
}

struct xoshiro {                                              // xoshiro256++, the whole state from the OS
    u64 s[4];
    void seed() { os_bytes(s, sizeof s); }
    u64 next() {
        const u64 r = rotl(s[0] + s[3], 23) + s[0], t = s[1] << 17;
        s[2] ^= s[0]; s[3] ^= s[1]; s[1] ^= s[2]; s[0] ^= s[3]; s[2] ^= t; s[3] = rotl(s[3], 45);
        return r;
    }
};

// ---- the ways ----------------------------------------------------------------------------------
// 1. on the fly: the thread's own xoshiro256++, W calls per id.
template <int W> struct fly_xoshiro {
    static id<W> take() {
        thread_local xoshiro g = [] { xoshiro x; x.seed(); return x; }();
        id<W> r; for (auto& w : r) w = g.next(); fix_v4<W>(r); return r;
    }
};
// 2. a table per thread: B ids made at once by the thread's own xoshiro256++, then read one by one.
template <int W, int B> struct block_xoshiro {
    struct state { xoshiro g; std::array<id<W>, B> ids; int i = B; state() { g.seed(); } };
    // Out of line, and kept from GCC's SLP vectoriser: it packs each id's words into SSE registers,
    // which more than doubled this way's cost (7.1 against 3.5 ns per id, measured 2026-12-13).
    [[gnu::noinline, gnu::optimize("no-tree-slp-vectorize")]] static void refill(state* t) {
        xoshiro g = t->g;                                     // in registers: the block's stores cannot alias it
        for (auto& x : t->ids) { for (auto& w : x) w = g.next(); fix_v4<W>(x); }
        t->g = g; t->i = 0;
    }
    static id<W> take() {
        thread_local state* t = new state;                    // a pointer: a large thread_local block
        if (t->i == B) [[unlikely]] refill(t);                // cannot use the initial-exec TLS model
        return t->ids[t->i++];
    }
};
// 3. a table per thread filled four streams at a time with AVX2 (as core/rng does).
struct alignas(32) lanes { __m256i s0, s1, s2, s3; };
__attribute__((target("avx2"))) static inline __m256i vrotl(__m256i x, int k) {
    return _mm256_or_si256(_mm256_slli_epi64(x, k), _mm256_srli_epi64(x, 64 - k));
}
__attribute__((target("avx2"))) static void avx2_fill(lanes& g, u64* out, std::size_t n) {   // n % 4 == 0
    __m256i s0 = g.s0, s1 = g.s1, s2 = g.s2, s3 = g.s3;
    for (std::size_t i = 0; i < n; i += 4) {
        __m256i r = _mm256_add_epi64(vrotl(_mm256_add_epi64(s0, s3), 23), s0);
        __m256i t = _mm256_slli_epi64(s1, 17);
        s2 = _mm256_xor_si256(s2, s0); s3 = _mm256_xor_si256(s3, s1);
        s1 = _mm256_xor_si256(s1, s2); s0 = _mm256_xor_si256(s0, s3);
        s2 = _mm256_xor_si256(s2, t); s3 = vrotl(s3, 45);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(out + i), r);
    }
    g.s0 = s0; g.s1 = s1; g.s2 = s2; g.s3 = s3;
}
template <int W, int B> struct block_avx2 {
    struct state { lanes g; std::array<id<W>, B> ids; int i = B; state() { os_bytes(&g, sizeof g); } };
    static id<W> take() {
        thread_local state* t = new state;
        if (t->i == B) {
            avx2_fill(t->g, t->ids[0].data(), std::size_t(B) * W);
            for (auto& x : t->ids) fix_v4<W>(x);
            t->i = 0;
        }
        return t->ids[t->i++];
    }
};
// 4. on the fly by AES: a thread's counter encrypted under a key from the OS (AES-128, 10 rounds).
//    A bijection: one thread never repeats an id until its counter wraps.
struct aes_key { __m128i k[11]; };
template <int RC> __attribute__((target("aes,sse4.1"))) static inline __m128i kexp(__m128i k) {
    __m128i t = _mm_shuffle_epi32(_mm_aeskeygenassist_si128(k, RC), 0xff);
    k = _mm_xor_si128(k, _mm_slli_si128(k, 4)); k = _mm_xor_si128(k, _mm_slli_si128(k, 4));
    k = _mm_xor_si128(k, _mm_slli_si128(k, 4)); return _mm_xor_si128(k, t);
}
__attribute__((target("aes,sse4.1"))) static aes_key expand(__m128i k) {
    aes_key r; r.k[0] = k;
    r.k[1] = k = kexp<0x01>(k); r.k[2] = k = kexp<0x02>(k); r.k[3] = k = kexp<0x04>(k); r.k[4] = k = kexp<0x08>(k);
    r.k[5] = k = kexp<0x10>(k); r.k[6] = k = kexp<0x20>(k); r.k[7] = k = kexp<0x40>(k); r.k[8] = k = kexp<0x80>(k);
    r.k[9] = k = kexp<0x1b>(k); r.k[10] = kexp<0x36>(k); return r;
}
__attribute__((target("aes,sse4.1"))) static inline __m128i aes(const aes_key& key, __m128i b) {
    b = _mm_xor_si128(b, key.k[0]);
    for (int i = 1; i < 10; ++i) b = _mm_aesenc_si128(b, key.k[i]);
    return _mm_aesenclast_si128(b, key.k[10]);
}
template <int W> struct fly_aes {
    struct state { aes_key key; u64 ctr = 0; state() { __m128i k; os_bytes(&k, sizeof k); key = expand(k); } };
    __attribute__((target("aes,sse4.1"))) static id<W> take() {
        thread_local state t;
        id<W> r;
        for (int w = 0; w < W; w += 2) {
            __m128i b = aes(t.key, _mm_set_epi64x(0, static_cast<long long>(t.ctr++)));
            std::memcpy(&r[w], &b, 16);
        }
        fix_v4<W>(r); return r;
    }
};
// 5. on the fly, SplitMix64 over a thread's counter seeded from the OS.
template <int W> struct fly_splitmix {
    static id<W> take() {
        thread_local u64 x = [] { u64 s; os_bytes(&s, 8); return s; }();
        id<W> r;
        for (auto& w : r) { u64 z = (x += 0x9E3779B97F4A7C15ull); z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
                            z = (z ^ (z >> 27)) * 0x94D049BB133111EBull; w = z ^ (z >> 31); }
        fix_v4<W>(r); return r;
    }
};
// 6. on the fly, std::mt19937_64 per thread.
template <int W> struct fly_mt {
    static id<W> take() {
        thread_local std::mt19937_64 g = [] { u64 s; os_bytes(&s, 8); return std::mt19937_64(s); }();
        id<W> r; for (auto& w : r) w = g(); fix_v4<W>(r); return r;
    }
};
// 7. one generator for the process, behind a lock.
template <int W> struct shared_locked {
    static inline std::mutex m;
    static inline xoshiro g = [] { xoshiro x; x.seed(); return x; }();
    static id<W> take() { std::lock_guard l(m); id<W> r; for (auto& w : r) w = g.next(); fix_v4<W>(r); return r; }
};
// 8. one counter for the process with a random prefix: unique, not random.
template <int W> struct shared_counter {
    static inline std::atomic<u64> c{0};
    static inline u64 prefix = [] { u64 s; os_bytes(&s, 8); return s; }();
    static id<W> take() { id<W> r{}; r[0] = prefix; r[1] = c.fetch_add(1, std::memory_order_relaxed); fix_v4<W>(r); return r; }
};
// 9. the CPU's own generator, RDRAND, per word.
template <int W> struct fly_rdrand {
    __attribute__((target("rdrnd"))) static id<W> take() {
        id<W> r; for (auto& w : r) { unsigned long long v; while (!_rdrand64_step(&v)) {} w = v; }
        fix_v4<W>(r); return r;
    }
};
// 10. the OS per id: getrandom(2) for each.
template <int W> struct os_each { static id<W> take() { id<W> r; os_bytes(r.data(), sizeof r); fix_v4<W>(r); return r; } };
// 11. a table per thread filled by the OS: 4096 bytes of getrandom(2) at a time.
template <int W> struct block_os {
    static constexpr int B = 4096 / (8 * W);
    struct state { std::array<id<W>, B> ids; int i = B; };
    static id<W> take() {
        thread_local state* t = new state;
        if (t->i == B) { os_bytes(t->ids.data(), sizeof t->ids); for (auto& x : t->ids) fix_v4<W>(x); t->i = 0; }
        return t->ids[t->i++];
    }
};

// ---- the harness -------------------------------------------------------------------------------
#include <algorithm>
#include <functional>
#include <unordered_set>
constexpr int REPS = 9, WORK = 150;

template <int W, id<W> (*take)()>
double run(int threads, int work, std::size_t n) {
    std::vector<std::thread> ts; std::atomic<u64> sink{0}; std::atomic<int> ready{0}; std::atomic<bool> go{false};
    for (int k = 0; k < threads; ++k) ts.emplace_back([&] {
        take();                                               // seeding and the first fill outside the timing
        ready++; while (!go.load()) {}
        u64 x = 0;
        for (std::size_t i = 0; i < n; ++i) {
            const id<W> v = take();
            for (u64 w : v) x ^= w;
            for (int q = 0; q < work; ++q) asm volatile("" : "+r"(x));
        }
        sink ^= x;
    });
    while (ready.load() != threads) {}
    auto t0 = std::chrono::steady_clock::now(); go = true;
    for (auto& t : ts) t.join();
    return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count() / n;
}
static double work_alone(int threads, int, std::size_t n) {
    std::vector<std::thread> ts; auto t0 = std::chrono::steady_clock::now();
    for (int k = 0; k < threads; ++k) ts.emplace_back([n] { u64 x = 0; for (std::size_t i = 0; i < n; ++i)
        for (int q = 0; q < WORK; ++q) asm volatile("" : "+r"(x)); });
    for (auto& t : ts) t.join();
    return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count() / n;
}

// Valid: Uuid v4 bits set, no two ids alike over 8 threads x 50k, every free bit seen as 0 and as 1.
template <int W, id<W> (*take)()>
const char* check(bool random) {
    std::vector<std::vector<id<W>>> got(8);
    std::vector<std::thread> ts;
    for (int k = 0; k < 8; ++k) ts.emplace_back([&, k] { for (int i = 0; i < 50000; ++i) got[k].push_back(take()); });
    for (auto& t : ts) t.join();
    struct h { std::size_t operator()(const id<W>& x) const { u64 r = 0; for (u64 w : x) r = r * 0x9E3779B97F4A7C15ull ^ w; return r; } };
    std::unordered_set<id<W>, h> seen; std::array<u64, W> ones{}, zeros{};
    for (auto& v : got) for (auto& x : v) {
        if ((x[0] & 0xF000) != 0x4000 || (x[1] >> 62) != 2) return "BAD BITS";
        if (!seen.insert(x).second) return "REPEAT";
        for (int w = 0; w < W; ++w) { ones[w] |= x[w]; zeros[w] |= ~x[w]; }
    }
    if (!random) return "unique";
    const u64 fixed0 = 0xF000, fixed1 = 0xC000000000000000ull;
    for (int w = 0; w < W; ++w) {
        u64 free = w == 0 ? ~fixed0 : w == 1 ? ~fixed1 : ~0ull;
        if ((ones[w] & free) != free || (zeros[w] & free) != free) return "STUCK BIT";
    }
    return "ok";
}

struct cand { std::string name; std::function<double(int, int, std::size_t)> run; std::size_t n; const char* valid; };
template <int W, id<W> (*take)()>
cand make(const char* name, std::size_t n, bool random = true) { return {name, run<W, take>, n, check<W, take>(random)}; }

static double median(std::vector<double> v) { std::sort(v.begin(), v.end()); return v[v.size() / 2]; }

void measure(const char* title, std::vector<cand> cs) {
    struct cfg { const char* label; int threads, work; };
    const cfg cfgs[] = {{"1 thr", 1, 0}, {"8 thr", 8, 0}, {"16 thr", 16, 0}, {"1+work", 1, WORK}, {"8+work", 8, WORK}};
    std::vector<std::vector<std::vector<double>>> t(cs.size(), std::vector<std::vector<double>>(5));
    std::vector<std::vector<double>> base(5);
    for (int r = 0; r < REPS; ++r)                            // interleaved: every candidate once per round
        for (int c = 0; c < 5; ++c) {
            if (cfgs[c].work) base[c].push_back(work_alone(cfgs[c].threads, 0, 1u << 19));
            for (std::size_t i = 0; i < cs.size(); ++i) t[i][c].push_back(cs[i].run(cfgs[c].threads, cfgs[c].work, cs[i].n));
        }
    std::printf("\n%s — ns per id per thread, min / median of %d interleaved runs; +work: the work alone (%.1f ns at 1 thr, %.1f at 8) taken off\n",
                title, REPS, *std::min_element(base[3].begin(), base[3].end()), *std::min_element(base[4].begin(), base[4].end()));
    std::printf("| %-46s | valid | %-13s | %-13s | %-13s | %-13s | %-13s |\n|---|---|---:|---:|---:|---:|---:|\n", "way", "1 thr", "8 thr", "16 thr", "1 thr + work", "8 thr + work");
    for (std::size_t i = 0; i < cs.size(); ++i) {
        std::printf("| %-46s | %s |", cs[i].name.c_str(), cs[i].valid);
        for (int c = 0; c < 5; ++c) {
            double b = cfgs[c].work ? *std::min_element(base[c].begin(), base[c].end()) : 0;
            std::printf(" %5.1f / %5.1f |", *std::min_element(t[i][c].begin(), t[i][c].end()) - b, median(t[i][c]) - b);
        }
        std::printf(" n=%zu\n", cs[i].n);
    }
}

template <int W>
std::vector<cand> core_ways(std::size_t n) {
    return {make<W, fly_xoshiro<W>::take>("on the fly: xoshiro256++ per thread", n),
            make<W, block_xoshiro<W, 16>::take>("table per thread, 16, xoshiro256++", n),
            make<W, block_xoshiro<W, 256>::take>("table per thread, 256, xoshiro256++", n),
            make<W, block_xoshiro<W, 4096>::take>("table per thread, 4096, xoshiro256++", n),
            make<W, block_avx2<W, 256>::take>("table per thread, 256, xoshiro256++ AVX2 x4", n),
            make<W, fly_aes<W>::take>("on the fly: AES-128 of a counter, per thread", n),
            make<W, fly_splitmix<W>::take>("on the fly: SplitMix64 per thread", n)};
}

int main() {
    auto c128 = core_ways<2>(1u << 20);
    c128.push_back(make<2, fly_mt<2>::take>("on the fly: mt19937_64 per thread", 1u << 20));
    c128.push_back(make<2, shared_locked<2>::take>("one generator, one lock", 1u << 17));
    c128.push_back(make<2, shared_counter<2>::take>("one atomic counter + prefix (not random)", 1u << 17, false));
    c128.push_back(make<2, fly_rdrand<2>::take>("on the fly: RDRAND (the CPU)", 1u << 15));
    c128.push_back(make<2, block_os<2>::take>("table per thread, 4 KiB of getrandom", 1u << 17));
    c128.push_back(make<2, os_each<2>::take>("getrandom per id (a system call)", 1u << 14));
    measure("128 bits (Uuid, Id)", c128);
    measure("256 bits (Id256)", core_ways<4>(1u << 19));
    measure("1024 bits (Id1024)", core_ways<16>(1u << 17));
}
