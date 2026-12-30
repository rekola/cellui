"""Run paired trial 2 diagnostics. Raw trace times are monotonic nanoseconds."""
import argparse
from collections import defaultdict
import os
from pathlib import Path
import subprocess
import sys
import tarfile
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
        elif kind not in ("pause", "scene", "advance", "current"):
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


def calls(path, log):
    """Distinguish a long SDL call from a long sequence of cheap calls."""
    origin = None
    durations = []
    slow = single = redraws = empties = 0
    types = defaultdict(int)
    deadlines = []
    timeline = []
    for line in path.read_text().splitlines():
        if line.startswith("frames="):
            fields = dict(field.split("=") for field in line.split())
            if int(fields["slots"]) > 3:
                raise ValueError(f"Too many buffers in {path}")
        if line.startswith("call,"):
            _, end, duration, gen, event = line.split(",")
            durations.append((int(duration), int(event)))
            empties += event == "0"
        elif line.startswith("trace,"):
            _, thread, kind, end, duration, gen = line.split(",")
            end, duration = int(end), int(duration)
            if kind == "fd":
                if origin is None:
                    origin = end-duration-10_000_000
                if 1e9 <= end-duration-origin < 10e9:
                    deadlines.append(duration)
            if kind in ("generation", "commit"):
                timeline.append((end, kind, gen))
            if kind == "redraw":
                redraws += 1
            if kind == "pump":
                if not durations or durations[-1][1] != 0:
                    raise ValueError(f"Missing final empty SDL call in {path}")
                if origin is not None and 1e9 <= end-origin < 10e9 and duration >= 2e6:
                    slow += 1
                    longest, event = max(durations)
                    single += longest >= duration * .9
                    types[event] += 1
                durations.clear()
    latest = None
    for end, kind, gen in sorted(timeline):
        if kind == "generation":
            latest = gen
        elif gen != latest:
            raise ValueError(f"Stale commit at {end} in {path}")
    if not empties or durations or not deadlines:
        raise ValueError(f"Incomplete call trace in {path}")
    deadlines.sort()
    p99 = deadlines[(99*len(deadlines)-1)//100]/1e6
    log(f"After 1 s, fd p99 {p99:.3f} ms, drains >=2 ms {slow}, "
        f"one call >=90% of drain {single}, longest call returned (0 empty) {dict(types)}")
    log(f"Total empty calls {empties}, redraw commits {redraws}")
    return p99, redraws


def progress(path, log):
    """Count resize progress and scene progress separately, including startup."""
    times = defaultdict(list)
    for line in path.read_text().splitlines():
        if line.startswith("trace,"):
            _, thread, kind, end, duration, gen = line.split(",")
            times[kind].append(int(end))
    begin = times["generation"][0]
    stop = times["scene"][-1]
    final = max(stop, times["generation"][-1])
    caught = next((t for t in times["current"] if t >= final), None)
    if caught is None:
        raise ValueError(f"Newest scene and size never committed in {path}")
    result = {}
    for kind in ("commit", "advance"):
        events = [begin] + [t for t in times[kind] if begin < t < stop] + [stop]
        gap = max(b-a for a, b in zip(events, events[1:]))/1e6
        result[kind] = gap
        log(f"{kind} count during resize {len(events)-2}, longest gap including startup {gap:.3f} ms")
    result["catchup"] = (caught-final)/1e6
    log(f"Pauses {len(times['pause'])}, final scene and size in {result['catchup']:.3f} ms")
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", nargs="?")
    parser.add_argument("--analyze", type=Path, help="directory with eight hardware logs")
    parser.add_argument("--headless", action="store_true")
    parser.add_argument("--probe", action="store_true", help="compare decorations and retained redraw")
    parser.add_argument("--scripted", action="store_true", help="repeat the 0 and 16 ms pairs automatically")
    parser.add_argument("--progress", action="store_true", help="compare uninterrupted and sliced redraw")
    args = parser.parse_args()
    if args.progress:
        args.probe = True
        args.scripted = not args.headless
    if args.scripted:
        args.probe = True
        if args.headless:
            parser.error("kiosk invalidation cannot validate scripted window sizes")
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

        if args.scripted:
            log("Scripted window sizes, no interactive drag")
        delays = (0, 16, 100) if args.probe else (0, 16, 33, 100)
        if args.scripted:
            delays = (0, 16)
        for delay in ((16, 100) if args.progress else delays):
            valid = True
            for second in (False, True):
                moving = second or args.probe
                mode = ("invalidate" if args.headless else "resize") if moving else "still"
                if args.probe:
                    mode = ("bare" if delay == 0 else "redraw") if second else "control"
                if args.progress:
                    mode = "sliced" if second else "redraw"
                label = f"{delay}-{mode}"
                env = dict(os.environ, SDL_VIDEO_DRIVER="wayland", DIAG_MS=str(delay),
                           SECONDS_LIMIT=str(seconds))
                for key in ("DIAG_INVALIDATE", "DIAG_CALLS", "DIAG_REDRAW", "SMOKE", "BASELINE", "UNLOCKED", "QUARTER", "SLOW"):
                    env.pop(key, None)
                for key in ("DIAG_SCRIPTED", "DIAG_PROGRESS", "DIAG_SLICED"):
                    env.pop(key, None)
                if args.progress:
                    env["DIAG_PROGRESS"] = "1"
                    if second:
                        env["DIAG_SLICED"] = "1"
                if args.scripted:
                    print(f"Automatic resize {label}", flush=True)
                    env["DIAG_SCRIPTED"] = "1"
                if args.probe:
                    env["DIAG_CALLS"] = "1"
                    env["SDL_VIDEO_WAYLAND_ALLOW_LIBDECOR"] = "0" if mode == "bare" else "1"
                    if mode in ("redraw", "sliced"):
                        env["DIAG_REDRAW"] = "1"
                cmd = [args.binary, "2"]
                if args.headless:
                    cmd[:0] = [sys.executable, str(Path(__file__).with_name("weston.py"))]
                    if moving:
                        env["DIAG_INVALIDATE"] = "1"
                elif not args.scripted:
                    action = "Resize rapidly until the bell at 10 s" if moving else "Keep size fixed"
                    if args.probe:
                        action = "Drag INSIDE the bottom right corner back and forth for 10 s"
                    else:
                        action += ". Move pointer and tap Shift when possible"
                    input(f"{label} — {action}. Enter to start ")
                path = folder/(label+".log")
                with path.open("w") as out, subprocess.Popen(cmd, stdout=out, env=env) as proc:
                    try:
                        if moving and not args.headless and not args.scripted:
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
                if args.progress:
                    gaps = progress(path, log)
                if args.probe:
                    p99, redraws = calls(path, log)
                    if mode in ("redraw", "sliced") and not redraws:
                        valid = False
                        log("WARNING no successful redraw")
                        if args.headless:
                            raise ValueError("Redraw path untested")
                if args.scripted and "app.request" not in stats:
                    raise ValueError("Rebuild present-trial for scripted resizing")
                if moving and gens < 3:
                    valid = False
                    log("WARNING insufficient generation changes")
                if moving and not args.headless and not args.scripted:
                    log("Visible recovery and intact borders — " + input("After release, did counters resume promptly and all four borders fit the final size? "))
                if not second:
                    baseline = stats
                    if args.progress:
                        reference = gaps
                    if args.probe:
                        control = p99
                    continue
                if not valid:
                    log("INVALID pair, comparison omitted")
                    continue
                if args.probe:
                    log(f"Post-startup fd p99 change from control {p99-control:+.3f} ms")
                if args.progress:
                    for kind in gaps:
                        log(f"{kind} change from uninterrupted redraw {gaps[kind]-reference[kind]:+.3f} ms")
                log("Change from first run (ms)                    p99        max")
                for name in sorted(stats.keys() & baseline.keys()):
                    diff = [a-b for a, b in zip(stats[name], baseline[name])]
                    log(f"{name:23}                   {diff[1]:+10.4f} {diff[2]:+10.4f}")
    print(folder/"comparison.txt")
    if args.probe:
        archive = folder.with_suffix(".tar.gz")
        with tarfile.open(archive, "w:gz") as bundle:
            bundle.add(folder, arcname=folder.name)
        print(archive)


if __name__ == "__main__":
    main()
