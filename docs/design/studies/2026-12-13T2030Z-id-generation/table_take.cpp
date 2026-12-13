#define main bench_main
#include "idgen_bench.cpp"
#undef main
struct st1 { xoshiro g; std::array<id<2>, 256> ids; int i = 256; st1() { g.seed(); } };
[[gnu::noinline]] void refill(st1* t) { xoshiro g = t->g; for (auto& x : t->ids) { x[0] = g.next(); x[1] = g.next(); fix_v4<2>(x); } t->g = g; t->i = 0; }
st1* global_state = new st1;
[[gnu::noinline]] void refill_generic(st1* t) { xoshiro g = t->g; for (auto& x : t->ids) { for (auto& w : x) w = g.next(); fix_v4<2>(x); } t->g = g; t->i = 0; }
id<2> take_tls_generic() { thread_local st1* t = new st1; if (t->i == 256) [[unlikely]] refill_generic(t); return t->ids[t->i++]; }
id<2> take_global() { st1* t = global_state; if (t->i == 256) [[unlikely]] refill(t); return t->ids[t->i++]; }
id<2> take_tls_ptr() { thread_local st1* t = new st1; if (t->i == 256) [[unlikely]] refill(t); return t->ids[t->i++]; }
id<2> take_tls_ptr_nohint() { thread_local st1* t = new st1; if (t->i == 256) refill(t); return t->ids[t->i++]; }
id<2> take_tls_ptr_inline() { thread_local st1* t = new st1; if (t->i == 256) { xoshiro g = t->g; for (auto& x : t->ids) { x[0] = g.next(); x[1] = g.next(); fix_v4<2>(x); } t->g = g; t->i = 0; } return t->ids[t->i++]; }
template <id<2> (*take)()> double loop() {
    double best = 1e30; constexpr std::size_t n = 1u << 22; take();
    for (int r = 0; r < 9; ++r) { u64 x = 0; auto t0 = std::chrono::steady_clock::now();
        for (std::size_t k = 0; k < n; ++k) { const id<2> v = take(); x ^= v[0] ^ v[1]; }
        asm volatile("" :: "r"(x)); best = std::min(best, std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count() / n); }
    return best;
}
int main() {
    std::printf("global pointer, refill out of line       %.2f\n", loop<take_global>());
    std::printf("thread_local pointer, out of line        %.2f\n", loop<take_tls_ptr>());
    std::printf("thread_local pointer, out of line, no [[unlikely]] %.2f\n", loop<take_tls_ptr_nohint>());
    std::printf("thread_local pointer, refill inline      %.2f\n", loop<take_tls_ptr_inline>());
    std::printf("thread_local pointer, fill as for (auto& w : x)  %.2f\n", loop<take_tls_generic>());
    std::printf("bench's block_xoshiro<2,256>             %.2f\n", loop<block_xoshiro<2, 256>::take>());
}
