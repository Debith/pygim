// Where the 2.0 ns goes: the fill alone (per id), the take from a full table alone, one stream against four.
#define main bench_main
#include "idgen_bench.cpp"
#undef main
#include <algorithm>
template <class F> double ns(F f, int reps, std::size_t per) {
    double best = 1e30;
    for (int r = 0; r < 9; ++r) { auto t0 = std::chrono::steady_clock::now(); for (int i = 0; i < reps; ++i) f();
        best = std::min(best, std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count() / (double(reps) * per)); }
    return best;
}
int main() {
    alignas(32) static std::array<id<2>, 256> tbl; volatile u64 sink = 0;
    xoshiro g; g.seed(); lanes L; os_bytes(&L, sizeof L);
    double fill1 = ns([&] { xoshiro x = g; for (auto& v : tbl) { v[0] = x.next(); v[1] = x.next(); fix_v4<2>(v); } g = x; sink = sink ^ tbl[7][0]; }, 20000, 256);
    double fill4 = ns([&] { avx2_fill(L, tbl[0].data(), 512); for (auto& v : tbl) fix_v4<2>(v); sink = sink ^ tbl[7][0]; }, 20000, 256);
    double fill4raw = ns([&] { avx2_fill(L, tbl[0].data(), 512); sink = sink ^ tbl[7][0]; }, 20000, 256);
    double read = ns([&] { u64 x = 0; for (int i = 0; i < 256; ++i) { asm volatile("" ::: "memory"); x ^= tbl[i][0] ^ tbl[i][1]; } sink = sink ^ x; }, 20000, 256);
    double fly = ns([&] { xoshiro x = g; u64 s = 0; for (int i = 0; i < 256; ++i) { id<2> v{x.next(), x.next()}; fix_v4<2>(v); s ^= v[0] ^ v[1]; } g = x; sink = sink ^ s; }, 20000, 256);
    std::printf("| step | ns per 128-bit id |\n|---|---:|\n");
    std::printf("| fill 256 ids, one stream (scalar) | %.2f |\n| fill 256 ids, four streams (AVX2), with the v4 bits | %.2f |\n| fill 256 ids, four streams (AVX2), raw words only | %.2f |\n| read one id back from the full table | %.2f |\n| make one id on the fly, one stream, no table | %.2f |\n", fill1, fill4, fill4raw, read, fly);
}
