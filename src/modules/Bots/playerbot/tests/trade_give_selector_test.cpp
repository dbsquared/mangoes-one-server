// Offline unit test for ai::tradegive::ShouldGiveToMaster().
//
// Runs the real rule header over every item_template row from the live
// database, crossed with all 9 classes and all professions (none, each of the
// 13 alone, and all 13 together), then runs crafted cases with known answers.
//
// Build from the repo root (header-only, nothing linked):
//   g++ -std=c++17 -O2 -Isrc/modules/Bots/playerbot -Isrc/game -Isrc/game/Object \
//       -Isrc/game/Server -Isrc/game/WorldHandlers -Isrc/shared \
//       src/modules/Bots/playerbot/tests/trade_give_selector_test.cpp \
//       -o /tmp/trade_give_selector_test
//
// Data on the server:
//   mysql -h127.0.0.1 -umangos -pmangos -N -B mangos1 -e "SELECT entry,name,class,subclass,quality,flags,startquest,RequiredLevel,AllowableClass,AllowableRace,RequiredSkill,RequiredSkillRank,RequiredSpell,TotemCategory,spellid_1,spelltrigger_1,spellid_2,spelltrigger_2,spellid_3,spelltrigger_3,spellid_4,spelltrigger_4,spellid_5,spelltrigger_5,lockid FROM item_template" > /tmp/trade_items.tsv
//   mysql -h127.0.0.1 -umangos -pmangos -N -B mangos1 -e "SELECT DISTINCT spell FROM npc_trainer UNION SELECT DISTINCT spell FROM npc_trainer_template ORDER BY spell" > /tmp/trade_trainer_spells.tsv
//   /tmp/trade_give_selector_test /tmp/trade_items.tsv /opt/mangos/one/data/dbc /tmp/trade_trainer_spells.tsv

#include "strategy/actions/TradeGiveSelector.h"
#include "DBCEnums.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace ai::tradegive;

namespace
{
    int g_checks = 0;
    int g_failures = 0;
    std::vector<std::string> g_failureText;

    void Check(bool condition, std::string const& what)
    {
        ++g_checks;
        if (!condition)
        {
            ++g_failures;
            if (g_failureText.size() < 80)
            {
                g_failureText.push_back(what);
            }
        }
    }

    // Minimal WDBC reader: 5 uint32 header, records of recsize bytes, each
    // field a little-endian uint32 at field*4 inside the record.
    struct Dbc
    {
        uint32 records;
        uint32 fields;
        uint32 recsize;
        std::vector<uint32> data;

        bool Load(std::string const& path)
        {
            FILE* file = fopen(path.c_str(), "rb");
            if (!file)
            {
                return false;
            }
            uint32 head[5];
            if (fread(head, 4, 5, file) != 5 || head[0] != 0x43424457)
            {
                fclose(file);
                return false;
            }
            records = head[1];
            fields = head[2];
            recsize = head[3];
            std::vector<unsigned char> buf(size_t(records) * recsize);
            if (fread(buf.data(), 1, buf.size(), file) != buf.size())
            {
                fclose(file);
                return false;
            }
            fclose(file);

            data.assign(size_t(records) * fields, 0);
            for (uint32 r = 0; r < records; ++r)
            {
                for (uint32 c = 0; c < fields && c * 4 + 4 <= recsize; ++c)
                {
                    memcpy(&data[size_t(r) * fields + c],
                           &buf[size_t(r) * recsize + c * 4], 4);
                }
            }
            return true;
        }

        uint32 At(uint32 row, uint32 field) const
        {
            return data[size_t(row) * fields + field];
        }

        int32 AtInt(uint32 row, uint32 field) const
        {
            return int32(At(row, field));
        }
    };

    struct SpellDb
    {
        Dbc dbc;
        std::map<uint32, uint32> rowOf;     // spell id -> row

        bool Load(std::string const& path)
        {
            if (!dbc.Load(path))
            {
                return false;
            }
            for (uint32 row = 0; row < dbc.records; ++row)
            {
                rowOf[dbc.At(row, 0)] = row;
            }
            return true;
        }

        int Row(uint32 spellId) const
        {
            std::map<uint32, uint32>::const_iterator itr = rowOf.find(spellId);
            return itr == rowOf.end() ? -1 : int(itr->second);
        }
    };

    // Spell ids exported from npc_trainer / npc_trainer_template, one per line.
    bool LoadTrainerSpells(std::string const& path, std::set<uint32>& out)
    {
        std::ifstream file(path.c_str());
        if (!file)
        {
            std::cerr << "cannot read trainer spells from " << path << "\n";
            return false;
        }
        std::string line;
        while (std::getline(file, line))
        {
            if (line.empty())
            {
                continue;
            }
            out.insert(uint32(strtoll(line.c_str(), NULL, 10)));
        }
        return !out.empty();
    }

    // Same table construction as GiveRuleTables() in TradeStatusAction.cpp,
    // reading the DBC files on disk.
    bool LoadRuleTables(std::string const& dbcDir, SpellDb& spells, RuleTables& tables)
    {
        if (!spells.Load(dbcDir + "/Spell.dbc"))
        {
            std::cerr << "cannot read " << dbcDir << "/Spell.dbc\n";
            return false;
        }

        Dbc abilityDbc;
        Dbc totemDbc;
        if (!abilityDbc.Load(dbcDir + "/SkillLineAbility.dbc") ||
            !totemDbc.Load(dbcDir + "/TotemCategory.dbc"))
        {
            std::cerr << "cannot read SkillLineAbility.dbc / TotemCategory.dbc from "
                      << dbcDir << "\n";
            return false;
        }

        for (uint32 row = 0; row < totemDbc.records; ++row)
        {
            uint32 id = totemDbc.At(row, 0);
            tables.totemCategories[id] =
                std::make_pair(totemDbc.At(row, 18), totemDbc.At(row, 19));
        }

        for (uint32 row = 0; row < abilityDbc.records; ++row)
        {
            uint32 skillLine = abilityDbc.At(row, 1);
            uint32 bit = ProfessionBit(skillLine);
            if (!bit)
            {
                continue;
            }
            uint32 spellId = abilityDbc.At(row, 2);
            int spellRow = spells.Row(spellId);
            if (spellRow < 0)
            {
                continue;
            }

            tables.spellProfessions[spellId] |= bit;
        }

        // Every item created directly by a profession spell, so gathering
        // professions can skip those refined goods as reagents below.
        for (uint32 row = 0; row < abilityDbc.records; ++row)
        {
            if (!ProfessionBit(abilityDbc.At(row, 1)))
            {
                continue;
            }
            int spellRow = spells.Row(abilityDbc.At(row, 2));
            if (spellRow < 0)
            {
                continue;
            }
            for (uint32 e = 0; e < 3; ++e)
            {
                if (spells.dbc.At(uint32(spellRow), 65 + e) == SPELL_EFFECT_CREATE_ITEM &&
                    spells.dbc.At(uint32(spellRow), 107 + e))
                {
                    tables.craftedItems.insert(spells.dbc.At(uint32(spellRow), 107 + e));
                }
            }
        }

        for (uint32 row = 0; row < abilityDbc.records; ++row)
        {
            uint32 skillLine = abilityDbc.At(row, 1);
            uint32 bit = ProfessionBit(skillLine);
            if (!bit)
            {
                continue;
            }
            uint32 spellId = abilityDbc.At(row, 2);
            int spellRow = spells.Row(spellId);
            if (spellRow < 0)
            {
                continue;
            }
            bool gathering = IsGatheringProfession(skillLine);
            // Trainer-taught recipes: listed in npc_trainer(_template), or
            // granted automatically when training the profession (AcquireMethod).
            bool trainerTaught =
                tables.trainerSpells.find(spellId) != tables.trainerSpells.end() ||
                abilityDbc.At(row, 9) == ABILITY_LEARNED_ON_GET_PROFESSION_SKILL;

            // Direct spell plus the spells it triggers (pass 0..3).
            for (uint32 pass = 0; pass < 4; ++pass)
            {
                int current = pass == 0 ? spellRow
                    : spells.Row(spells.dbc.At(uint32(spellRow), 116 + pass - 1));
                if (current < 0)
                {
                    continue;
                }
                uint32 currentRow = uint32(current);

                for (uint32 i = 0; i < 2; ++i)
                {
                    uint32 category = spells.dbc.At(currentRow, 212 + i);
                    if (category)
                    {
                        tables.totemProfessions[category] |= bit;
                    }
                }
                for (uint32 e = 0; e < 3; ++e)
                {
                    if (spells.dbc.At(currentRow, 65 + e) == SPELL_EFFECT_CREATE_ITEM &&
                        spells.dbc.At(currentRow, 107 + e))
                    {
                        uint32 item = spells.dbc.At(currentRow, 107 + e);
                        if (!gathering)
                        {
                            tables.producedBy[item] |= bit;
                        }
                    }
                }
                for (uint32 r = 0; r < 8; ++r)
                {
                    int32 reagent = spells.dbc.AtInt(currentRow, 46 + r);
                    if (reagent <= 0 || !trainerTaught)
                    {
                        continue;
                    }
                    if (gathering &&
                        tables.craftedItems.find(uint32(reagent)) != tables.craftedItems.end())
                    {
                        continue;
                    }
                    tables.reagentProfessions[uint32(reagent)] |= bit;
                }
            }
        }
        return true;
    }

    std::vector<std::string> Split(std::string const& line, char sep)
    {
        std::vector<std::string> out;
        std::string cur;
        for (size_t i = 0; i < line.size(); ++i)
        {
            if (line[i] == sep)
            {
                out.push_back(cur);
                cur.clear();
            }
            else if (line[i] != '\r')
            {
                cur += line[i];
            }
        }
        out.push_back(cur);
        return out;
    }

    uint32 ParseUInt(std::string const& text)
    {
        return uint32(strtoll(text.c_str(), NULL, 10));
    }

    int32 ParseInt(std::string const& text)
    {
        return int32(strtoll(text.c_str(), NULL, 10));
    }

    struct ItemRow
    {
        ItemInfo info;
        std::string name;
    };

    // Same recipe resolution as RecipeTaughtSpell() in TradeStatusAction.cpp.
    uint32 TaughtSpell(uint32 const* spellId, uint32 const* trigger, SpellDb const& spells)
    {
        if (spellId[0] == SPELL_ID_GENERIC_LEARN)
        {
            return spellId[1];
        }
        for (uint32 i = 0; i < MAX_ITEM_PROTO_SPELLS; ++i)
        {
            if (spellId[i] && trigger[i] == ITEM_SPELLTRIGGER_LEARN_SPELL_ID)
            {
                return spellId[i];
            }
        }
        int row = spells.Row(spellId[0]);
        if (row >= 0)
        {
            for (uint32 e = 0; e < 3; ++e)
            {
                if (spells.dbc.At(uint32(row), 65 + e) == SPELL_EFFECT_LEARN_SPELL)
                {
                    return spells.dbc.At(uint32(row), 116 + e);
                }
            }
        }
        return 0;
    }

    // 25 tab-separated columns, in the order given in the file header.
    bool LoadItems(std::string const& path, SpellDb const& spells, Dbc const& locks,
                   std::map<uint32, ItemRow>& items)
    {
        std::ifstream in(path.c_str());
        if (!in)
        {
            return false;
        }
        std::map<uint32, uint32> lockRowOf;
        for (uint32 row = 0; row < locks.records; ++row)
        {
            lockRowOf[locks.At(row, 0)] = row;
        }
        std::string line;
        while (std::getline(in, line))
        {
            if (line.empty())
            {
                continue;
            }
            std::vector<std::string> cols = Split(line, '\t');
            if (cols.size() < 25)
            {
                continue;
            }

            ItemRow row;
            row.name = cols[1];
            ItemInfo& info = row.info;
            info.itemId = ParseUInt(cols[0]);
            info.itemClass = ParseUInt(cols[2]);
            info.subClass = ParseUInt(cols[3]);
            info.quality = ParseUInt(cols[4]);
            info.flags = ParseUInt(cols[5]);
            info.startQuest = ParseInt(cols[6]) != 0;
            info.requiredLevel = ParseUInt(cols[7]);
            info.allowableClass = uint32(ParseInt(cols[8]));
            info.allowableRace = uint32(ParseInt(cols[9]));
            info.requiredSkill = ParseUInt(cols[10]);
            info.requiredSkillRank = ParseUInt(cols[11]);
            info.requiredSpell = ParseUInt(cols[12]);
            info.totemCategory = ParseUInt(cols[13]);

            info.requiresLockpicking = false;
            std::map<uint32, uint32>::const_iterator lockRow = lockRowOf.find(ParseUInt(cols[24]));
            if (lockRow != lockRowOf.end())
            {
                uint32 const* lockData = &locks.data[size_t(lockRow->second) * locks.fields];
                info.requiresLockpicking =
                    LockNeedsLockpicking(lockData + 1, lockData + 9);
            }

            uint32 spellId[MAX_ITEM_PROTO_SPELLS] = { 0, 0, 0, 0, 0 };
            uint32 trigger[MAX_ITEM_PROTO_SPELLS] = { 0, 0, 0, 0, 0 };
            for (uint32 i = 0; i < MAX_ITEM_PROTO_SPELLS; ++i)
            {
                spellId[i] = ParseUInt(cols[14 + 2 * i]);
                trigger[i] = ParseUInt(cols[15 + 2 * i]);
            }

            info.onUse = false;
            info.recipeSkill = 0;
            info.recipeTaughtSpell = 0;

            for (uint32 i = 0; i < MAX_ITEM_PROTO_SPELLS; ++i)
            {
                if (!spellId[i] || trigger[i] != ITEM_SPELLTRIGGER_ON_USE)
                {
                    continue;
                }
                info.onUse = true;
                int spellRow = spells.Row(spellId[i]);
                if (spellRow < 0)
                {
                    continue;
                }
                for (uint32 e = 0; e < 3; ++e)
                {
                    uint32 effect = spells.dbc.At(uint32(spellRow), 65 + e);
                    if (effect == SPELL_EFFECT_NONE)
                    {
                        continue;
                    }
                    Effect fx;
                    fx.effect = effect;
                    fx.aura = spells.dbc.At(uint32(spellRow), 95 + e);
                    fx.miscValue = spells.dbc.AtInt(uint32(spellRow), 110 + e);
                    info.useEffects.push_back(fx);
                }
            }

            if (info.itemClass == ITEM_CLASS_RECIPE)
            {
                info.recipeSkill = RecipeProfessionSkill(info.subClass);
                if (info.recipeSkill)
                {
                    info.recipeTaughtSpell = TaughtSpell(spellId, trigger, spells);
                }
            }

            items[info.itemId] = row;
        }
        return true;
    }

    struct ClassRow
    {
        uint8 cls;
        uint8 race;
        const char* name;
    };

    ClassRow const kClasses[] =
    {
        { CLASS_WARRIOR, 1, "Warrior" },
        { CLASS_PALADIN, 1, "Paladin" },
        { CLASS_HUNTER,  3, "Hunter"  },
        { CLASS_ROGUE,   1, "Rogue"   },
        { CLASS_PRIEST,  1, "Priest"  },
        { CLASS_SHAMAN,  2, "Shaman"  },
        { CLASS_MAGE,    1, "Mage"    },
        { CLASS_WARLOCK, 1, "Warlock" },
        { CLASS_DRUID,   4, "Druid"   }
    };

    uint32 ClassMask(uint8 cls)
    {
        return cls ? (1u << (cls - 1)) : 0;
    }

    uint32 RaceMask(uint8 race)
    {
        return race ? (1u << (race - 1)) : 0;
    }

    std::map<uint32, std::vector<uint32> > SpellsBySkill(RuleTables const& tables)
    {
        std::map<uint32, std::vector<uint32> > out;
        uint32 const* skills = ProfessionSkills();
        for (std::map<uint32, uint32>::const_iterator itr = tables.spellProfessions.begin();
             itr != tables.spellProfessions.end(); ++itr)
        {
            for (uint32 i = 0; i < ProfessionSkillCount(); ++i)
            {
                if (itr->second & ProfessionBit(skills[i]))
                {
                    out[skills[i]].push_back(itr->first);
                }
            }
        }
        return out;
    }

    // skillLine == 0 and !allProfessions builds a bot without any profession.
    BotInfo MakeBot(ClassRow const& cls,
                    std::map<uint32, std::vector<uint32> > const& spellsBySkill,
                    uint32 skillLine, bool allProfessions)
    {
        BotInfo bot;
        bot.cls = cls.cls;
        bot.race = cls.race;
        bot.level = 70;
        bot.classMask = ClassMask(cls.cls);
        bot.raceMask = RaceMask(cls.race);

        uint32 const* skills = ProfessionSkills();
        for (uint32 i = 0; i < ProfessionSkillCount(); ++i)
        {
            uint32 skill = skills[i];
            if (!allProfessions && skill != skillLine)
            {
                continue;
            }
            bot.skills[skill] = 375;
            std::map<uint32, std::vector<uint32> >::const_iterator found = spellsBySkill.find(skill);
            if (found != spellsBySkill.end())
            {
                bot.knownSpells.insert(found->second.begin(), found->second.end());
            }
        }
        return bot;
    }

    ItemInfo BasicItem(uint32 itemId, uint32 itemClass, uint32 subClass)
    {
        ItemInfo item;
        item.itemId = itemId;
        item.itemClass = itemClass;
        item.subClass = subClass;
        item.quality = ITEM_QUALITY_NORMAL;
        item.flags = 0;
        item.startQuest = false;
        item.requiredLevel = 0;
        item.allowableClass = 0xFFFFFFFF;
        item.allowableRace = 0xFFFFFFFF;
        item.requiredSkill = 0;
        item.requiredSkillRank = 0;
        item.requiredSpell = 0;
        item.totemCategory = 0;
        item.onUse = false;
        item.requiresLockpicking = false;
        item.recipeSkill = 0;
        item.recipeTaughtSpell = 0;
        return item;
    }

    BotInfo BasicBot(uint8 cls, uint32 skill, uint32 value)
    {
        BotInfo bot;
        bot.cls = cls;
        bot.race = 1;
        bot.level = 70;
        bot.classMask = ClassMask(cls);
        bot.raceMask = RaceMask(1);
        if (skill && value)
        {
            bot.skills[skill] = value;
        }
        return bot;
    }

    void CraftedCases()
    {
        std::set<uint32> noReagents;

        // Engineering bomb: produced by engineering and usable only by an
        // engineer with the required skill rank.
        RuleTables tables;
        tables.producedBy[4360] = ProfessionBit(SKILL_ENGINEERING);
        ItemInfo bomb = BasicItem(4360, ITEM_CLASS_TRADE_GOODS, ITEM_SUBCLASS_EXPLOSIVES);
        bomb.onUse = true;
        bomb.requiredSkill = SKILL_ENGINEERING;
        bomb.requiredSkillRank = 30;

        BotInfo engineer = BasicBot(CLASS_WARRIOR, SKILL_ENGINEERING, 100);
        Check(!ShouldGiveToMaster(engineer, bomb, tables, noReagents),
              "crafted: engineer keeps the bomb its profession makes");

        BotInfo miner = BasicBot(CLASS_ROGUE, SKILL_MINING, 300);
        Check(ShouldGiveToMaster(miner, bomb, tables, noReagents),
              "crafted: non-engineer hands the bomb over");

        BotInfo lowEngineer = BasicBot(CLASS_WARRIOR, SKILL_ENGINEERING, 10);
        Check(!ShouldGiveToMaster(lowEngineer, bomb, tables, noReagents),
              "crafted: own profession product kept even below its use rank");

        // Usable trade good that no profession creates: skill rank, class and
        // level requirements gate the keep decision.
        ItemInfo gadget = BasicItem(9001, ITEM_CLASS_TRADE_GOODS, ITEM_SUBCLASS_PARTS);
        gadget.onUse = true;
        gadget.requiredSkill = SKILL_ENGINEERING;
        gadget.requiredSkillRank = 50;

        BotInfo eng50 = BasicBot(CLASS_ROGUE, SKILL_ENGINEERING, 50);
        Check(!ShouldGiveToMaster(eng50, gadget, tables, noReagents),
              "crafted: bot meeting the use rank keeps the gadget");

        BotInfo eng49 = BasicBot(CLASS_ROGUE, SKILL_ENGINEERING, 49);
        Check(ShouldGiveToMaster(eng49, gadget, tables, noReagents),
              "crafted: one point below the use rank cannot use it");

        Check(ShouldGiveToMaster(miner, gadget, tables, noReagents),
              "crafted: bot without the profession hands the gadget over");

        gadget.allowableClass = ClassMask(CLASS_MAGE);
        Check(ShouldGiveToMaster(eng50, gadget, tables, noReagents),
              "crafted: class restriction blocks the rogue engineer");
        BotInfo mage50 = BasicBot(CLASS_MAGE, SKILL_ENGINEERING, 50);
        Check(!ShouldGiveToMaster(mage50, gadget, tables, noReagents),
              "crafted: class-matching engineer keeps the gadget");

        gadget.allowableClass = 0xFFFFFFFF;
        gadget.requiredLevel = 40;
        BotInfo youngEng = eng50;
        youngEng.level = 30;
        Check(ShouldGiveToMaster(youngEng, gadget, tables, noReagents),
              "crafted: level requirement blocks the low level engineer");

        // MISC on-use is not treated as a profession material.
        ItemInfo stone = BasicItem(6948, ITEM_CLASS_MISC, 0);
        stone.onUse = true;
        BotInfo noProf = BasicBot(CLASS_WARRIOR, 0, 0);
        Check(!ShouldGiveToMaster(noProf, stone, tables, noReagents),
              "crafted: hearthstone is kept");

        // Recipes: only useful to a learned profession that does not know it.
        ItemInfo recipe = BasicItem(9002, ITEM_CLASS_RECIPE, ITEM_SUBCLASS_ENGINEERING_SCHEMATIC);
        recipe.recipeSkill = SKILL_ENGINEERING;
        recipe.recipeTaughtSpell = 4242;
        Check(ShouldGiveToMaster(noProf, recipe, tables, noReagents),
              "crafted: recipe of an unlearned profession is given");
        BotInfo engNoRecipe = BasicBot(CLASS_MAGE, SKILL_ENGINEERING, 100);
        Check(!ShouldGiveToMaster(engNoRecipe, recipe, tables, noReagents),
              "crafted: recipe unknown to the engineer is kept");
        engNoRecipe.knownSpells.insert(4242);
        Check(ShouldGiveToMaster(engNoRecipe, recipe, tables, noReagents),
              "crafted: duplicate recipe already known is given");

        // Consumables: only provably wasted effects are handed over.
        BotInfo warrior = BasicBot(CLASS_WARRIOR, 0, 0);
        BotInfo mage = BasicBot(CLASS_MAGE, 0, 0);
        BotInfo priest = BasicBot(CLASS_PRIEST, 0, 0);

        ItemInfo manaPotion = BasicItem(9003, ITEM_CLASS_CONSUMABLE, ITEM_SUBCLASS_POTION);
        Effect mana;
        mana.effect = SPELL_EFFECT_ENERGIZE;
        mana.aura = 0;
        mana.miscValue = POWER_MANA;
        manaPotion.useEffects.push_back(mana);
        Check(ShouldGiveToMaster(warrior, manaPotion, tables, noReagents),
              "crafted: warrior hands the mana potion over");
        Check(!ShouldGiveToMaster(mage, manaPotion, tables, noReagents),
              "crafted: mage keeps the mana potion");

        ItemInfo spiritScroll = BasicItem(9004, ITEM_CLASS_CONSUMABLE, ITEM_SUBCLASS_SCROLL);
        Effect spirit;
        spirit.effect = SPELL_EFFECT_APPLY_AURA;
        spirit.aura = SPELL_AURA_MOD_STAT;
        spirit.miscValue = STAT_SPIRIT;
        spiritScroll.useEffects.push_back(spirit);
        Check(ShouldGiveToMaster(warrior, spiritScroll, tables, noReagents),
              "crafted: warrior hands the spirit scroll over");
        Check(!ShouldGiveToMaster(priest, spiritScroll, tables, noReagents),
              "crafted: priest keeps the spirit scroll");

        ItemInfo healPotion = BasicItem(9005, ITEM_CLASS_CONSUMABLE, ITEM_SUBCLASS_POTION);
        Effect heal;
        heal.effect = SPELL_EFFECT_HEAL;
        heal.aura = 0;
        heal.miscValue = 0;
        healPotion.useEffects.push_back(heal);
        Check(!ShouldGiveToMaster(warrior, healPotion, tables, noReagents),
              "crafted: healing potion is kept by everyone");

        ItemInfo bandage = BasicItem(9006, ITEM_CLASS_CONSUMABLE, 8);
        Check(!ShouldGiveToMaster(warrior, bandage, tables, noReagents),
              "crafted: non potion/scroll consumable is kept");

        manaPotion.allowableClass = ClassMask(CLASS_WARRIOR);
        Check(ShouldGiveToMaster(mage, manaPotion, tables, noReagents),
              "crafted: class-locked potion is given to a bot that cannot use it");

        // Known profession reagents: a miner keeps ore but not the bars it smelts.
        RuleTables gather;
        gather.craftedItems.insert(2840);
        gather.craftedItems.insert(3576);
        gather.spellProfessions[7001] = ProfessionBit(SKILL_MINING);
        gather.spellProfessions[7002] = ProfessionBit(SKILL_MINING);
        gather.reagentProfessions[2770] = ProfessionBit(SKILL_MINING); // copper ore

        BotInfo smelter = BasicBot(CLASS_WARRIOR, SKILL_MINING, 300);
        smelter.knownSpells.insert(7001);
        smelter.knownSpells.insert(7002);
        std::set<uint32> smelterReagents;
        CollectRecipeReagents(smelter, gather, smelterReagents);
        Check(smelterReagents.count(2770) == 1 &&
              smelterReagents.count(2840) == 0 &&
              smelterReagents.count(3576) == 0,
              "crafted: miner needs ore but not the bars it smelts");

        ItemInfo copperOre = BasicItem(2770, ITEM_CLASS_TRADE_GOODS, 7);
        ItemInfo copperBar = BasicItem(2840, ITEM_CLASS_TRADE_GOODS, 7);
        ItemInfo tinBar = BasicItem(3576, ITEM_CLASS_TRADE_GOODS, 7);
        Check(!ShouldGiveToMaster(smelter, copperOre, gather, smelterReagents),
              "crafted: miner keeps copper ore");
        Check(ShouldGiveToMaster(smelter, copperBar, gather, smelterReagents),
              "crafted: miner hands the copper bar over");
        Check(ShouldGiveToMaster(smelter, tinBar, gather, smelterReagents),
              "crafted: miner hands the tin bar over");

        // A crafting profession keeps the reagents of all its recipes, even
        // before the bot has learned any of those recipes (Round's herbs).
        RuleTables craft;
        craft.spellProfessions[7010] = ProfessionBit(SKILL_ENGINEERING);
        craft.reagentProfessions[2840] = ProfessionBit(SKILL_ENGINEERING);
        craft.reagentProfessions[2447] |= ProfessionBit(SKILL_ALCHEMY); // Peacebloom
        craft.reagentProfessions[785] |= ProfessionBit(SKILL_ALCHEMY);  // Mageroyal
        craft.reagentProfessions[2449] |= ProfessionBit(SKILL_ALCHEMY); // Earthroot
        craft.reagentProfessions[2452] |= ProfessionBit(SKILL_ALCHEMY); // Swiftthistle
        BotInfo barEngineer = BasicBot(CLASS_ROGUE, SKILL_ENGINEERING, 300);
        barEngineer.knownSpells.insert(7010);
        std::set<uint32> engineerReagents;
        CollectRecipeReagents(barEngineer, craft, engineerReagents);
        Check(!ShouldGiveToMaster(barEngineer, copperBar, craft, engineerReagents),
              "crafted: engineer keeps the bar its known recipe consumes");

        BotInfo round = BasicBot(CLASS_PRIEST, SKILL_ALCHEMY, 90);
        round.skills[SKILL_HERBALISM] = 128;
        std::set<uint32> roundReagents;
        CollectRecipeReagents(round, craft, roundReagents);
        Check(roundReagents.count(2447) == 1 && roundReagents.count(785) == 1 &&
              roundReagents.count(2449) == 1 && roundReagents.count(2452) == 1,
              "crafted: alchemist claims herbs of recipes it has not learned yet");
        ItemInfo peacebloom = BasicItem(2447, ITEM_CLASS_TRADE_GOODS, 7);
        ItemInfo mageroyal = BasicItem(785, ITEM_CLASS_REAGENT, 0);
        ItemInfo earthroot = BasicItem(2449, ITEM_CLASS_TRADE_GOODS, 7);
        ItemInfo swiftthistle = BasicItem(2452, ITEM_CLASS_TRADE_GOODS, 7);
        Check(!ShouldGiveToMaster(round, peacebloom, craft, roundReagents),
              "crafted: alchemist keeps Peacebloom");
        Check(!ShouldGiveToMaster(round, mageroyal, craft, roundReagents),
              "crafted: alchemist keeps Mageroyal");
        Check(!ShouldGiveToMaster(round, earthroot, craft, roundReagents),
              "crafted: alchemist keeps Earthroot");
        Check(!ShouldGiveToMaster(round, swiftthistle, craft, roundReagents),
              "crafted: alchemist keeps Swiftthistle");

        BotInfo herbalist = BasicBot(CLASS_DRUID, SKILL_HERBALISM, 300);
        std::set<uint32> herbalistReagents;
        CollectRecipeReagents(herbalist, craft, herbalistReagents);
        Check(herbalistReagents.count(2447) == 0,
              "crafted: herbalism does not claim alchemy reagents");
        Check(ShouldGiveToMaster(herbalist, peacebloom, craft, herbalistReagents),
              "crafted: pure herbalist hands Peacebloom over");

        // Tools: tool category required by a profession spell, and the
        // unreferenced jewelcrafting kit.
        RuleTables tools;
        tools.totemProfessions[14] = ProfessionBit(SKILL_ENGINEERING);
        tools.totemCategories[14] = std::make_pair(3u, 0x1u);
        ItemInfo spanner = BasicItem(6219, ITEM_CLASS_TRADE_GOODS, ITEM_SUBCLASS_PARTS);
        spanner.totemCategory = 14;
        Check(!ShouldGiveToMaster(engineer, spanner, tools, noReagents),
              "crafted: engineer keeps the arclight spanner");
        Check(ShouldGiveToMaster(miner, spanner, tools, noReagents),
              "crafted: non-engineer hands the spanner over");

        ItemInfo kit = BasicItem(20815, ITEM_CLASS_TRADE_GOODS, ITEM_SUBCLASS_PARTS);
        BotInfo jeweler = BasicBot(CLASS_MAGE, SKILL_JEWELCRAFTING, 300);
        Check(!ShouldGiveToMaster(jeweler, kit, tables, noReagents),
              "crafted: jewelcrafter keeps the jeweler's kit");
        Check(ShouldGiveToMaster(warrior, kit, tables, noReagents),
              "crafted: non-jewelcrafter hands the jeweler's kit over");

        ItemInfo jcGoods = BasicItem(9007, ITEM_CLASS_TRADE_GOODS, ITEM_SUBCLASS_JEWELCRAFTING);
        Check(!ShouldGiveToMaster(jeweler, jcGoods, tables, noReagents),
              "crafted: jewelcrafter keeps jewelcrafting trade goods");
        Check(ShouldGiveToMaster(warrior, jcGoods, tables, noReagents),
              "crafted: non-jewelcrafter hands jewelcrafting trade goods over");

        // Class practice items: only rogues keep the Practice Lock.
        ItemInfo practiceLock = BasicItem(6712, ITEM_CLASS_MISC, 0);
        BotInfo rogue = BasicBot(CLASS_ROGUE, 0, 0);
        Check(!ShouldGiveToMaster(rogue, practiceLock, tables, noReagents),
              "crafted: rogue keeps the Practice Lock");
        Check(ShouldGiveToMaster(warrior, practiceLock, tables, noReagents),
              "crafted: non-rogue hands the Practice Lock over");

        // Locked items that need Lockpicking stay with rogues.
        ItemInfo lockbox = BasicItem(4632, ITEM_CLASS_MISC, 0);
        lockbox.requiresLockpicking = true;
        Check(!ShouldGiveToMaster(rogue, lockbox, tables, noReagents),
              "crafted: rogue keeps a Lockpicking lockbox");
        Check(ShouldGiveToMaster(warrior, lockbox, tables, noReagents),
              "crafted: non-rogue hands a Lockpicking lockbox over");

        // Protected items are never given, even to nobody.
        ItemInfo poor = BasicItem(9008, ITEM_CLASS_TRADE_GOODS, ITEM_SUBCLASS_PARTS);
        poor.quality = ITEM_QUALITY_POOR;
        Check(!ShouldGiveToMaster(noProf, poor, tables, noReagents),
              "crafted: poor quality item kept");
        ItemInfo conjured = BasicItem(9009, ITEM_CLASS_TRADE_GOODS, ITEM_SUBCLASS_PARTS);
        conjured.flags = ITEM_FLAG_CONJURED;
        Check(!ShouldGiveToMaster(noProf, conjured, tables, noReagents),
              "crafted: conjured item kept");
        ItemInfo questItem = BasicItem(9010, ITEM_CLASS_TRADE_GOODS, ITEM_SUBCLASS_PARTS);
        questItem.startQuest = true;
        Check(!ShouldGiveToMaster(noProf, questItem, tables, noReagents),
              "crafted: quest starter kept");

        // Skill value 1 means the bot does not really have the profession: it
        // is ignored everywhere (claimed mask, use rank gate, recipes).
        BotInfo engOne = BasicBot(CLASS_WARRIOR, SKILL_ENGINEERING, 1);
        Check(ClaimedProfessions(engOne) == 0,
              "crafted: engineering skill 1 claims no profession");
        Check(ShouldGiveToMaster(engOne, bomb, tables, noReagents),
              "crafted: engineering skill 1 is treated as no engineer for bomb");
        Check(ShouldGiveToMaster(engOne, gadget, tables, noReagents),
              "crafted: engineering skill 1 fails the gadget use rank");
        Check(ShouldGiveToMaster(engOne, recipe, tables, noReagents),
              "crafted: engineering skill 1 hands the engineering recipe over");
        engOne.knownSpells.insert(7010);
        RuleTables oneTable;
        oneTable.spellProfessions[7010] = ProfessionBit(SKILL_ENGINEERING);
        oneTable.reagentProfessions[2840] = ProfessionBit(SKILL_ENGINEERING);
        std::set<uint32> oneReagents;
        CollectRecipeReagents(engOne, oneTable, oneReagents);
        Check(oneReagents.empty(),
              "crafted: known recipe spells of a skill 1 profession are ignored");
        Check(ShouldGiveToMaster(engOne, copperBar, oneTable, oneReagents),
              "crafted: skill 1 profession does not claim its recipe reagents");
    }

    char const* SkillName(uint32 skill)
    {
        switch (skill)
        {
            case SKILL_TAILORING:      return "tailoring";
            case SKILL_LEATHERWORKING: return "leatherworking";
            case SKILL_ENGINEERING:    return "engineering";
            case SKILL_BLACKSMITHING:  return "blacksmithing";
            case SKILL_ALCHEMY:        return "alchemy";
            case SKILL_ENCHANTING:     return "enchanting";
            case SKILL_FISHING:        return "fishing";
            case SKILL_FIRST_AID:      return "firstaid";
            case SKILL_COOKING:        return "cooking";
            case SKILL_MINING:         return "mining";
            case SKILL_HERBALISM:      return "herbalism";
            case SKILL_SKINNING:       return "skinning";
            case SKILL_JEWELCRAFTING:  return "jewelcrafting";
            default:                   return "unknown";
        }
    }

    // Independent re-statement of the rules for every item in the export.
    void VerifyDecision(std::string const& profile, BotInfo const& bot, uint32 claimed,
                        ItemRow const& row, bool give, RuleTables const& tables,
                        std::set<uint32> const& reagents)
    {
        ItemInfo const& item = row.info;
        std::ostringstream labelStream;
        labelStream << profile << " item " << item.itemId << " (" << row.name << ")";
        std::string const label = labelStream.str();

        if (item.quality == ITEM_QUALITY_POOR || (item.flags & ITEM_FLAG_CONJURED) ||
            item.startQuest || (item.requiresLockpicking && bot.cls == CLASS_ROGUE))
        {
            Check(!give, label + ": protected item given");
            return;
        }

        switch (item.itemClass)
        {
            case ITEM_CLASS_TRADE_GOODS:
            case ITEM_CLASS_MISC:
            case ITEM_CLASS_REAGENT:
            {
                bool needed = reagents.find(item.itemId) != reagents.end();
                if (item.itemClass == ITEM_CLASS_MISC && item.onUse)
                {
                    needed = true;
                }
                if (item.itemClass == ITEM_CLASS_TRADE_GOODS && item.onUse &&
                    MeetsRequirements(bot, item))
                {
                    needed = true;
                }

                std::map<uint32, uint32>::const_iterator produced =
                    tables.producedBy.find(item.itemId);
                bool ownProduct = produced != tables.producedBy.end() &&
                                  (produced->second & claimed) != 0;
                if (ownProduct)
                {
                    needed = true;
                }
                if (item.itemClass == ITEM_CLASS_TRADE_GOODS &&
                    item.subClass == ITEM_SUBCLASS_JEWELCRAFTING &&
                    (claimed & ProfessionBit(SKILL_JEWELCRAFTING)))
                {
                    needed = true;
                }
                if (NeedsProfessionTool(claimed, item.totemCategory, tables))
                {
                    needed = true;
                }
                if (UnreferencedToolBit(item.itemId) & claimed)
                {
                    needed = true;
                }
                if (IsClassPracticeItem(item.itemId, bot.cls))
                {
                    needed = true;
                }

                Check(give == !needed, label + ": trade goods decision mismatch");

                // Key rule assertions with explicit messages.
                if (ownProduct)
                {
                    Check(!give, label + ": own profession product was given away");
                }
                if (item.itemClass == ITEM_CLASS_TRADE_GOODS && item.onUse &&
                    MeetsRequirements(bot, item))
                {
                    Check(!give, label + ": usable trade good was given away");
                }
                if (reagents.find(item.itemId) != reagents.end())
                {
                    Check(!give, label + ": known recipe reagent was given away");
                }
                break;
            }
            case ITEM_CLASS_RECIPE:
            {
                bool expected = false;
                uint32 skill = item.recipeSkill;
                if (skill)
                {
                    if (BotSkillValue(bot, skill) <= 1)
                    {
                        expected = true;
                    }
                    else if (item.recipeTaughtSpell)
                    {
                        expected = BotKnowsSpell(bot, item.recipeTaughtSpell);
                    }
                }
                Check(give == expected, label + ": recipe decision mismatch");
                break;
            }
            case ITEM_CLASS_CONSUMABLE:
            {
                bool potionLike = item.subClass == ITEM_SUBCLASS_POTION ||
                                  item.subClass == ITEM_SUBCLASS_ELIXIR ||
                                  item.subClass == ITEM_SUBCLASS_FLASK ||
                                  item.subClass == ITEM_SUBCLASS_SCROLL;
                bool expected = false;
                if (potionLike)
                {
                    if (!MeetsRequirements(bot, item))
                    {
                        expected = true;
                    }
                    else if (!item.useEffects.empty())
                    {
                        expected = ConsumableIsUseless(bot.cls, item.useEffects);
                    }
                }
                Check(give == expected, label + ": consumable decision mismatch");
                break;
            }
            default:
                Check(!give, label + ": non material class was given away");
                break;
        }
    }
}

int main(int argc, char** argv)
{
    if (argc < 4)
    {
        std::cerr << "usage: " << argv[0] << " <items.tsv> <dbc_dir> <trainer_spells.tsv>\n";
        return 2;
    }

    SpellDb spells;
    Dbc lockDbc;
    RuleTables tables;
    if (!lockDbc.Load(argv[2] + std::string("/Lock.dbc")))
    {
        std::cerr << "cannot read " << argv[2] << "/Lock.dbc\n";
        return 2;
    }
    if (!LoadTrainerSpells(argv[3], tables.trainerSpells))
    {
        return 2;
    }
    if (!LoadRuleTables(argv[2], spells, tables))
    {
        return 2;
    }

    std::map<uint32, ItemRow> items;
    if (!LoadItems(argv[1], spells, lockDbc, items) || items.empty())
    {
        std::cerr << "cannot read items from " << argv[1] << "\n";
        return 2;
    }

    CraftedCases();

    std::map<uint32, std::vector<uint32> > spellsBySkill = SpellsBySkill(tables);
    uint32 const* skills = ProfessionSkills();

    long long evaluations = 0;
    long long bots = 0;
    long long given = 0;
    long long kept = 0;

    for (size_t c = 0; c < sizeof(kClasses) / sizeof(kClasses[0]); ++c)
    {
        ClassRow const& cls = kClasses[c];
        std::vector<std::pair<std::string, BotInfo> > profiles;
        profiles.push_back(std::make_pair(std::string(cls.name) + "/none",
                                          MakeBot(cls, spellsBySkill, 0, false)));
        for (uint32 i = 0; i < ProfessionSkillCount(); ++i)
        {
            profiles.push_back(std::make_pair(std::string(cls.name) + "/" + SkillName(skills[i]),
                                              MakeBot(cls, spellsBySkill, skills[i], false)));
        }
        profiles.push_back(std::make_pair(std::string(cls.name) + "/all",
                                          MakeBot(cls, spellsBySkill, 0, true)));

        for (size_t p = 0; p < profiles.size(); ++p)
        {
            ++bots;
            BotInfo const& bot = profiles[p].second;
            uint32 claimed = ClaimedProfessions(bot);
            std::set<uint32> reagents;
            CollectRecipeReagents(bot, tables, reagents);

            for (std::map<uint32, ItemRow>::const_iterator itr = items.begin();
                 itr != items.end(); ++itr)
            {
                bool give = ShouldGiveToMaster(bot, itr->second.info, tables, reagents);
                ++evaluations;
                if (give)
                {
                    ++given;
                }
                else
                {
                    ++kept;
                }
                VerifyDecision(profiles[p].first, bot, claimed, itr->second, give, tables, reagents);
            }
        }
    }

    // A profession at skill value 1 must behave exactly like no profession at
    // all, even when its profession spells are still in the spellbook.
    long long skillOneChecks = 0;
    for (size_t c = 0; c < sizeof(kClasses) / sizeof(kClasses[0]); ++c)
    {
        ClassRow const& cls = kClasses[c];
        BotInfo noneBot = MakeBot(cls, spellsBySkill, 0, false);
        BotInfo oneBot = MakeBot(cls, spellsBySkill, SKILL_ENGINEERING, false);
        oneBot.skills[SKILL_ENGINEERING] = 1;

        std::set<uint32> noneReagents;
        CollectRecipeReagents(noneBot, tables, noneReagents);
        std::set<uint32> oneReagents;
        CollectRecipeReagents(oneBot, tables, oneReagents);
        Check(oneReagents.empty(),
              std::string(cls.name) + "/engineering1: no reagents from skill 1 spells");

        uint32 oneClaimed = ClaimedProfessions(oneBot);
        Check(oneClaimed == 0,
              std::string(cls.name) + "/engineering1: skill 1 claims no profession");

        for (std::map<uint32, ItemRow>::const_iterator itr = items.begin();
             itr != items.end(); ++itr)
        {
            bool noneGive = ShouldGiveToMaster(noneBot, itr->second.info, tables, noneReagents);
            bool oneGive = ShouldGiveToMaster(oneBot, itr->second.info, tables, oneReagents);
            Check(oneGive == noneGive,
                  std::string(cls.name) + "/engineering1 differs from none on item " +
                  std::to_string(itr->first));
            VerifyDecision(std::string(cls.name) + "/engineering1", oneBot, oneClaimed,
                           itr->second, oneGive, tables, oneReagents);
            ++skillOneChecks;
        }
    }

    // Live data spot checks (only when the export contains the item).
    BotInfo angry = BasicBot(CLASS_MAGE, SKILL_ENGINEERING, 100);
    angry.knownSpells.insert(3923);
    angry.knownSpells.insert(3931);
    std::set<uint32> angryReagents;
    CollectRecipeReagents(angry, tables, angryReagents);

    std::map<uint32, ItemRow>::const_iterator found = items.find(4360);
    if (found != items.end())
    {
        Check(!ShouldGiveToMaster(angry, found->second.info, tables, angryReagents),
              "live: engineering bot keeps Rough Copper Bomb");
    }
    found = items.find(4365);
    if (found != items.end())
    {
        Check(!ShouldGiveToMaster(angry, found->second.info, tables, angryReagents),
              "live: engineering bot keeps Coarse Dynamite");
    }
    found = items.find(4357);
    if (found != items.end())
    {
        Check(!ShouldGiveToMaster(angry, found->second.info, tables, angryReagents),
              "live: engineering bot keeps Rough Blasting Powder");
    }

    BotInfo miner = MakeBot(kClasses[0], spellsBySkill, SKILL_MINING, false);
    std::set<uint32> minerReagents;
    CollectRecipeReagents(miner, tables, minerReagents);

    found = items.find(2770);
    if (found != items.end())
    {
        Check(!ShouldGiveToMaster(miner, found->second.info, tables, minerReagents),
              "live: miner keeps Copper Ore");
    }
    found = items.find(2840);
    if (found != items.end())
    {
        Check(ShouldGiveToMaster(miner, found->second.info, tables, minerReagents),
              "live: miner hands Copper Bar over");
    }
    found = items.find(3576);
    if (found != items.end())
    {
        Check(ShouldGiveToMaster(miner, found->second.info, tables, minerReagents),
              "live: miner hands Tin Bar over");
    }
    found = items.find(4360);
    if (found != items.end())
    {
        Check(ShouldGiveToMaster(miner, found->second.info, tables, minerReagents),
              "live: miner hands Rough Copper Bomb over");
    }

    BotInfo smith = MakeBot(kClasses[0], spellsBySkill, SKILL_BLACKSMITHING, false);
    std::set<uint32> smithReagents;
    CollectRecipeReagents(smith, tables, smithReagents);
    found = items.find(2840);
    if (found != items.end())
    {
        Check(!ShouldGiveToMaster(smith, found->second.info, tables, smithReagents),
              "live: blacksmith keeps Copper Bar for its recipes");
    }

    BotInfo jeweler = MakeBot(kClasses[0], spellsBySkill, SKILL_JEWELCRAFTING, false);
    std::set<uint32> jewelerReagents;
    CollectRecipeReagents(jeweler, tables, jewelerReagents);
    found = items.find(20815);
    if (found != items.end())
    {
        Check(!ShouldGiveToMaster(jeweler, found->second.info, tables, jewelerReagents),
              "live: jewelcrafter keeps Jeweler's Kit");
    }

    // Lockboxes stay with rogues, who can pick them.
    BotInfo rogueLive = MakeBot(kClasses[3], spellsBySkill, 0, false);
    std::set<uint32> rogueReagents;
    CollectRecipeReagents(rogueLive, tables, rogueReagents);
    uint32 const lockboxes[] = { 4632, 4633, 4634, 4636, 4637, 4638, 5758, 5759, 5760 };
    for (size_t i = 0; i < sizeof(lockboxes) / sizeof(lockboxes[0]); ++i)
    {
        found = items.find(lockboxes[i]);
        if (found != items.end())
        {
            Check(!ShouldGiveToMaster(rogueLive, found->second.info, tables, rogueReagents),
                  "live: rogue keeps lockbox " + std::to_string(lockboxes[i]));
        }
    }

    // Trainer-taught recipes only: an alchemist (skill 90, like Round) keeps
    // herbs used by trainer recipes even when it knows none of them, and
    // hands over materials that only appear in drop-only recipes.
    BotInfo alchemist = BasicBot(CLASS_PRIEST, SKILL_ALCHEMY, 90);
    std::set<uint32> alchemistReagents;
    CollectRecipeReagents(alchemist, tables, alchemistReagents);
    uint32 const trainerHerbs[] = { 2447, 785, 2449, 2452, 2450, 2453, 3820 };
    for (size_t i = 0; i < sizeof(trainerHerbs) / sizeof(trainerHerbs[0]); ++i)
    {
        found = items.find(trainerHerbs[i]);
        if (found != items.end())
        {
            Check(!ShouldGiveToMaster(alchemist, found->second.info, tables, alchemistReagents),
                  "live: alchemist keeps trainer-recipe reagent " + std::to_string(trainerHerbs[i]));
        }
    }
    uint32 const dropOnlyItems[] = { 1288, 13468 }; // Large Venom Sac, Black Lotus
    for (size_t i = 0; i < sizeof(dropOnlyItems) / sizeof(dropOnlyItems[0]); ++i)
    {
        found = items.find(dropOnlyItems[i]);
        if (found != items.end())
        {
            Check(ShouldGiveToMaster(alchemist, found->second.info, tables, alchemistReagents),
                  "live: alchemist hands drop-only recipe reagent " +
                  std::to_string(dropOnlyItems[i]) + " over");
        }
    }


    std::cout << "items=" << items.size() << " bots=" << bots
              << " evaluations=" << evaluations << "\n";
    std::cout << "given=" << given << " kept=" << kept << "\n";
    std::cout << "skill_one_evaluations=" << skillOneChecks << "\n";
    std::cout << "checks=" << g_checks << " failures=" << g_failures << "\n";
    for (size_t i = 0; i < g_failureText.size(); ++i)
    {
        std::cout << "FAIL: " << g_failureText[i] << "\n";
    }
    return g_failures ? 1 : 0;
}







