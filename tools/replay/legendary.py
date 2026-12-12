"""Synthetic small catalogs for the real legendary picker, weights and filters."""
from ctypes import c_int32
import struct


def commands():
    def item(key, weight=1, level=1, first=1, last=1, season=0, flags=1, act=-1):
        return key, flags, level, act, season, weight, first, last

    def request(label, *items, level=70, player=0, ignore=0, season=7, actor=1,
                difficulty=4, vendor=0, equip=0, tag=-1, forced=0, skip=0, disable=0):
        fields = [level, player, ignore, season, actor, difficulty, vendor, equip,
                  tag, forced, skip, disable, len(items)]
        return "legendary " + label + " " + " ".join(map(str, fields + [x for row in items for x in row]))

    single = item(5, season=7)
    yield request("empty")
    yield request("nonpositive", item(1, 0), item(2, -1))
    yield request("singleton", single)
    yield request("off-season", single, season=0)
    yield request("wrong-season", single, season=6)
    yield request("no-player", single, actor=0)
    yield request("level-clamp", single, level=0)
    yield request("level-last", item(1, level=110), level=110)
    yield request("over-cap", single, level=111)
    yield request("level-filter", item(1, level=71), item(2, level=70))
    yield request("forced-level", item(1), item(2, level=4), forced=4)
    yield request("class-zero", item(1, first=0), item(2, last=0))
    yield request("class-six", item(1, first=0), item(2, last=0), player=6)
    yield request("class-outside", item(1, first=0), player=7)
    yield request("vendor", item(2), single, vendor=1)
    yield request("equip", item(3), single, equip=1)
    yield request("label", item(1), single, tag=5)
    yield request("excluded", item(1, flags=0), item(2, flags=3), item(3, flags=17),
                  item(4, flags=1 | 1 << 18), item(5, flags=1 | 1 << 22), item(6, act=1))
    torment = item(4, flags=1 | 1 << 20)
    yield request("below-torment", torment, difficulty=3)
    yield request("torment", torment)
    yield request("torment-disabled", torment, disable=1)
    yield request("torment-bypass", torment, difficulty=3, skip=1)

    # Non-contiguous eligible indices distinguish pool position from source index.
    for _ in range(64):
        yield request("mask", item(1), item(2, 0), item(3, 3, season=7))
        yield request("modulo", item(1, 2), item(2, 3), item(3, 2))
        yield request("class", item(1, 2, first=3), item(2), item(3, first=0))
        yield request("ignore-class", item(1, 2, first=3), item(2), item(3, first=0), ignore=1)


class Picker:
    """Provide synthetic services, not the picker, preliminary filter or weighting."""
    def __init__(self, oracle, base, ram, rng, actor):
        self.oracle = oracle
        self.actor = actor
        self.params = ram + 0x50000
        self.catalog = ram + 0x51000
        self.items = ram + 0x52000
        self.defs = ram + 0x53000
        self.weights = ram + 0x54000
        common = ram + 0x57000
        self.cpu = oracle.cpu
        app, = struct.unpack("<Q", self.cpu.mem_read(base + 0x114a840, 8))
        oracle.pointer(app + 0x2210, self.catalog)
        oracle.pointer(self.catalog + 0x70, self.items)
        oracle.pointer(common + 0x1f0, self.weights)

        def service(symbol, fn, argc=0):
            oracle.hook(oracle.symbols[symbol], fn, argc)

        def lock(handle, table):
            group, key = struct.unpack("<ii", self.cpu.mem_read(handle, 8))
            if group != 2:
                raise ValueError("unexpected balance table")
            oracle.pointer(table, 0)
            return self.by_id[key]

        service("_Z17GameGetCurrentActv", lambda: 0)
        service("_Z22SGameGetGameCommonDatav", lambda: common)
        service("_Z15SGameGlobalsGetv", lambda: rng - 0x1c8)
        service("_ZN13OnlineService21GetServerContentFlagsEv", lambda: 2)
        service("_Z20GameGetCurrentSeasonv", lambda: self.season)
        service("_Z7GBLockRRK8GBHandleRPK21GameBalanceDefinitionRKi", lock, 2)
        service("_Z12ItemHasLabelii", lambda item, label: item == label, 2)
        service("_Z20ACDIsInTieredLootRunRK15ActorCommonData", lambda: 0)
        service("sub_7100897970", lambda: 1)
        service("_ZN7Console6Online20GetGBIDBlacklistDataEiPj", lambda: 0)

    def run(self, args, receipt):
        (level, player, ignore, self.season, present, self.oracle.handicap, vendor,
         equip, tag, forced, skip, disable, count, *data) = map(int, args[1:])
        if not 0 <= count <= 8 or len(data) != count * 8:
            raise ValueError("invalid synthetic item count")
        self.by_id = {}
        self.oracle.attributes = {receipt: 0}
        self.cpu.mem_write(self.catalog + 0x68, struct.pack("<i", count))
        self.cpu.mem_write(self.weights, bytes(8 * 8))
        for i in range(count):
            key, flags, item_level, act, season, weight, first, last = data[8 * i:8 * i + 8]
            item = self.items + i * 0x38
            definition = self.defs + i * 0x200
            self.by_id[key] = definition
            self.cpu.mem_write(item, struct.pack("<4i", key, flags, item_level, act))
            self.cpu.mem_write(item + 0x34, struct.pack("<i", season))
            self.cpu.mem_write(definition + 0x2c, struct.pack("<i", item_level))
            self.cpu.mem_write(definition + 0x164, struct.pack("<8i", weight, first, 0, 0, 0, 0, 0, last))
        for offset, value in [(0, level), (4, forced), (0x10, vendor), (0x28, disable),
                              (0x2c, skip), (0x50, equip)]:
            self.cpu.mem_write(self.params + offset, struct.pack("<i", value))

        result = self.oracle.call("_ZL14sPickLegendaryP15ActorCommonDataRK18SharedLooteeParamsiiii",
                                  self.actor if present else 0, self.params, player,
                                  tag & 0xffffffff, 0xffffffff, ignore)
        fields = [c_int32(result).value, self.oracle.attributes[receipt]]
        for weight, index in struct.iter_unpack("<ii", self.cpu.mem_read(self.weights, 64)):
            if weight:
                fields.extend([index, weight])
        return " ".join(map(str, fields))
