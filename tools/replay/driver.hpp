// One request per line; write only observable values, never pointers.
int main() {
    std::string op;
    while (std::cin >> op) {
        int a, b, c, d;
        if (op == "seed") {
            uint32 seed;
            if (!(std::cin >> seed)) return 2;
            RandSetSeed_Internal(draws, seed);
            continue;
        } else if (op == "register") {
            std::string key;
            if (!(std::cin >> a >> b >> key)) return 2;
            if (a == 27) {
                uint8 bytes[8];
                for (int i = 0; i < 8; ++i)
                    bytes[i] = std::stoul(key.substr(i * 2, 2), nullptr, 16);
                globals.tStringToSNOMapHash[a].entries[SNOFilenameHash(bytes).value] = b;
            } else if (a == 1) {
                globals.tStringToSNOMap[a].entries[SNOFilename(key.c_str()).value] = b;
            } else return 2;
            continue;
        } else if (op == "rng") {
            std::cout << RandGetDWord(draws);
        } else if (op == "affix") {
            if (!AffixReplay::run()) return 2;
        } else if (op == "difficulty") {
            if (!(std::cin >> a >> b >> c >> d) || c < 0 || c >= HC_NUM_HANDICAP_LEVELS) return 2;
            std::cout << PlayerCanPlayHandicap(a, b, c, d);
        } else if (op == "loot") {
            if (!(std::cin >> a >> b >> c >> d) || b < 0) return 2;
            actor = {{a, b, c}};
            now = d;
            Player player{0};
            std::cout << LootGetCatchupLootTreasureClass(&player);
        } else if (op == "legendary") {
            SharedLooteeParams p{};
            int player, ignore, present, tag;
            std::string label;
            if (!(std::cin >> label >> p.nLevel >> player >> ignore >> season >> present
                  >> handicap >> p.fIsVendor >> p.unk_50 >> tag >> p.nForcedILevel
                  >> p.bDisableTormentCheck >> p.bDisableTormentDrops >> catalog.nItems)
                || catalog.nItems < 0 || catalog.nItems > 8) return 2;
            for (int i = 0; i < catalog.nItems; ++i) {
                auto& item = catalog.ptItems[i];
                auto& def = definitions[i];
                if (!(std::cin >> item.gbid >> item.dwFlags >> item.nItemLevel >> item.eMinAct
                      >> item.nSeasonRequiredToDrop >> def.nLegendaryDropWeight
                      >> def.nClassLegendaryDropWeight[0] >> def.nClassLegendaryDropWeight[6])) return 2;
                def.nItemLevel = item.nItemLevel;
            }
            actor = {};
            gcd = {};
            int id = sPickLegendary(present ? &actor : nullptr, p, player, tag, ITL_INVALID, ignore);
            std::cout << id << " " << actor.values[ATTRIBUTE_RECEIVED_SEASONAL_LEGENDARY];
            for (int i = 0; i < catalog.nItems; ++i) {
                auto& row = gcd.arItemWeights[i];
                if (row.nItemWeight) std::cout << " " << row.nItemIndex << " " << row.nItemWeight;
            }
        } else if (op == "ancient") {
            LootSpecifier item{};
            auto& p = item.tLooteeParams;
            std::string label;
            int looter;
            if (!(std::cin >> label >> item.hGBItem.gbid >> item.nLegendaryItemLevel
                  >> p.fIsCrafter >> p.nLevel >> p.bForceCrafterAncientLegendaryChance
                  >> handicap >> p.nAncientChanceHandicapLevelOverride >> p.nTieredLootRunLevel
                  >> seasonal >> players >> failed >> actor.values[ATTRIBUTE_TIERED_RIFT_PRIMAL_RECEIVED]
                  >> actor.values[ATTRIBUTE_HIGHEST_SOLO_RIFT_LEVEL] >> looter
                  >> p.bDisableAncientDrops >> p.bDisablePrimalAncientDrops)) return 2;
            if (handicap > 19 || p.nAncientChanceHandicapLevelOverride > 19) return 2;
            LootRollForAncientLegendary(item, looter);
            std::cout << item.eAncientRank << " " << item.fAccountBound << " "
                      << actor.values[ATTRIBUTE_TIERED_RIFT_PRIMAL_RECEIVED];
        } else if (op == "drop") {
            auto& s = drop::state;
            s = {};
            s.slot = s.level = s.event = -1;
            int event;
            if (!(std::cin >> a >> b >> c >> now >> s.victimLevel >> s.playerClass >> s.count >> event)
                || b < -1 || s.count < -1 || s.count > 4) return 2;
            if (b >= 0) actor = {{a, b, c}};
            actor.order = 0;
            Player player{0};
            ActorCommonData victim{};
            drop::LootDropCatchupLoot(victim, &player, event);
            std::cout << s.slot << " " << s.level << " " << s.modified << " " << s.spawned
                      << " " << s.event << " " << actor.values[1] << " " << uint32(actor.values[2]);
            std::cout << " " << actor.order;
            for (auto& pair : s.targets) std::cout << " " << pair[0] << " " << pair[1];
        } else if (op == "sno") {
            std::string name;
            if (!(std::cin >> a >> name) || (a != 27 && a != 1)) return 2;
            std::cout << SNOFileLookupGUID(a, name.c_str());
        } else return 2;
        std::cout << " " << draws.dwSeed << " " << draws.dwCarry << "\n";
    }
    return 0;
}
