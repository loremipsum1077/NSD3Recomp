# SPDX-License-Identifier: GPL-3.0-or-later
"""run.py: plays a campaign act unattended and reports which quests the game could finish.

    python tools/autotest/run.py --exe <build>/d3.exe --save <test save folder> \
        --plan tools/autotest/act1.json --out <scratch folder> [--only SkeletonKing,...] [--hidden]

One game session for the whole plan. The test save is copied to a scratch folder first (the
original is never played); it must be a save that has already accepted the first-run license
and has a hero. The runner switches the hero to Campaign through Game Settings, enters the
game, and then, for each segment of the plan:

  1. jumps the campaign to the segment's quest and step with the cheats' "quest" command
     (src/mods/cheats.cpp; the game force-completes the main quests before it),
  2. warps the hero to the segment's world,
  3. tries to finish the step with what a test can do from outside: the plan's actions
     (goto an actor, interact, attack with the controller's A button, cheat commands) or,
     with "solve", by reading the step's objectives from the game (kill a named monster or an
     actor group, use a gizmo, enter a world, talk to someone) and acting on them,
  4. records whether the quest step advanced, the world the hero is in, any crash, failed
     check or error lines the game logged meanwhile, how long it took, and one screenshot.

At the end it writes <out>/<label>/summary.json and report.md. The hero takes no damage and
kills with one hit (the save's mods.txt is set so), so a segment tests the game's quest and
encounter logic, not the hero's strength.

Game data, saves and screenshots stay in the scratch folder: nothing of them goes into this
repository. Waits while three games already run on the computer.
"""
import argparse
import datetime
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import time

HERE = pathlib.Path(__file__).resolve().parent
GAME_NAMES = ("d3.exe", "sanctuary-probe.exe")
MAX_GAMES = 3
BAD_LINE = re.compile(r"check failed|Crash:|out of mem|failed to alloc|assert|d3\.exe\+0x|SIGSEGV|exception", re.I)
ERROR_LINE = re.compile(r"\berror\b", re.I)


def running_games():
    if os.name != "nt":
        return 0
    out = subprocess.run(["tasklist", "/fo", "csv", "/nh"], capture_output=True, text=True, check=False).stdout.lower()
    return sum(out.count(f'"{name}"') for name in GAME_NAMES)


def copy_save(source, target):
    """A fresh copy of the test save, with a network share's Hidden marks cleared (the game
    cannot rewrite a hidden marker file and refuses the folder)."""
    shutil.rmtree(target, ignore_errors=True)
    shutil.copytree(source, target)
    if os.name == "nt":
        subprocess.run(["attrib", "-h", "-r", "-s", str(target / "*"), "/s", "/d"], capture_output=True, check=False)


def set_lines(path, values):
    """name = value lines in a mods.txt-style file, kept or added."""
    lines = path.read_text(errors="replace").splitlines() if path.exists() else []
    for name, value in values.items():
        for i, line in enumerate(lines):
            if line.split("=")[0].strip() == name:
                lines[i] = f"{name} = {value}"
                break
        else:
            lines.append(f"{name} = {value}")
    path.write_text("\n".join(lines) + "\n")


class Game:
    """One running copy of the game, driven through its input file and the cheats' files."""

    def __init__(self, exe, save, logs, shots, hidden):
        self.exe, self.save, self.logs, self.shots, self.hidden = exe, save, logs, shots, hidden
        self.cheats = save / "cheats"
        self.input = logs / "input.txt"
        self.err = logs / "game.log"
        self.proc = None

    def start(self):
        while running_games() >= MAX_GAMES:
            print("three games are running: waiting", flush=True)
            time.sleep(30)
        self.logs.mkdir(parents=True, exist_ok=True)
        self.input.write_text("")
        env = dict(os.environ)
        env.update({
            "D3_SAVE_DIR": str(self.save), "D3_WINDOWED": "1", "D3_INPUT_FILE": str(self.input),
            "D3_HERO_NO_DAMAGE": "1", "SDL_WINDOW_NO_ACTIVATION_WHEN_SHOWN": "1",
            "SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS": "1", "D3_LDN_DATA_PORT": "41790",
        })
        if self.hidden:
            env["D3_WINDOW_HIDDEN"] = "1"
        self.errfile = open(self.err, "wb")
        self.proc = subprocess.Popen([str(self.exe)], cwd=str(self.exe.parent), env=env,
                                     stdout=subprocess.DEVNULL, stderr=self.errfile)
        if not self.hidden:
            # Off the screen, so it does not cover the monitor (Vulkan has no frame capture of
            # its own, so screenshots come from the window: it can't be hidden for them).
            for _ in range(20):
                r = subprocess.run([sys.executable, "-I", str(HERE / "offscreen.py"), str(self.proc.pid), "4000"],
                                   capture_output=True, text=True)
                if r.stdout.strip():
                    break
                time.sleep(1)

    def alive(self):
        return self.proc is not None and self.proc.poll() is None

    def log_text(self):
        return self.err.read_bytes().decode("utf-8", "replace")

    def wait_log(self, needle, seconds):
        end = time.time() + seconds
        while time.time() < end:
            if needle in self.log_text():
                return True
            if not self.alive():
                return False
            time.sleep(1)
        return False

    def press(self, *keys, gap=0.35):
        """Controller buttons, one a line, as D3_INPUT_FILE takes them (each held 0.1 s,
        0.35 s apart)."""
        with open(self.input, "a") as f:
            f.write("".join(k + "\n" for k in keys))
        time.sleep(len(keys) * gap)

    def command(self, *lines, timeout=20):
        """Cheat commands through <save>/cheats/commands.txt; waits until the game took them."""
        path = self.cheats / "commands.txt"
        end = time.time() + timeout
        while path.exists() and time.time() < end:
            time.sleep(0.2)
        tmp = self.cheats / "commands.tmp"
        tmp.write_text("".join(line + "\n" for line in lines))
        os.replace(tmp, path)
        while path.exists() and time.time() < end and self.alive():
            time.sleep(0.2)
        time.sleep(0.6)  # status.json is written right after

    def status(self):
        for _ in range(10):
            try:
                return json.loads((self.cheats / "status.json").read_text(errors="replace"))
            except (OSError, ValueError):
                time.sleep(0.3)
        return {}

    def quest(self, name):
        for q in self.status().get("quests", {}).get("quests", []):
            if q["name"] == name:
                return q
        return {}

    def shot(self, name):
        if self.hidden or not self.alive():
            return None
        out = self.shots / f"{name}.png"
        subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(HERE / "shot.ps1"),
                        "-Out", str(out), "-ProcId", str(self.proc.pid)], capture_output=True, timeout=60)
        return str(out) if out.exists() else None

    def quit(self):
        if not self.alive():
            return
        subprocess.run(["powershell", "-NoProfile", "-Command",
                        f"$p=Get-Process -Id {self.proc.pid} -ErrorAction SilentlyContinue; if($p){{[void]$p.CloseMainWindow()}}"],
                       capture_output=True)
        try:
            self.proc.wait(timeout=30)
        except subprocess.TimeoutExpired:
            self.proc.kill()
        self.errfile.close()


def objective_actions(objective, hints):
    """What a test can do for one objective of the current step: cheat commands and presses."""
    kind, target, text = objective.get("type"), objective.get("target", ""), objective.get("text", "")
    hint = hints.get(f"{kind}:{target or text}")
    if hint:
        return hint
    if kind == "kill_monster" and target:
        return [{"cmd": ["goto reset", f"goto ={target}"]}, {"wait": 1}, {"press": ["A"] * 6}]
    if kind == "kill_group" and text:
        return [{"cmd": [f"goto group {text}"]}, {"press": ["A"] * 4}, {"cmd": ["goto"]}, {"press": ["A"] * 4}]
    if kind and kind.startswith("kill"):
        return [{"cmd": ["goto"]}, {"press": ["A"] * 5}]
    if kind == "interact_gizmo" and target:
        return [{"cmd": ["goto reset", f"goto ={target}"]}, {"wait": 1}, {"press": ["A"]}, {"wait": 3}]
    if kind == "conversation" and target:
        # The speaker is usually the first part of the conversation's name (Cain_StrangerIntro);
        # the first press after a warp is often lost, so A twice; B skips each line ([Esc]).
        return talk(target.split("_")[0])
    if kind == "enter_world" and target:
        return [{"cmd": [f"world {target}"]}, {"wait": 12}]
    return [{"wait": 3}, {"press": ["B"]}]


def talk(npc):
    return [{"cmd": ["goto reset", f"goto {npc}"]}, {"wait": 1.5}, {"press": ["A"]}, {"wait": 1}, {"press": ["A"]},
            {"wait": 2}] + [{"press": ["B"]}, {"wait": 1.2}] * 8


def segment_key(game, quest):
    q = game.quest(quest)
    return (q.get("state"), q.get("step"))


def run_actions(game, actions, quest, start_key, deadline, hints, notes):
    """Plays a segment's actions; stops early once the quest step moved."""
    for action in actions:
        if time.time() > deadline or not game.alive():
            return
        if "cmd" in action:
            game.command(*action["cmd"])
        if "press" in action:
            game.press(*action["press"])
        if "talk" in action:
            run_actions(game, talk(action["talk"]), quest, start_key, deadline, hints, notes)
        if "walk" in action:
            # {"walk": ["W", "A"], "seconds": 1.5}: keyboard keys held (KEYDOWN/KEYUP), to step into a trigger.
            game.press(*[f"KEYDOWN {k}" for k in action["walk"]])
            time.sleep(action.get("seconds", 1))
            game.press(*[f"KEYUP {k}" for k in action["walk"]])
        if "wait" in action:
            time.sleep(action["wait"])
        if "repeat" in action:
            # {"repeat": [...], "until_moved": true, "times": n}
            for _ in range(action.get("times", 10)):
                if time.time() > deadline or not game.alive() or segment_key(game, quest) != start_key:
                    break
                run_actions(game, action["repeat"], quest, start_key, deadline, hints, notes)
        if action.get("solve"):
            solve(game, quest, start_key, deadline, hints, notes, action.get("steps", 1))
        if action.get("stop_when_moved", True) and "repeat" not in action and segment_key(game, quest) != start_key and action.get("final", False):
            return


def solve(game, quest, start_key, deadline, hints, notes, steps):
    """Reads the current step's objectives and acts on the first unfinished one, until the
    quest has moved on <steps> steps or the time is up."""
    moved = 0
    key = segment_key(game, quest)
    while time.time() < deadline and game.alive():
        q = game.quest(quest)
        objectives = [o for o in q.get("objectives", []) if not o.get("done")]
        if not objectives:
            time.sleep(2)
        else:
            # The first objective set is the usual path; the others are shortcuts.
            obj = objectives[0]
            notes.append(f"step {q.get('step')} {q.get('step_name')}: {obj.get('type')} {obj.get('target') or obj.get('text')}")
            run_actions(game, objective_actions(obj, hints), quest, key, deadline, hints, notes)
        now = segment_key(game, quest)
        if now != key:
            moved += 1
            key = now
            if moved >= steps or now[0] == "completed":
                return


def new_bad_lines(game, offset):
    text = game.log_text()
    lines = text[offset:].splitlines()
    bad = [l for l in lines if BAD_LINE.search(l)]
    errors = [l for l in lines if ERROR_LINE.search(l) and not BAD_LINE.search(l)]
    return bad, errors, len(text)


def enter_campaign(game, plan):
    """Title screen -> main menu -> Game Settings -> Campaign, the act's first quest, the
    plan's difficulty -> Continue, then past the act's opening movie."""
    if not game.wait_log("started fine", 240):
        raise RuntimeError("the game did not start")
    time.sleep(12)
    game.press("A")
    time.sleep(6)
    for key in plan.get("menu", []):
        game.press(key)
        time.sleep(1.5)
    game.shot("00-menu")
    game.press("A")  # Continue
    end = time.time() + 120
    while time.time() < end and not game.status().get("in_game"):
        time.sleep(2)
    time.sleep(plan.get("movie_wait", 3))
    game.press("B")  # the opening movie
    time.sleep(5)
    game.command("quest")
    return bool(game.status().get("in_game"))


def run_segment(game, seg, plan, index, notes_all):
    quest = seg["quest"]
    label = f"{index:02d}-{quest}" + (f"-{seg['step']}" if "step" in seg else "")
    print(f"{label}: {seg.get('title', '')}", flush=True)
    offset = len(game.log_text())
    t0 = time.time()
    notes = []
    for line in seg.get("setup", []):
        game.command(line)
    if seg.get("world_first") and seg.get("world"):
        game.command(f"world {seg['world']}")
        time.sleep(seg.get("world_wait", 15))
        for line in seg.get("setup_after_world", []):
            game.command(line)
        time.sleep(2 if seg.get("setup_after_world") else 0)
    # A segment without a step carries on from where the one before left the quest.
    if "step" in seg or seg.get("jump"):
        game.command(f"quest {quest}" + (f" {seg['step']}" if "step" in seg else ""))
    if seg.get("world") and not seg.get("world_first"):
        game.command(f"world {seg['world']}")
        time.sleep(seg.get("world_wait", 15))
    for line in seg.get("after_jump", []):
        game.command(line)
    start = game.quest(quest)
    start_key = (start.get("state"), start.get("step"))
    deadline = t0 + seg.get("budget", 120)
    run_actions(game, seg.get("actions", [{"solve": True}]), quest, start_key, deadline, plan.get("hints", {}), notes)
    time.sleep(seg.get("settle", 2))
    end = game.quest(quest)
    status = game.status()
    shot = game.shot(label)
    bad, errors, _ = new_bad_lines(game, offset)
    want = seg.get("expect_step")
    advanced = (end.get("state"), end.get("step")) != start_key
    ok = advanced if want is None else (end.get("step") == want or (want == "completed" and end.get("state") == "completed"))
    result = {
        "segment": label, "title": seg.get("title", ""), "quest": quest, "objective_kinds": seg.get("kinds", []),
        "start_step": start.get("step"), "start_step_name": start.get("step_name"),
        "end_step": end.get("step"), "end_step_name": end.get("step_name"), "end_state": end.get("state"),
        "expected_step": want, "advanced": advanced, "passed": bool(ok) and game.alive() and not bad,
        "world": status.get("world"), "world_ok": (not seg.get("world")) or status.get("world") == seg.get("world") or bool(seg.get("world_may_change")),
        "seconds": round(time.time() - t0, 1), "game_alive": game.alive(), "bad_lines": bad[:20],
        "error_lines": errors[:20], "screenshot": shot, "notes": notes[-12:],
    }
    print(f"  {'PASS' if result['passed'] else 'FAIL'}: step {result['start_step']} -> {result['end_step']} "
          f"({result['end_step_name']}), {result['seconds']} s, world {result['world']}", flush=True)
    return result


def write_report(folder, plan, results, meta):
    summary = {"meta": meta, "segments": results,
               "passed": sum(1 for r in results if r["passed"]), "total": len(results)}
    (folder / "summary.json").write_text(json.dumps(summary, indent=2))
    lines = [f"# Unattended {plan.get('name', 'campaign')} run", "",
             f"Build: `{meta['exe_label']}`, {meta['started']}, {meta['seconds']} s in all, "
             f"{summary['passed']} of {summary['total']} segments passed.", "",
             "| Segment | Quest step | Result | Step after | Time | World | Problems |",
             "| --- | --- | --- | --- | --- | --- | --- |"]
    for r in results:
        problems = "; ".join((r["bad_lines"] + r["error_lines"])[:2]).replace("|", "/")[:120] or ("game closed" if not r["game_alive"] else "")
        lines.append(f"| {r['title'] or r['quest']} | {r['start_step']} {r['start_step_name']} | "
                     f"{'pass' if r['passed'] else 'FAIL'} | {r['end_step']} {r['end_step_name']} ({r['end_state']}) | "
                     f"{r['seconds']} s | {r['world']} | {problems} |")
    (folder / "report.md").write_text("\n".join(lines) + "\n")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--exe", type=pathlib.Path, required=True)
    ap.add_argument("--save", type=pathlib.Path, required=True, help="the test save; copied, never played itself")
    ap.add_argument("--plan", type=pathlib.Path, required=True)
    ap.add_argument("--out", type=pathlib.Path, required=True, help="scratch folder for the report and screenshots")
    ap.add_argument("--work", type=pathlib.Path, help="where the save copy and the game log live while it runs "
                    "(a local disk: a network share slows the game); default <out>/<label>/work")
    ap.add_argument("--label", default=datetime.datetime.now().strftime("run-%Y%m%d-%H%M%S"))
    ap.add_argument("--only", help="comma-separated quest names or segment numbers to play")
    ap.add_argument("--hidden", action="store_true", help="D3_WINDOW_HIDDEN=1 (no screenshots then)")
    ap.add_argument("--keep-open", action="store_true", help="leave the game running at the end")
    args = ap.parse_args()

    plan = json.loads(args.plan.read_text())
    folder = args.out / args.label
    shots = folder / "shots"
    shots.mkdir(parents=True, exist_ok=True)
    work = (args.work or folder / "work") / args.label
    save = work / "save"
    copy_save(args.save, save)
    set_lines(save / "mods.txt", plan.get("mods", {"no_damage": 1, "one_hit_kill": 1}))
    (save / "cheats").mkdir(exist_ok=True)
    (save / "cheats" / "rules.txt").write_text("".join(f"{r}\n" for r in plan.get("rules", [])))

    game = Game(args.exe.resolve(), save.resolve(), work.resolve(), shots, args.hidden)
    t0 = time.time()
    meta = {"exe_label": args.exe.parent.name + "/" + args.exe.name, "started": datetime.datetime.now().isoformat(timespec="seconds"),
            "plan": args.plan.name}
    results = []
    try:
        game.start()
        if not enter_campaign(game, plan):
            raise RuntimeError("never got into a game")
        game.shot("01-in-game")
        only = set(args.only.split(",")) if args.only else None
        for i, seg in enumerate(plan["segments"], 1):
            if only and seg["quest"] not in only and str(i) not in only:
                continue
            if not game.alive():
                break
            results.append(run_segment(game, seg, plan, i, None))
    finally:
        meta["seconds"] = round(time.time() - t0, 1)
        meta["game_alive_at_end"] = game.alive()
        if not args.keep_open:
            game.quit()
        if game.err.exists():
            shutil.copy(game.err, folder / "game.log")
        write_report(folder, plan, results, meta)
        print(f"report: {folder / 'report.md'}")
    return 0 if results and all(r["passed"] for r in results) else 1


if __name__ == "__main__":
    sys.exit(main())
