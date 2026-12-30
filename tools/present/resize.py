"""Run paired trial 2 diagnostics. Raw trace times are monotonic nanoseconds."""
import argparse
from collections import defaultdict
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def summarize(path, seconds, log):
    values = defaultdict(list)
    spans = []
    worst = (-1, 0, None)
    frames = latest = None
    last = first = final = None
    streak = longest = commits = generations = 0
    for line in path.read_text().splitlines():
        if line.startswith("frames="):
            frames = int(line.split()[0].split("=")[1])
        if not line.startswith("trace,"):
            continue
        _, thread, kind, end, duration, gen = line.split(",")
        end, duration = int(end), int(duration)
        if kind == "generation":
            generations += 1
            first = first or end
            latest, changed = gen, end
        elif kind == "stale":
            streak += 1
            longest = max(longest, streak)
        elif kind == "commit":
            commits += 1
            streak = 0
            if last is not None:
                values["commit_gap"].append(end-last)
            else:
                values["first_commit"].append(end-first)
            last = end
            if gen == latest and final is None:
                final = (end-changed)/1e6
        else:
            name = thread+"."+kind
            values[name].append(duration)
            if name == "app.fd":
                worst = max(worst, (duration, end, gen))
            elif kind in ("lock", "pump", "read", "poll", "snapshot_lock", "commit_lock"):
                spans.append((name, end-duration, end))
    if commits != frames or len(values["app.fd"]) < seconds*100-1:
        raise ValueError(f"Incomplete run {path}")
    duration, end, gen = worst
    overlap = defaultdict(int)
    for name, start, stop in spans:
        shared = min(end, stop)-max(end-duration, start)
        if shared > 0:
            overlap[name] += shared
    log(f"Worst fd generation {gen}, overlapping ms " +
        " ".join(f"{k}={v/1e6:.4f}" for k, v in sorted(overlap.items())))
    stats = {}
    for name, samples in sorted(values.items()):
        samples.sort()
        n = len(samples)
        stats[name] = [samples[(n*p-1)//100]/1e6 for p in (50, 99, 100)]
        log(f"{name:23} {n:6} " + " ".join(f"{v:10.4f}" for v in stats[name]))
    log(f"generations={generations} commits={commits} longest_stale={longest} final_ms={final}")
    for name in ("app.key", "app.pointer", "app.read", "worker.read"):
        if name not in stats:
            log(f"{name} unavailable")
    if final is None:
        log("WARNING no commit for final generation")
    return stats, generations, longest, final


def analyze(path):
    """Compare the same 1–10 s interval in the original twelve-second runs."""
    from bisect import bisect_right

    timeline = []
    for line in path.read_text().splitlines():
        if line.startswith("trace,"):
            _, thread, kind, end, duration, gen = line.split(",")
            timeline.append((thread+"."+kind, int(end), int(duration)))
    deadlines = [(end-duration, end) for name, end, duration in timeline if name == "app.fd"]
    if len(deadlines) < 1199:
        raise ValueError(f"Expected a full hardware trace in {path}")
    # The first absolute timer deadline is 10 ms after arming.
    origin = deadlines[0][0]-10_000_000
    begin, stop = origin+10**9, origin+10*10**9
    deadlines = [(a, b) for a, b in deadlines if begin <= a < stop]
    delays = sorted(b-a for a, b in deadlines)
    p99 = delays[(99*len(delays)-1)//100]
    print(f"{path.stem:12} fd p99 {p99/1e6:.3f} max {delays[-1]/1e6:.3f} ms")
    # Use the deadline itself to avoid counting the same delay against multiple spans.
    for name in ("app.pump", "app.read", "app.lock", "app.poll"):
        spans = [(end-duration, end) for op, end, duration in timeline if op == name]
        starts = [a for a, b in spans]
        hits = 0
        for a, b in deadlines:
            i = bisect_right(starts, a)-1
            if b-a >= p99 and i >= 0 and a < spans[i][1]:
                hits += 1
        print(f"  {name} active at {hits} of {sum(d >= p99 for d in delays)} tail deadlines")
    commits = [begin] + [end for name, end, _ in timeline
                         if name == "worker.commit" and begin < end < stop] + [stop]
    left, right = max(zip(commits, commits[1:]), key=lambda pair: pair[1]-pair[0])
    counts = defaultdict(int)
    for name, end, _ in timeline:
        if left < end < right:
            counts[name] += 1
    print(f"  Longest interval without commit {(right-left)/1e6:.2f} ms within window,"
          f" {counts['worker.stale']} stale, {counts['app.generation']} changes,"
          f" {counts['app.fd']} timer deliveries")
    return p99


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", nargs="?")
    parser.add_argument("--analyze", type=Path, help="directory with eight hardware logs")
    parser.add_argument("--headless", action="store_true")
    args = parser.parse_args()
    if args.analyze:
        for delay in (0, 16, 33, 100):
            still = analyze(args.analyze/f"{delay}-still.log")
            resize = analyze(args.analyze/f"{delay}-resize.log")
            print(f"  fd p99 change {(resize-still)/1e6:+.3f} ms")
        return
    if not args.binary:
        parser.error("provide a trial binary or --analyze DIRECTORY")
    folder = Path(tempfile.mkdtemp(prefix="resize-", dir="."))
    seconds = 3 if args.headless else 12
    print(folder, flush=True)
    with (folder/"comparison.txt").open("w") as report:
        def log(line):
            print(line, flush=True)
            print(line, file=report, flush=True)

        for delay in (0, 16, 33, 100):
            for moving in (False, True):
                mode = ("invalidate" if args.headless else "resize") if moving else "still"
                label = f"{delay}-{mode}"
                env = dict(os.environ, SDL_VIDEO_DRIVER="wayland", DIAG_MS=str(delay),
                           SECONDS_LIMIT=str(seconds))
                for key in ("DIAG_INVALIDATE", "SMOKE", "BASELINE", "UNLOCKED", "QUARTER", "SLOW"):
                    env.pop(key, None)
                cmd = [args.binary, "2"]
                if args.headless:
                    cmd[:0] = [sys.executable, str(Path(__file__).with_name("weston.py"))]
                    if moving:
                        env["DIAG_INVALIDATE"] = "1"
                else:
                    action = "Resize rapidly until the bell at 10 s" if moving else "Keep size fixed"
                    input(f"{label} — {action}. Move pointer and tap Shift when possible. Enter to start ")
                path = folder/(label+".log")
                with path.open("w") as out, subprocess.Popen(cmd, stdout=out, env=env) as proc:
                    try:
                        if moving and not args.headless:
                            try:
                                proc.wait(timeout=10)
                            except subprocess.TimeoutExpired:
                                print("\aRelease now", flush=True)
                        if proc.wait(timeout=seconds+5):
                            raise RuntimeError(f"Trial failed, see {path}")
                    finally:
                        if proc.poll() is None:
                            proc.kill()
                log(f"\n{label} (ms)               count        p50        p99        max")
                stats, gens, streak, final = summarize(path, seconds, log)
                if args.headless and (not stats.keys() >= {"app.read", "worker.read"} or
                                      final is None or (moving and delay == 100 and not streak)):
                    raise ValueError(f"Missing headless coverage in {path}")
                if not moving:
                    baseline = stats
                    continue
                if gens < 3:
                    log("WARNING insufficient generation changes")
                if not args.headless:
                    log("Visible recovery and intact borders — " + input("After release, did counters resume promptly and all four borders fit the final size? "))
                log("Change from stationary (ms)                    p99        max")
                for name in sorted(stats.keys() & baseline.keys()):
                    diff = [a-b for a, b in zip(stats[name], baseline[name])]
                    log(f"{name:23}                   {diff[1]:+10.4f} {diff[2]:+10.4f}")
    print(folder/"comparison.txt")


if __name__ == "__main__":
    main()
