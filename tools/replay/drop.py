"""Catch-up treasure selection through an intercepted spawn request."""
from ctypes import c_int32
import struct


def commands():
    # level, boost index (-1 retains state), deadline, tick, victim level,
    # desired class, synthetic specifier count (-1 fails), event.
    yield "drop 29 0 0 100 70 1 4 1"
    yield "drop 70 16 0 100 70 1 4 2"
    yield "drop 30 0 101 100 70 1 4 3"
    yield "drop 30 0 100 100 70 1 -1 4"
    yield "drop 0 -1 0 100 70 1 4 5"
    yield "drop 0 -1 0 3699 70 1 4 6"
    yield "drop 0 -1 0 3700 10 2 0 7"
    yield "drop 70 0 0 4294967290 30 3 1 8"
    for i in range(32):
        for slot in range(16):
            yield f"drop 70 {slot} 10 10 80 {i % 7} 4 {1000 + i * 16 + slot}"


class Catchup:
    """Use synthetic specifiers, not the live treasure database or world."""
    def __init__(self, oracle, ram, player):
        self.oracle = oracle
        self.cpu = oracle.cpu
        self.player = player
        self.actor = ram + 0x8000
        self.victim = ram + 0x70000
        self.items = ram + 0x71000

        def hook(name, fn, argc=0):
            oracle.hook(oracle.symbols[name], fn, argc)

        def initialize(info, victim, owner):
            if victim != self.victim or owner & 0xffffffff != 0xffffffff:
                raise ValueError("unexpected catch-up victim")
            self.cpu.mem_write(info + 4, struct.pack("<i", self.victim_level))
            return 0

        def specifiers(info, looter, array, definition, ignore, eligible, shared):
            if (looter, definition, ignore, eligible, shared) != (0, 0, 0, 1, 0):
                raise ValueError("unexpected specifier invocation")
            self.slot, self.level = struct.unpack("<ii", self.cpu.mem_read(info, 8))
            if self.count < 0:
                return 0
            self.cpu.mem_write(array, struct.pack("<Qi", self.items, self.count))
            self.cpu.mem_write(self.items, bytes(4 * 0xf0))
            for i in range(self.count):
                self.cpu.mem_write(self.items + i * 0xf0 + 8, struct.pack("<i", i + 1))
            return 1

        def modify(array, victim, owner):
            self.order = self.order * 10 + 1
            self.modified += 1
            return 0

        def spawn(victim, looter, array, flags, event, owner, info):
            items, count = struct.unpack("<Qi", self.cpu.mem_read(array, 12))
            if items != self.items or count != self.count or victim != self.victim:
                raise ValueError("unexpected catch-up spawn")
            self.order = self.order * 10 + 2
            self.spawned += 1
            self.event = event
            for i in range(count):
                self.targets[2 * i:2 * i + 2] = struct.unpack("<ii", self.cpu.mem_read(items + i * 0xf0 + 0x20, 8))
            return 0

        def attribute(actor, key, value):
            key = c_int32(key).value
            if actor != self.actor or key not in (-0xaa8, -0xaa7):
                raise ValueError("unexpected boost attribute")
            self.order = self.order * 10 + (3 if key == -0xaa7 else 4)
            oracle.attributes[key] = value & 0xffffffff
            return 0

        hook("_ZN10LooteeInfo17InitializeFromACDERK15ActorCommonData5ACDID", initialize, 3)
        hook("_Z21LootGetLootSpecifiersRK10LooteeInfo5ACDIDR6XArrayI13LootSpecifierRKS4_Li128EEPK23TreasureClassDefinitioniiP17SharedLootManager", specifiers, 7)
        hook("_Z20PlayerGetPlayerClassPK6Player", lambda player: self.cls, 1)
        hook("_Z20ItemUsableByHirelingii", lambda item, hire: hire == 2, 2)
        hook("_Z31ItemMeetsOwnerClassRestrictionsiii",
             lambda item, cls, check: check and (item == 1 or (item == 3 and cls in (0, 2, 5))), 3)
        hook("_Z32GameActiveGameCommonDataIsClientv", lambda: 0)
        hook("_Z32GameActiveGameCommonDataIsServerv", lambda: 1)
        hook("_Z24LootModifyBeforeSpawningR6XArrayI13LootSpecifierRKS0_Li128EERK15ActorCommonData5ACDID", modify, 3)
        hook("_Z21FlippiesCreateOnActorRK15ActorCommonData5ACDIDRK6XArrayI13LootSpecifierRKS4_Li128EEjjfS2_PK10LooteeInfoPK8Vector3DiP11XPooledListIiiE", spawn, 7)
        self.set_attr = attribute
        # Fixture storage is fixed, so array destruction has no heap work.
        hook("_ZN10XBaseArrayI13LootSpecifierRKS0_15XFixedAllocatorILi240ELi128EEE20SetArraySize_TrackedEi",
             lambda array, count: 0, 2)

    def run(self, args):
        level, index, deadline, self.oracle.now, self.victim_level, self.cls, self.count, event = map(int, args)
        if not -1 <= self.count <= 4 or index < -1:
            raise ValueError("invalid catch-up fixture")
        if index >= 0:
            self.oracle.attributes = {-0xfc7: level, -0xaa8: index, -0xaa7: deadline}
        self.slot = self.level = self.event = -1
        self.spawned = self.modified = self.order = 0
        self.targets = [0] * 8
        self.oracle.call("_Z19LootDropCatchupLootR15ActorCommonDataP6Playerj", self.victim, self.player, event)
        return " ".join(map(str, [self.slot, self.level, self.modified, self.spawned, self.event,
                                  self.oracle.attributes[-0xaa8], self.oracle.attributes[-0xaa7], self.order, *self.targets]))
