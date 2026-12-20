// core/rng's bulk fill: ns per 64-bit number and GB/s, 1 and 8 threads, AVX2 and scalar, in and past the cache.
#include "rng_core.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>
int main() {
    for (std::size_t n : {std::size_t(1) << 17, std::size_t(1) << 20, std::size_t(1) << 27}) {   // 1 MiB, 8 MiB, 1 GiB
        auto* out = static_cast<std::uint64_t*>(std::aligned_alloc(64, n * 8));
        for (int simd : {1, 0}) for (int th : {1, 8}) {
            pygim::rng::RngCore r(42, th, simd != 0);
            r.fill_u64(out, n);                                    // warm: pages touched, cache made
            double best = 1e30; int reps = n > (1u << 22) ? 3 : 15;
            for (int k = 0; k < reps; ++k) { auto t0 = std::chrono::steady_clock::now(); r.fill_u64(out, n);
                best = std::min(best, std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count()); }
            std::printf("| %6zu KiB | %-6s | %d thr | %.3f ns per u64 | %5.1f GB/s |\n", n * 8 / 1024, simd ? "AVX2" : "scalar", th, best / n, n * 8 / best);
        }
        std::free(out);
    }
}
