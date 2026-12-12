"""Bounded synthetic affix lists. Each row's one-based ordinal is its GBID."""
from ctypes import c_int32
import struct


def commands():
    def row(kind, weight=1, first=1, last=1, hire=1, upgrade=-1):
        return weight, first, last, hire, kind, upgrade

    def request(label, limit, *rows, player=-1, hire=0, quality=6, rank=0, count=None):
        head = [limit, 7, quality, rank, player, hire, len(rows) if count is None else count, len(rows)]
        return "affix " + label + " " + " ".join(map(str, head + [x for r in rows for x in r]))

    yield request("empty", 0)
    yield request("negative", -1, row(1))
    yield request("zero", 0, row(2, 0))
    yield request("singleton", 1, row(3))
    yield request("skip-zero", 1, row(1, 0), row(2))
    # Deliberately inconsistent caller total: exhausted list, no type write.
    yield request("exhausted", 1, row(1, 0), row(2, 0))
    chain = row(1, upgrade=2), row(2, upgrade=3), row(3, upgrade=4), row(4)
    for label, rank in (("legendary", 0), ("ancient", 1), ("primal", 2)):
        yield request(label, 1, *chain, quality=9, rank=rank, count=1)
    yield request("missing-upgrade", 1, row(2, upgrade=8), quality=9)
    yield request("end-of-chain", 1, row(3), quality=9, rank=1)
    targeted = row(1, 2, first=0, last=3, hire=1), row(2, 1, first=1, last=0, hire=3)
    for _ in range(64):
        yield request("mask", 4, row(1), row(2, 0), row(3, 3))
        yield request("modulo", 7, row(1, 2), row(2, 3), row(3, 2))
        yield request("player-first", 1, *targeted, player=0, hire=1)
        yield request("player-last", 6, *targeted, player=6)
        yield request("hireling", 5, *targeted, hire=1)


class Picker:
    def __init__(self, oracle, ram, rng):
        self.oracle = oracle
        self.cpu = oracle.cpu
        self.spec = ram + 0x60000
        self.last = ram + 0x61000
        self.head = ram + 0x62000
        self.rows = ram + 0x63000

        def exists(key, group):
            if group != 8:
                raise ValueError("unexpected balance group")
            return 1 <= key <= self.size

        def lock(handle, table):
            group, key = struct.unpack("<ii", self.cpu.mem_read(handle, 8))
            if not exists(key, group):
                raise ValueError("unexpected affix handle")
            self.visits.append(key)
            oracle.pointer(table, 0)
            return self.rows + key * 0x200

        oracle.hook(oracle.symbols["_Z15SGameGlobalsGetv"], lambda: rng - 0x1c8, 0)
        oracle.hook(oracle.symbols["_Z7GBLockRRK8GBHandleRPK21GameBalanceDefinitionRKi"], lock, 2)
        oracle.hook(oracle.symbols["_Z10GBIDExistsii"], exists, 2)

    def run(self, args):
        limit, last, quality, rank, player, hire, count, self.size, *data = map(int, args[1:])
        if not 0 <= count <= self.size <= 8 or len(data) != 6 * self.size:
            raise ValueError("invalid affix count")
        self.visits = []
        write = self.cpu.mem_write
        write(self.spec + 0x14, struct.pack("<i", quality))
        write(self.spec + 0x20, struct.pack("<ii", player, hire))
        write(self.spec + 0xd8, struct.pack("<i", rank))
        write(self.last, struct.pack("<i", last))
        self.oracle.pointer(self.head, self.head + 32 if count else 0)
        for i in range(1, self.size + 1):
            weight, first, final, follower, kind, upgrade = data[6 * (i - 1):6 * i]
            row = self.rows + i * 0x200
            write(row + 0x1c, struct.pack("<10i", weight, first, 0, 0, 0, 0, 0, final, 0, follower))
            write(row + 0x70, struct.pack("<i", upgrade))
            write(row + 0x168, struct.pack("<i", kind))
            if i <= count:
                node = self.head + i * 32
                write(node, struct.pack("<ii", 8, i))
                self.oracle.pointer(node + 16, node + 32 if i < count else 0)
        chosen = self.oracle.call("_Z23LootChooseAffixFromListRK13LootSpecifierRiRK11XPooledListI8GBHandleRKS4_Ei",
                                  self.spec, self.last, self.head, limit & 0xffffffff)
        last, = struct.unpack("<i", self.cpu.mem_read(self.last, 4))
        return " ".join(map(str, [c_int32(chosen).value, last, *self.visits]))
