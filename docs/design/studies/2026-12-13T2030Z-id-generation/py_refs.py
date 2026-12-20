"""What Python's own ways cost per id, and what making an object costs, 1 and 8 threads."""
import gc, os, sys, threading, time, uuid
assert not hasattr(sys, "_is_gil_enabled") or True
N, REPS = 200_000, 7
ways = {
    "uuid.uuid4()": uuid.uuid4,
    "os.urandom(16)": lambda: os.urandom(16),
    "uuid.UUID(bytes=os.urandom(16))": lambda: uuid.UUID(bytes=os.urandom(16), version=4),
    "object() (an object, no id)": object,
}
def per_thread(f, threads):
    barrier = threading.Barrier(threads + 1); times = []
    def body():
        barrier.wait(); t0 = time.perf_counter_ns()
        for _ in range(N): f()
        times.append(time.perf_counter_ns() - t0)
    ts = [threading.Thread(target=body) for _ in range(threads)]
    for t in ts: t.start()
    barrier.wait(); t0 = time.perf_counter_ns()
    for t in ts: t.join()
    return (time.perf_counter_ns() - t0) / N
gil = sys._is_gil_enabled() if hasattr(sys, "_is_gil_enabled") else True
print(f"Python {sys.version.split()[0]}, GIL {'on' if gil else 'off'}; ns per id per thread, min / median of {REPS}, n={N}")
print("| way | 1 thr | 8 thr |\n|---|---:|---:|")
gc.disable()
try:
    res = {k: {1: [], 8: []} for k in ways}
    for _ in range(REPS):
        for k, f in ways.items():
            for th in (1, 8):
                res[k][th].append(per_thread(f, th)); assert not gc.isenabled(); gc.collect()
    for k in ways:
        cells = [f"{min(v):.0f} / {sorted(v)[len(v)//2]:.0f}" for v in (res[k][1], res[k][8])]
        print(f"| {k} | {cells[0]} | {cells[1]} |")
finally:
    gc.enable()
