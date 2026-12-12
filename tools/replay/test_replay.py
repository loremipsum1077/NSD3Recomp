"""No console data or emulator required. Set D3_DECOMP_DIR for C++ checks."""
from collections import Counter
import contextlib
import io
import os
from pathlib import Path
import runpy
import sys
import tempfile
import unittest
from unittest.mock import patch

import check


class CheckTests(unittest.TestCase):
    def test_all_cases_and_fixture_counts(self):
        expected = {"rng": 64, "difficulty": 4200, "loot": 515, "sno": 12,
                    "ancient": 213, "legendary": 278, "affix": 331, "drop": 520}
        self.assertEqual(set(check.CASES), set(expected))
        for seed in (42, 0xffffffff):
            counts = Counter(line.split()[0] for line in check.commands("all", seed))
            self.assertEqual(counts.pop("seed"), len(expected))
            self.assertEqual(counts.pop("register"), 3)

            self.assertEqual(dict(counts), expected)

    def test_all_includes_drop_once(self):
        for seed in (42, 0xffffffff):
            calls = [line for line in check.commands("all", seed) if line.startswith("drop ")]
            self.assertEqual(calls, list(check.commands("drop", seed))[1:])
            self.assertEqual(len(calls), 520)

    def test_first_difference_and_truncation(self):
        self.assertIsNone(check.difference(["one"], ["one"]))
        msg = check.difference(["one", "two", "three"], ["one", "other", "also"])
        self.assertIn("line 2", msg)
        self.assertIn("other", msg)
        self.assertNotIn("also", msg)
        for a, b in [(["x"], []), ([], ["x"])]:
            self.assertIn("<EOF>", check.difference(a, b))

    def test_reject_wrong_build_before_translation(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "bad"
            p.write_bytes(b"not an ELF")
            args = ["check", "--decomp", tmp, "--out", tmp + "/out", "--elf", str(p)]
            with patch.object(sys, "argv", args), contextlib.redirect_stderr(io.StringIO()) as err:
                self.assertEqual(check.main(), 2)
            self.assertIn("SHA-256", err.getvalue())
            self.assertFalse((p.parent / "out").exists())

    def test_mismatch_exit_and_text(self):
        # A synthetic failure exercises the reporter, not console fidelity.
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp) / "out"
            args = ["check", "--case", "rng", "--out", str(out), "--decomp", tmp, "--elf", "unused"]
            with patch.object(sys, "argv", args), patch.object(check, "build"), \
                    patch.object(check, "candidate", return_value=["1 2 3"] * 64), \
                    patch.object(check, "Oracle") as oracle, contextlib.redirect_stdout(io.StringIO()) as log:
                oracle.return_value.run.return_value = ["1 2 3", "2 3 4"] + ["1 2 3"] * 62
                self.assertEqual(check.main(), 1)
            self.assertIn("line 2", log.getvalue())
            self.assertNotEqual((out / "decomp.txt").read_text(), (out / "switch.txt").read_text())


@unittest.skipUnless(os.environ.get("D3_DECOMP_DIR"), "set D3_DECOMP_DIR for C++ checks")
class SourceTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.root = Path(os.environ["D3_DECOMP_DIR"]).resolve()
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.exe = check.build(cls.root, Path(tmp.name))

    def trace(self, case, seed=42):
        lines = list(check.commands(case, seed))
        values = check.candidate(self.exe, lines)
        self.assertEqual(len(values), sum(s.startswith(case + " ") or s == case for s in lines))
        return [tuple(map(int, value.split())) for value in values]

    def test_rng(self):
        draws = self.trace("rng")
        self.assertEqual(len(draws), 64)
        self.assertEqual(draws, self.trace("rng"))
        self.assertNotEqual(draws, self.trace("rng", 0xffffffff))
        self.assertGreater(len(set(draws)), 1)

    def test_affix_selection_and_upgrades(self):
        commands = list(check.commands("affix", 42))[1:]
        rows = self.trace("affix")
        self.assertEqual(len(rows), 331)
        traces = {}
        for command, row in zip(commands, rows):
            traces.setdefault(command.split()[1], []).append(row[:-2])
        for name in ("empty", "negative", "zero"):
            self.assertEqual(traces[name], [(-1, 7)])
        self.assertEqual(traces["singleton"], [(1, 3, 1)])
        self.assertEqual(traces["skip-zero"], [(2, 2, 1, 2)])
        self.assertEqual(traces["exhausted"], [(2, 7, 1, 2)])
        # Output ID may change on uprank; type remains the pre-upgrade type.
        self.assertEqual(traces["legendary"], [(2, 1, 1, 1)])
        for name in ("ancient", "primal"):
            self.assertEqual(traces[name], [(3, 1, 1, 1, 2)])
        self.assertEqual(traces["missing-upgrade"], [(1, 2, 1, 1)])
        self.assertEqual(traces["end-of-chain"], [(1, 3, 1, 1, 1)])
        self.assertEqual(set(traces["player-first"]), {(2, 2, 1, 2)})
        self.assertEqual(set(traces["player-last"]), {(1, 1, 1)})
        for name, expected in (("mask", {1, 3}), ("modulo", {1, 2, 3}), ("hireling", {1, 2})):
            self.assertEqual({r[0] for r in traces[name]}, expected)
            for picked, kind, *visited in traces[name]:
                self.assertEqual(kind, picked)
                self.assertEqual(visited, list(range(1, picked + 1)))

    def test_affix_consumes_one_draw_per_positive_total(self):
        for seed in (42, 0xffffffff):
            rows = self.trace("affix", seed)
            self.assertEqual(len({r[-2:] for r in rows[:3]}), 1)
            self.assertEqual(rows[0][-2], seed)
            draws = check.candidate(self.exe, [f"seed {seed}"] + ["rng"] * (len(rows) - 3))
            self.assertEqual([r[-2:] for r in rows[3:]],
                             [tuple(map(int, d.split()[1:])) for d in draws])

    def test_difficulty(self):
        commands = list(check.commands("difficulty", 42))[1:]
        rows = dict(zip(commands, self.trace("difficulty")))
        for tier in (17, 18, 19):  # Torment XIV–XVI
            self.assertEqual(rows[f"difficulty 70 0 {tier} 0"][0], 1)
            self.assertEqual(rows[f"difficulty 69 75 {tier} 0"][0], 0)
            self.assertEqual(rows[f"difficulty 70 0 {tier} 1"][0], 0)
            self.assertEqual(rows[f"difficulty 70 75 {tier} 1"][0], 1)

    def test_loot(self):
        rolls = self.trace("loot")
        self.assertEqual(len(rolls), 515)
        self.assertTrue(all(r[0] == -1 for r in rolls[:3]))
        self.assertTrue(all(r[0] >= 0 for r in rolls[3:5]))
        self.assertEqual(len({r[1:] for r in rolls[:5]}), 1)
        self.assertNotEqual(rolls[5][1:], rolls[4][1:])
        self.assertTrue(any(r[0] >= 0 for i, r in enumerate(rolls[3:]) if i % 16 >= 2))
        self.assertTrue(any(r[0] < 0 for r in rolls[5:]))

    def test_ancient_eligibility_and_first_reward(self):
        rows = self.trace("ancient")
        self.assertEqual(len(rows), 213)
        named = {line.split()[1]: row for line, row in zip(check.ancient_commands(), rows)}
        self.assertEqual(len({r[-2:] for r in rows[:6]}), 1)  # no draws on early returns
        self.assertEqual(named["forced-item"][:3], (1, 0, 0))
        self.assertEqual(named["craft"][-2:], self.trace("rng")[0][-2:])
        for label in ("craft", "override-up", "tier-zero", "tier-clamped", "no-primal"):
            self.assertEqual(named[label][:3], (1, 0, 0), label)
        for label in ("disabled", "underlevel", "mundane", "unequippable", "low-crafter",
                      "below-torment", "override-down", "solo-failed", "group", "off-season",
                      "no-looter"):
            self.assertEqual(named[label][:3], (0, 0, 0), label)
        self.assertEqual(named["solo-first"][:3], (2, 1, 1))
        self.assertEqual(named["solo-first-wins"][:3], (2, 1, 1))
        self.assertEqual(named["solo-again"][:3], (0, 0, 1))
        self.assertEqual(named["solo-below"][1:3], (0, 0))

    def test_random_ancient_and_primal_rolls(self):
        rows = self.trace("ancient")
        labels = [line.split()[1] for line in check.ancient_commands()]
        for label, ranks in [("ancient-roll", {0, 1}), ("primal-roll", {1, 2}),
                             ("rift-roll", {0, 1, 2})]:
            samples = [r for r, tag in zip(rows, labels) if tag == label]
            self.assertEqual(len(samples), 64)
            self.assertEqual({r[0] for r in samples}, ranks)
            self.assertTrue(all(r[1:3] == (0, 0) for r in samples))

    def test_legendary_filters_and_receipt(self):
        rows = self.trace("legendary")
        commands = list(check.legendary.commands())
        self.assertEqual(len(rows), 278)
        by_name = {line.split()[1]: row[:-2] for line, row in zip(commands, rows)}
        for label in ("empty", "nonpositive", "over-cap", "excluded", "below-torment", "torment-disabled"):
            self.assertEqual(by_name[label], (-1, 0), label)
        for label in ("singleton", "level-clamp"):
            self.assertEqual(by_name[label], (5, 1, 0, 1), label)
        for label in ("no-player", "wrong-season", "off-season"):
            self.assertEqual(by_name[label], (5, 0, 0, 1), label)
        for label in ("class-zero", "level-filter", "forced-level"):
            self.assertEqual(by_name[label], (2, 0, 1, 1), label)
        for label in ("class-six", "class-outside", "level-last"):
            self.assertEqual(by_name[label], (1, 0, 0, 1), label)
        for label in ("vendor", "equip", "label"):
            self.assertEqual(by_name[label], (5, 1, 1, 1), label)
        for label in ("torment", "torment-bypass"):
            self.assertEqual(by_name[label], (4, 0, 0, 1), label)

    def test_legendary_weights_and_draws(self):
        rows = self.trace("legendary")
        # All singleton/empty requests must leave the RNG untouched. The next
        # requests each consume one draw, regardless of the weighting scheme.
        self.assertEqual(len({r[-2:] for r in rows[:22]}), 1)
        draws = self.trace("rng")
        self.assertEqual([r[-2:] for r in rows[22:22 + len(draws)]], [r[-2:] for r in draws])
        for offset, (weights, choices) in enumerate([
            ((0, 1, 2, 3), {1, 3}), ((0, 2, 1, 3, 2, 2), {1, 2, 3}),
            ((0, 6, 1, 1), {1, 2}), ((0, 2, 1, 1, 2, 1), {1, 2, 3}),
        ]):
            samples = rows[22 + offset::4]
            self.assertEqual({r[0] for r in samples}, choices)
            for r in samples:
                self.assertEqual(r[2:-2], weights)
                self.assertEqual(r[1], int(offset == 0 and r[0] == 3))

    def test_drop_progression_and_boundaries(self):
        rows = self.trace("drop")
        self.assertEqual(len(rows), 520)
        self.assertTrue(all(r[:5] == (-1, -1, 0, 0, -1) for r in rows[:3]))
        # Failed generation keeps the old deadline and permits an immediate retry.
        self.assertGreaterEqual(rows[3][0], 0)
        self.assertEqual(rows[3][1:8], (30, 0, 0, -1, 0, 100, 0))
        self.assertEqual(rows[4][0], rows[3][0])
        self.assertEqual(rows[4][1:8], (30, 1, 1, 5, 1, 3700, 1234))
        self.assertEqual(rows[5][:8], (-1, -1, 0, 0, -1, 1, 3700, 0))
        # Even an empty successful result requests spawning and advances the slot.
        self.assertEqual(rows[6][1:8], (10, 1, 1, 7, 2, 7300, 1234))
        self.assertEqual(rows[7][6], 3594)  # uint32 timer rollover
        self.assertEqual(len({r[-2:] for r in rows[:4]}), 1)
        self.assertEqual(rows[4][-2:], self.trace("rng")[0][-2:])
        self.assertEqual(len({r[-2:] for r in rows[4:8]}), 1)

    def test_drop_targeting(self):
        for seed in (42, 0xffffffff):
            rows = self.trace("drop", seed)[8:]
            picked = set()
            missed = 0
            for i, row in enumerate(rows):
                cls, index = (i // 16) % 7, i % 16
                if row[0] == -1:
                    missed += 1
                    self.assertGreaterEqual(index, 2)
                    self.assertEqual(row[2:8], (0, 0, -1, index, 10, 0))
                    continue
                self.assertEqual(row[1:6], (70, 1, 1, i + 1000, index + 1))
                self.assertEqual(row[7:12], (1234, cls, 0, -1, 2))
                self.assertEqual(row[13:16], (0, -1, 0))
                if cls in (0, 2, 5):
                    self.assertEqual(row[12], cls)
                else:
                    picked.add(row[12])
            self.assertEqual(picked, {0, 2, 5})
            self.assertGreater(missed, 0)

    def test_typed_sno(self):
        self.assertEqual([r[0] for r in self.trace("sno")],
                         [-1, -1, -1, -1, 103, 103, 101, 102, 101, -1, -1, -1])

    def test_desktop_fixed_slot(self):
        # #144 also involved registration, distinct from the runtime lookup.
        mod = runpy.run_path(str(self.root / "tools/desktop_sno_calls.py"))
        groups = mod["group_names"](self.root)
        catalog = mod["Catalog"]([(27, "G_Gold_Pickup"), (27, "G_GoldPickup")], groups)
        text = mod["build"](self.root, catalog, "synthetic").include
        self.assertIn('GLOBALSNO_PARTICLE_GOLD_PICKUP, PARTICLE_SNO, "G_GoldPickup",', text)


if __name__ == "__main__":
    unittest.main()
