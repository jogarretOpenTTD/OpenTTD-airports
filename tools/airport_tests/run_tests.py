#!/usr/bin/env python3
"""Headless test suite for player-built airports.

Each scenario builds a layout with the debug console commands, runs the game
without a window for a number of ticks, and checks the aircraft keep moving:
landings and take-offs in every time window after a warm-up, no crash, and
for scenarios that expect it, a "lost" report.

Usage: run_tests.py <path to openttd binary> [scenario ...] [--ticks N] [--save DIR]
"""

import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent

# name: map size (log2 of x and y), run length in ticks, check window, expectations
SCENARIOS = {
    "small_crossing":      dict(map=(6, 6), ticks=27000, window=5000),
    "single_runway_queue": dict(map=(6, 6), ticks=27000, window=5000),
    "dead_end_gates":      dict(map=(6, 6), ticks=27000, window=5000),
    "own_hangar":          dict(map=(6, 6), ticks=27000, window=5000),
    "cargo":               dict(map=(6, 6), ticks=27000, window=5000, cargo_stands=((24, 28), (33, 33)), freighters=range(7, 13)),
    "no_gate":             dict(map=(6, 6), ticks=8000, window=None, expect_lost=True),
    "hub_waves":           dict(map=(6, 6), ticks=20000, window=5000, waves=dict(window=444, min_y=20, min_share=0.6)),
    "ready_made":          dict(map=(7, 7), ticks=15000, window=5000, seed=3),
    "midfield":            dict(map=(7, 7), ticks=15000, window=5000, seed=3),
    "mirrored":            dict(map=(7, 7), ticks=15000, window=5000, seed=3),
    "memphis":             dict(map=(8, 8), ticks=15000, window=5000, seed=21),
    "denver":              dict(map=(8, 8), ticks=15000, window=5000, seed=21),
    "san_francisco":       dict(map=(8, 8), ticks=15000, window=5000, seed=21),
    "los_angeles":         dict(map=(7, 7), ticks=15000, window=5000, seed=3),
    "big_hub":             dict(map=(7, 8), ticks=20000, window=5000, seed=4242),
    "atlanta_no_crossings": dict(map=(7, 8), ticks=20000, window=5000, seed=3),
}

PHASE = re.compile(r"\[modapt\] t (\d+) aircraft (\d+) phase (\d+) -> (\d+) at tile (\d+)x(\d+)")
LOST = re.compile(r"\[modapt\] t (\d+) aircraft (\d+) is lost")
WARMUP = 4000
FINAL_TO_ROLLOUT = ("2", "3")
ROLL_TO_CLIMB = ("7", "8")
TAXI_IN_TO_GATE = ("4", "5")


def make_config(base_cfg: Path, out: Path, map_xy):
    text = base_cfg.read_text() if base_cfg.exists() else "[game_creation]\n"
    text = re.sub(r"(?m)^map_x = .*$", f"map_x = {map_xy[0]}", text)
    text = re.sub(r"(?m)^map_y = .*$", f"map_y = {map_xy[1]}", text)
    # No industries, so nothing gets in the way of the test layouts.
    text = re.sub(r"(?m)^industry_density = .*$", "industry_density = 0", text)
    # Several ready-made airports in a row clear more land than one company may clear at once by default.
    text = re.sub(r"(?m)^clear_frame_burst = .*$", "clear_frame_burst = 32768", text)
    text = re.sub(r"(?m)^terraform_frame_burst = .*$", "terraform_frame_burst = 32768", text)
    out.write_text(text)


def run(binary: Path, name: str, spec: dict, ticks: int, save_dir: Path | None):
    script_dir = Path.home() / ".local/share/openttd/scripts"
    script_dir.mkdir(parents=True, exist_ok=True)
    start = script_dir / "game_start.scr"
    backup = None
    if start.exists():
        backup = start.read_text()

    lines = [l for l in (HERE / "scenarios" / f"{name}.scr").read_text().splitlines() if l.strip() and not l.startswith("#")]
    with tempfile.TemporaryDirectory() as tmp:
        console_log = Path(tmp) / "console.log"
        start.write_text("\n".join([f"script {console_log}"] + lines + ["script"]) + "\n")
        cfg = Path(tmp) / "openttd.cfg"
        make_config(Path.home() / ".config/openttd/openttd.cfg", cfg, spec["map"])
        cmd = [str(binary), "-c", str(cfg), "-v", f"null:ticks={ticks}", "-s", "null", "-m", "null", "-g", "-G", str(spec.get("seed", 1)), "-d", "misc=5"]
        t0 = time.time()
        proc = subprocess.run(cmd, cwd=binary.parent, capture_output=True, text=True, errors="replace")
        elapsed = time.time() - t0
        console = console_log.read_text(errors="replace") if console_log.exists() else ""

    if backup is not None:
        start.write_text(backup)
    else:
        start.unlink()

    out = console + proc.stdout + proc.stderr
    return proc.returncode, out, elapsed


def check(name: str, spec: dict, ticks: int, rc: int, out: str, elapsed: float):
    problems = []
    if rc != 0:
        problems.append(f"exit code {rc}")
    for line in out.splitlines():
        if "already flat" in line:
            continue
        if line.startswith("Failed:") or "No player-built airport" in line or line.startswith("Buying failed") or line.startswith("Refit failed") or "failed." in line:
            problems.append(f"setup: {line.strip()}")
    landings, takeoffs, parked = [], [], []
    lost = set()
    first_tick = None
    for m in PHASE.finditer(out):
        t, veh, a, b, x, y = int(m[1]), int(m[2]), m[3], m[4], int(m[5]), int(m[6])
        first_tick = t if first_tick is None else first_tick
        if (a, b) == FINAL_TO_ROLLOUT:
            landings.append(t)
        elif (a, b) == ROLL_TO_CLIMB:
            takeoffs.append(t)
        elif (a, b) == TAXI_IN_TO_GATE:
            parked.append((veh, x, y))
    for m in LOST.finditer(out):
        lost.add(int(m[2]))

    summary = f"{len(landings)} landings, {len(takeoffs)} take-offs"
    if spec.get("expect_lost"):
        if not lost:
            problems.append("expected aircraft to be reported lost")
        summary += f", {len(lost)} reported lost"
    elif lost:
        problems.append(f"aircraft reported lost: {sorted(lost)}")

    window = spec.get("window")
    per_window = []
    if window and first_tick is not None:
        start = first_tick + WARMUP
        w = start
        while w + window <= first_tick + ticks:
            l = sum(1 for t in landings if w <= t < w + window)
            o = sum(1 for t in takeoffs if w <= t < w + window)
            per_window.append(f"{l}/{o}")
            if l == 0 or o == 0:
                problems.append(f"stall: {l} landings / {o} take-offs in ticks {w}-{w + window}")
            w += window
        summary += " per window " + " ".join(per_window)
    elif window:
        problems.append("no aircraft activity at all")

    if "cargo_stands" in spec:
        (x0, x1), (y0, y1) = spec["cargo_stands"]
        freighters = set(spec["freighters"])
        on_stand = lambda x, y: x0 <= x <= x1 and y0 <= y <= y1
        wrong = [(v, x, y) for v, x, y in parked if (v in freighters) != on_stand(x, y)]
        at_stands = sum(1 for v, x, y in parked if v in freighters and on_stand(x, y))
        summary += f", {at_stands} freighter stops at cargo stands"
        if at_stands == 0:
            problems.append("no freighter used a cargo stand")
        if wrong:
            problems.append(f"{len(wrong)} aircraft parked at the wrong kind of stand, e.g. {wrong[:3]}")

    if "waves" in spec:
        wv = spec["waves"]
        pushbacks = [int(m[1]) for m in re.finditer(r"\[modapt\] t (\d+) aircraft \d+ phase 5 -> 6 at tile \d+x(\d+)", out) if int(m[2]) >= wv["min_y"]]
        # Waves start when ~85% of the gates are taken (or at the hub's time limit); the game logs each one.
        waves = [int(m[1]) for m in re.finditer(r"\[modapt\] t (\d+) departure wave at station", out)]
        in_wave = sum(1 for t in pushbacks if any(0 <= t - w < wv["window"] for w in waves))
        summary += f", {len(waves)} waves ({len(re.findall('gates taken', out)) - len(re.findall('gates taken .time limit', out))} by gate fill)"
        share = in_wave / len(pushbacks) if pushbacks else 0
        summary += f", {in_wave}/{len(pushbacks)} hub pushbacks in departure waves"
        if share < wv["min_share"]:
            problems.append(f"only {share:.0%} of hub pushbacks in departure waves")

    ms = elapsed * 1000 / ticks
    summary += f", {ms:.1f} ms/tick"
    return problems, summary


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("binary", type=Path)
    ap.add_argument("scenarios", nargs="*")
    ap.add_argument("--ticks", type=int, default=None, help="override the run length")
    ap.add_argument("--log-dir", type=Path, default=None, help="keep the full log of each run here")
    args = ap.parse_args()

    names = args.scenarios or list(SCENARIOS)
    failed = 0
    for name in names:
        spec = SCENARIOS[name]
        ticks = args.ticks or spec["ticks"]
        rc, out, elapsed = run(args.binary.resolve(), name, spec, ticks, None)
        if args.log_dir:
            args.log_dir.mkdir(parents=True, exist_ok=True)
            (args.log_dir / f"{name}.log").write_text(out)
        problems, summary = check(name, spec, ticks, rc, out, elapsed)
        status = "FAIL" if problems else "ok"
        print(f"{status:4} {name:20} {summary}", flush=True)
        for p in problems:
            print(f"       - {p}", flush=True)
        failed += bool(problems)
    print(f"{len(names) - failed}/{len(names)} scenarios passed")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
