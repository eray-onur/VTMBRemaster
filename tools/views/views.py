#!/usr/bin/env python3
"""The renderer's test views (docs/RENDERING.md#test-views).

A fixed set of views of the unmodded game (views.json), each with named
regions, captured as the player has the game (--as-played) or without
OpenBL's own visual options (--original-look on), and the numbers of each
region for a pair of such sets, with the drift a change may not cause marked.

  views.py capture SET [--look played|original] [--only NAME,...] [--extra "ARGS"]
  views.py compare SET_A SET_B [--only NAME,...]
  views.py times SET [--only NAME,...]
  views.py moving SET [--look played|original] [--only NAME,...] [--extra "ARGS"]
  views.py steadiness SET_A SET_B [--only NAME,...]
  views.py sheet SET_A SET_B OUT.png --regions VIEW:REGION,... [--title TEXT]

A set is a folder of pictures under --out (default: views_out beside this
file, which git ignores). The game's folder comes from --game or
OPENBL_GAME_DIR, the program from --exe or the build's usual place.

Needs Python 3.9 and ImageMagick's `magick` on the PATH. Nothing here writes
to the game's folder or to the player's own settings: a capture runs on a
copy of the player's config.cfg in the set's folder.
"""

import argparse
import collections
import json
import os
import shutil
import statistics
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent


def load_views(only):
    views = json.loads((HERE / "views.json").read_text(encoding="utf-8"))
    names = [v["name"] for v in views["views"]]
    if only == "all":
        return views
    if only:
        wanted = only.split(",")
        missing = [n for n in wanted if n not in names]
        if missing:
            sys.exit("no such view: " + ", ".join(missing) + " (there are: " + ", ".join(names) + ")")
        views["views"] = [v for v in views["views"] if v["name"] in wanted]
    else:
        # The fixed set; the views marked "extra" (for the review sheets) only by name or with "all".
        views["views"] = [v for v in views["views"] if not v.get("extra")]
    return views


# Capturing.

def run_quiet(command, log, timeout):
    """Runs the game without it taking the screen or the speakers; True if it ended by itself with 0."""
    env = dict(os.environ, SDL_WINDOW_ACTIVATE_WHEN_SHOWN="0", SDL_AUDIO_DRIVER="dummy")
    if os.name == "nt":
        return run_hidden(command, log, timeout, env)
    with open(log, "wb") as out:
        try:
            return subprocess.run(command, stdout=out, stderr=subprocess.STDOUT, env=env, timeout=timeout).returncode == 0
        except subprocess.TimeoutExpired:
            return False


def run_hidden(command, log, timeout, env):
    """run_quiet on Windows: on a desktop of its own, which is never shown (and never on the user's instead)."""
    import ctypes as c
    import msvcrt
    from ctypes import wintypes as w
    k = c.WinDLL("kernel32", use_last_error=True); u = c.WinDLL("user32", use_last_error=True)
    class _StartupInfo(c.Structure):
        _fields_ = [("cb", w.DWORD), ("r", w.LPWSTR), ("lpDesktop", w.LPWSTR), ("lpTitle", w.LPWSTR)] + \
            [(n, w.DWORD) for n in ("x", "y", "xs", "ys", "xc", "yc", "fill", "flags")] + \
            [("show", w.WORD), ("cb2", w.WORD), ("r2", c.c_void_p), ("i", w.HANDLE), ("o", w.HANDLE), ("e", w.HANDLE)]
    class _ProcessInfo(c.Structure):
        _fields_ = [("p", w.HANDLE), ("t", w.HANDLE), ("pid", w.DWORD), ("tid", w.DWORD)]
    u.CreateDesktopW.restype = w.HANDLE
    u.CreateDesktopW.argtypes = [w.LPCWSTR, w.LPCWSTR, c.c_void_p, w.DWORD, w.DWORD, c.c_void_p]
    u.CloseDesktop.argtypes = [w.HANDLE]
    k.CreateProcessW.argtypes = [w.LPCWSTR, w.LPWSTR, c.c_void_p, c.c_void_p, w.BOOL, w.DWORD, c.c_void_p, w.LPCWSTR, c.POINTER(_StartupInfo), c.POINTER(_ProcessInfo)]
    k.WaitForSingleObject.argtypes = [w.HANDLE, w.DWORD]; k.TerminateProcess.argtypes = [w.HANDLE, w.UINT]
    k.GetExitCodeProcess.argtypes = [w.HANDLE, c.POINTER(w.DWORD)]; k.CloseHandle.argtypes = [w.HANDLE]
    name = "OpenBLCapture%d" % os.getpid()
    desk = u.CreateDesktopW(name, None, None, 0, 0x01FF, None)
    if not desk:
        raise OSError("no hidden desktop: %d" % c.get_last_error())  # Never falls back to the user's own.
    try:
        with open(log, "wb") as out:
            h = msvcrt.get_osfhandle(out.fileno()); os.set_handle_inheritable(h, True)
            si = _StartupInfo(); si.cb = c.sizeof(_StartupInfo); si.lpDesktop = name; si.flags = 0x100; si.o = si.e = h
            block = c.create_unicode_buffer("".join("%s=%s\0" % kv for kv in sorted(env.items())) + "\0")
            pi = _ProcessInfo(); line = c.create_unicode_buffer(subprocess.list2cmdline([str(a) for a in command]))
            # Unicode environment, no console window, below-normal priority.
            if not k.CreateProcessW(None, line, None, None, True, 0x400 | 0x08000000 | 0x4000, block, None, c.byref(si), c.byref(pi)):
                raise OSError("not started: %d" % c.get_last_error())
            done = k.WaitForSingleObject(pi.p, int(timeout * 1000)) == 0
            if not done:
                k.TerminateProcess(pi.p, 1); k.WaitForSingleObject(pi.p, 5000)
            code = w.DWORD(); k.GetExitCodeProcess(pi.p, c.byref(code)); k.CloseHandle(pi.p); k.CloseHandle(pi.t)
            return done and code.value == 0
    finally:
        u.CloseDesktop(desk)


def player_config():
    """The player's own config.cfg (OpenBL's user folder), if there is one."""
    if os.name == "nt":
        base = Path(os.environ.get("APPDATA", "")) / "OpenBL" / "OpenBL"
    else:
        base = Path(os.environ.get("XDG_DATA_HOME", Path.home() / ".local" / "share")) / "OpenBL"
    path = base / "cfg" / "config.cfg"
    return path if path.is_file() else None


def find_exe(given):
    if given:
        return Path(given)
    name = "VTMBRemastered.exe" if os.name == "nt" else "VTMBRemastered"
    for build in ("windows-release", "linux-release", "windows-debug", "linux-debug"):
        path = REPO / "build" / build / "src" / "app" / name
        if path.is_file():
            return path
    sys.exit("the program was not found under build/: give --exe")


def capture_setup(args):
    game = args.game or os.environ.get("OPENBL_GAME_DIR")
    if not game:
        sys.exit("give --game or set OPENBL_GAME_DIR")
    exe = find_exe(args.exe)
    out = Path(args.out) / args.set
    (out / "logs").mkdir(parents=True, exist_ok=True)
    # The player's settings, copied: the run reads them and can change only the copy.
    user = out / "user"
    config = Path(args.config) if args.config else player_config()
    if config:
        (user / "cfg").mkdir(parents=True, exist_ok=True)
        shutil.copyfile(config, user / "cfg" / "config.cfg")
        kept = [l for l in config.read_text(encoding="utf-8", errors="replace").splitlines()
                if l.startswith(("mat_", "cl_v_", "default_fov"))]
        (out / "settings.txt").write_text("\n".join(kept) + "\n", encoding="utf-8")
    else:
        print("no config.cfg of the player's: the program's defaults are used")
    look = ["--as-played"] + (["--original-look", "on"] if args.look == "original" else ["--original-look", "off"])
    # Without vertical sync: the GPU's times (`times`) are of a GPU kept busy.
    base = [str(exe), "--game", game, "--no-mods", "--user-dir", str(user), "--size", args.size, "--no-hud",
            "--no-vsync"] + look
    return out, base


def view_args(view):
    out = ["--map", view["map"]]
    if "pos" in view:
        out += ["--pos"] + [str(v) for v in view["pos"]]
    if "angles" in view:
        out += ["--angles"] + [str(v) for v in view["angles"]]
    for line in view.get("python", []):
        out += ["--python", line]
    return out + view.get("args", [])


def cmd_capture(args):
    views = load_views(args.only)
    out, base = capture_setup(args)
    extra = args.extra.split() if args.extra else []
    failed = []
    for view in views["views"]:
        picture = out / (view["name"] + ".png")
        if picture.exists():
            picture.unlink()
        command = base + view_args(view) + ["--capture-at", str(view.get("at", views["at"]))] + extra + \
            ["--screenshot", str(picture)]
        started = time.time()
        ok = run_quiet(command, out / "logs" / (view["name"] + ".log"), args.timeout)
        state = "ok" if ok and picture.exists() else "FAILED"
        if state != "ok":
            failed.append(view["name"])
        print(f"{view['name']:<22} {state}  {time.time() - started:5.1f} s", flush=True)
    (out / "look.txt").write_text(args.look + (" " + args.extra if args.extra else "") + "\n", encoding="utf-8")
    if failed:
        sys.exit("failed: " + ", ".join(failed) + " (see " + str(out / "logs") + ")")


def cmd_moving(args):
    """Each view walked forward and turned through `frames` frames at a fixed step, for `steadiness`."""
    views = load_views(args.only)
    out, base = capture_setup(args)
    extra = args.extra.split() if args.extra else []
    failed = []
    for view in views["views"]:
        if view.get("still"):
            continue
        folder = out / "moving" / view["name"]
        if folder.exists():
            shutil.rmtree(folder)
        folder.mkdir(parents=True)
        command = base + view_args(view) + ["--walk", "--hold", "W", "--turn", str(views["moving"]["turn"]),
                                            "--frames", str(views["moving"]["lead"]), "--sequence",
                                            str(views["moving"]["frames"]), "--fps", str(views["moving"]["fps"])] + \
            extra + ["--screenshot", str(folder / "f.png")]
        ok = run_quiet(command, out / "logs" / (view["name"] + "_moving.log"), args.timeout)
        count = len(list(folder.glob("f_*.png")))
        state = "ok" if ok and count == views["moving"]["frames"] else "FAILED"
        if state != "ok":
            failed.append(view["name"])
        print(f"{view['name']:<22} {state}  {count} frames", flush=True)
    if failed:
        sys.exit("failed: " + ", ".join(failed))


# Numbers.

def magick(*args):
    return subprocess.run(["magick", *args], check=True, capture_output=True).stdout


def image_size(path):
    w, h = magick(str(path), "-format", "%w %h", "info:").split()
    return int(w), int(h)


def luma_numbers(histogram, count):
    mean = sum(level * n for level, n in histogram.items()) / count
    deviation = (sum(n * (level - mean) ** 2 for level, n in histogram.items()) / count) ** 0.5
    seen, median = 0, 0
    for level in sorted(histogram):
        seen += histogram[level]
        if seen * 2 >= count:
            median = level
            break
    return mean, median, deviation


class Picture:
    """A picture read once: its luma (Rec. 601, of the encoded values, 8-bit levels) and its
    saturation and brightness (HSB), a byte a pixel each."""

    def __init__(self, path):
        self.width, self.height = image_size(path)
        self.luma = magick(str(path), "-alpha", "off", "-grayscale", "Rec601Luma", "-depth", "8", "gray:-")
        count = self.width * self.height
        hsb = magick(str(path), "-alpha", "off", "-colorspace", "HSB", "-separate", "-depth", "8", "gray:-")
        self.saturation, self.brightness = hsb[count:2 * count], hsb[2 * count:3 * count]

    def crop(self, plane, rect):
        """`rect` is x, y, w, h as fractions of the picture."""
        x, y = round(rect[0] * self.width), round(rect[1] * self.height)
        w, h = max(1, round(rect[2] * self.width)), max(1, round(rect[3] * self.height))
        w, h = min(w, self.width - x), min(h, self.height - y)
        return b"".join(plane[(y + row) * self.width + x:(y + row) * self.width + x + w] for row in range(h))

    def whole(self):
        mean, median, _ = luma_numbers(collections.Counter(self.luma), len(self.luma))
        return mean, median

    def numbers(self, rect):
        """A region's numbers. Luma: mean, median, deviation, the share of pixels at 250 or over;
        the mean saturation (percent) of the pixels whose brightest channel is over 32."""
        gray = self.crop(self.luma, rect)
        histogram = collections.Counter(gray)
        mean, median, deviation = luma_numbers(histogram, len(gray))
        lit = [s for s, b in zip(self.crop(self.saturation, rect), self.crop(self.brightness, rect)) if b > 32]
        return {"mean": mean, "median": median, "dev": deviation,
                "white": 100.0 * sum(n for level, n in histogram.items() if level >= 250) / len(gray),
                "sat": 100.0 * sum(lit) / (255.0 * len(lit)) if lit else 0.0}


def judge(kind, a, b):
    """What a change may not do to a region of this kind (docs/VISUAL_PLAN.md's guardrails): the marks."""
    marks = []
    if kind == "dark" and abs(b["median"] - a["median"]) > 1 and abs(b["mean"] - a["mean"]) > 1.0:
        marks.append("dark moved")
    if kind == "sign":
        if b["dev"] < 0.9 * a["dev"]:
            marks.append("contrast lost")
        if b["white"] > a["white"] + 2.0:
            marks.append("clipped")
    if kind == "neon" and b["sat"] < a["sat"] - 5.0:
        marks.append("colour lost")
    if kind == "lit" and b["mean"] < a["mean"] - 2.0:
        marks.append("lit dimmed")
    return marks


def cmd_compare(args):
    views = load_views(args.only)
    a_dir, b_dir = Path(args.out) / args.set_a, Path(args.out) / args.set_b
    print(f"{'view / region':<34}{'kind':<6}  {args.set_a + ' -> ' + args.set_b}")
    print(f"{'':<40}  {'mean':>13} {'median':>9} {'deviation':>13} {'% white':>11} {'saturation':>13}")
    marked = 0
    for view in views["views"]:
        a, b = a_dir / (view["name"] + ".png"), b_dir / (view["name"] + ".png")
        if not a.exists() or not b.exists():
            print(f"{view['name']:<34}missing in " + (args.set_a if not a.exists() else args.set_b))
            continue
        pa, pb = Picture(a), Picture(b)
        (mean_a, median_a), (mean_b, median_b) = pa.whole(), pb.whole()
        marks = ["view's median moved"] if abs(median_b - median_a) > 1 else []
        marked += len(marks)
        print(f"{view['name']:<34}{'view':<6}  {mean_a:6.1f}>{mean_b:6.1f} {median_a:4d}>{median_b:4d}"
              f"{'':<41}{'  << ' + ', '.join(marks) if marks else ''}")
        for name, region in view.get("regions", {}).items():
            na, nb = pa.numbers(region["rect"]), pb.numbers(region["rect"])
            marks = judge(region.get("kind", ""), na, nb)
            marked += len(marks)
            print(f"  {name:<32}{region.get('kind', ''):<6}  {na['mean']:6.1f}>{nb['mean']:6.1f} "
                  f"{na['median']:4d}>{nb['median']:4d} {na['dev']:6.1f}>{nb['dev']:6.1f} "
                  f"{na['white']:5.1f}>{nb['white']:5.1f} {na['sat']:6.1f}>{nb['sat']:6.1f}"
                  f"{'  << ' + ', '.join(marks) if marks else ''}")
    print(f"{marked} marked")


def cmd_times(args):
    """The GPU's time by pass (docs/RENDERING.md#gpu-pass-times) as each view's capture printed it,
    in milliseconds a frame: a column a view, a row a pass."""
    views = load_views(args.only)
    table, order, shown = {}, [], []
    for view in views["views"]:
        log = Path(args.out) / args.set / "logs" / (view["name"] + ".log")
        if not log.exists():
            continue
        passes, inside = {}, False
        for line in log.read_text(encoding="utf-8", errors="replace").splitlines():
            if line.startswith("gpu: "):
                passes["all"], inside = float(line.split()[1]), True
            elif inside and line.startswith("  ") and ": " in line:
                name, _, value = line.strip().rpartition(": ")
                passes[name] = float(value.split()[0])
            elif inside:
                break
        if passes:
            shown.append(view["name"])
            table[view["name"]] = passes
            order += [name for name in passes if name not in order]
    if not shown:
        sys.exit("no times in " + str(Path(args.out) / args.set / "logs"))
    short = [name.split("_")[0] + "_" + name.split("_")[-1] for name in shown]
    print(f"{'pass':<28}" + "".join(f"{name[:11]:>12}" for name in short))
    for name in order:
        values = [table[view].get(name, 0.0) for view in shown]
        if max(values) < 0.05:
            continue  # Nothing to speak of.
        print(f"{name:<28}" + "".join(f"{value:12.2f}" for value in values))


def cmd_steadiness(args):
    """How much each moving view changes from frame to frame, in mean 8-bit levels a pixel: a change
    that flickers, pops or twinkles raises it over the other set's."""
    views = load_views(args.only)
    print(f"{'view':<24}{args.set_a:>18}{args.set_b:>18}   (mean, worst frame step)")
    for view in views["views"]:
        if view.get("still"):
            continue
        row = []
        for name in (args.set_a, args.set_b):
            frames = sorted((Path(args.out) / name / "moving" / view["name"]).glob("f_*.png"))
            if len(frames) < 2:
                row.append("missing")
                continue
            steps = []
            for before, after in zip(frames, frames[1:]):
                value = magick(str(before), str(after), "-alpha", "off", "-compose", "difference", "-composite",
                               "-colorspace", "Gray", "-format", "%[fx:mean*255]", "info:")
                steps.append(float(value))
            row.append(f"{statistics.mean(steps):6.2f} {max(steps):6.2f}")
        print(f"{view['name']:<24}{row[0]:>18}{row[1]:>18}")


def cmd_sheet(args):
    """Regions of two sets side by side, one row a region, each row labelled."""
    views = {v["name"]: v for v in load_views("all")["views"]}
    rows = []
    work = Path(args.out) / "_sheet"
    work.mkdir(parents=True, exist_ok=True)
    for i, item in enumerate(args.regions.split(",")):
        view_name, _, region_name = item.partition(":")
        view = views.get(view_name) or sys.exit("no such view: " + view_name)
        if region_name in ("", "all"):
            rect = [0, 0, 1, 1]
        elif region_name[0].isdigit():
            rect = [float(v) for v in region_name.split("/")]  # x/y/w/h, as fractions.
            region_name = "all"
        else:
            rect = view["regions"][region_name]["rect"]
        cells = []
        for name in (args.set_a, args.set_b):
            picture = Path(args.out) / name / (view_name + ".png")
            w, h = image_size(picture)
            x, y = round(rect[0] * w), round(rect[1] * h)
            rw, rh = max(1, round(rect[2] * w)), max(1, round(rect[3] * h))
            cell = work / f"cell_{i}_{name}.png"
            magick(str(picture), "-crop", f"{rw}x{rh}+{x}+{y}", "+repage", "-resize", f"{args.cell}x{args.cell}>",
                   "-background", "#101010", "-fill", "#d0d0d0", "-pointsize", "22",
                   f"label:{name}: {view_name}" + (f" / {region_name}" if region_name not in ("", "all") else ""),
                   "-gravity", "West", "-append", str(cell))
            cells.append(str(cell))
        row = work / f"row_{i}.png"
        magick(*cells, "-background", "#101010", "-bordercolor", "#101010", "-border", "6", "+append", str(row))
        rows.append(str(row))
    title = []
    if args.title:
        title = ["-background", "#101010", "-fill", "#f0f0f0", "-pointsize", "30", f"label:{args.title}"]
    magick(*title, *rows, "-background", "#101010", "-gravity", "West", "-append", args.sheet)
    shutil.rmtree(work)
    print(args.sheet)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", default=str(HERE / "views_out"), help="where the sets are kept")
    sub = parser.add_subparsers(dest="command", required=True)
    for name, function in (("capture", cmd_capture), ("moving", cmd_moving)):
        p = sub.add_parser(name)
        p.add_argument("set")
        p.add_argument("--look", choices=("played", "original"), default="played")
        p.add_argument("--only")
        p.add_argument("--extra", help="more arguments for the program, as one string")
        p.add_argument("--game")
        p.add_argument("--exe")
        p.add_argument("--config", help="a config.cfg to use in place of the player's")
        p.add_argument("--size", default="2560x1600")
        p.add_argument("--timeout", type=float, default=240.0)
        p.set_defaults(function=function)
    for name, function in (("compare", cmd_compare), ("steadiness", cmd_steadiness)):
        p = sub.add_parser(name)
        p.add_argument("set_a")
        p.add_argument("set_b")
        p.add_argument("--only")
        p.set_defaults(function=function)
    p = sub.add_parser("times")
    p.add_argument("set")
    p.add_argument("--only")
    p.set_defaults(function=cmd_times)
    p = sub.add_parser("sheet")
    p.add_argument("set_a")
    p.add_argument("set_b")
    p.add_argument("sheet")
    p.add_argument("--regions", required=True,
                   help="VIEW:REGION,... (VIEW alone or VIEW:all: the whole view; VIEW:x/y/w/h: that part of it)")
    p.add_argument("--title")
    p.add_argument("--cell", type=int, default=1100, help="the most a cell measures, in pixels")
    p.set_defaults(function=cmd_sheet)
    args = parser.parse_args()
    args.function(args)


if __name__ == "__main__":
    main()
