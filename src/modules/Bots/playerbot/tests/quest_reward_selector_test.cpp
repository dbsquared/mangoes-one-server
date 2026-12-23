/**
 * Offline unit test for ai::questreward::Decide().
 *
 * Run over the whole quest/item table exported from the live database:
 *   quest_reward_selector_test <items.tsv> <quests.tsv> [report.csv]
 *
 * Build (from the repo root, header-only so nothing is linked):
 *   g++ -std=c++17 -O2 \
 *       -Isrc/modules/Bots/playerbot -Isrc/game -Isrc/game/Object \
 *       -Isrc/game/Server -Isrc/shared \
 *       src/modules/Bots/playerbot/tests/quest_reward_selector_test.cpp \
 *       -o /tmp/quest_reward_selector_test
 *
 * The two TSV files are produced on the server with:
 *   mysql -B -N -e "SELECT entry,class,subclass,InventoryType,armor,
 *     AllowableClass,AllowableRace,RequiredLevel,IFNULL(RequiredSkill,0),
 *     IFNULL(requiredspell,0),dmg_min1,dmg_max1,delay,
 *     stat_type1,stat_value1,...,stat_type10,stat_value10
 *     FROM item_template" mangos1 > items.tsv
 *   mysql -B -N -e "SELECT entry,GREATEST(MinLevel,1),
 *     RewChoiceItemId1,...,RewChoiceItemId6 FROM quest_template
 *     WHERE ((RewChoiceItemId1>0)+(RewChoiceItemId2>0)+... )>=2" mangos1 > quests.tsv
 *
 * Every multi-choice quest is evaluated for all 9 classes, all 4 spec states
 * (no clear tab + 3 tabs) and two player levels. The test asserts the
 * invariants of the selector and also runs crafted cases with known answers.
 */

#include "strategy/actions/QuestRewardSelector.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

using namespace ai::questreward;

namespace
{
    int g_checks = 0;
    int g_failures = 0;
    std::vector<std::string> g_failureText;

    struct TestItem
    {
        Item base;
        uint32 reqSkill;
        uint32 reqSpell;
    };

    struct QuestRow
    {
        uint32 id;
        uint32 minLevel;
        std::vector<uint32> items;
    };

    struct ClassRow
    {
        uint8 cls;
        uint8 race;
        const char* name;
    };

    const ClassRow kClasses[] =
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

    std::vector<std::string> Split(std::string const& line, char sep)
    {
        std::vector<std::string> out;
        std::string current;
        for (size_t i = 0; i < line.size(); ++i)
        {
            if (line[i] == sep)
            {
                out.push_back(current);
                current.clear();
            }
            else if (line[i] != '\r')
            {
                current += line[i];
            }
        }
        out.push_back(current);
        return out;
    }

    bool Fail(std::string const& what)
    {
        ++g_failures;
        if (g_failureText.size() < 40)
        {
            g_failureText.push_back(what);
        }
        return false;
    }

    void Check(bool condition, std::string const& what)
    {
        ++g_checks;
        if (!condition)
        {
            Fail(what);
        }
    }

    bool LoadItems(const char* path, std::map<uint32, TestItem>& items)
    {
        std::ifstream in(path);
        if (!in)
        {
            std::cerr << "cannot open " << path << "\n";
            return false;
        }

        std::string line;
        while (std::getline(in, line))
        {
            if (line.empty())
            {
                continue;
            }

            std::vector<std::string> field = Split(line, '\t');
            if (field.size() < 34)
            {
                std::cerr << "bad item row (" << field.size() << " fields)\n";
                return false;
            }

            TestItem item;
            item.base.itemId = (uint32)strtoul(field[0].c_str(), NULL, 10);
            item.base.itemClass = (uint32)strtoul(field[1].c_str(), NULL, 10);
            item.base.subClass = (uint32)strtoul(field[2].c_str(), NULL, 10);
            item.base.inventoryType = (uint32)strtoul(field[3].c_str(), NULL, 10);
            item.base.armor = (uint32)strtoul(field[4].c_str(), NULL, 10);
            item.base.foodType = (uint32)strtoul(field[33].c_str(), NULL, 10);
            item.base.itemLevel = (uint32)strtoul(field[34].c_str(), NULL, 10);
            item.base.sellPrice = (uint32)strtoul(field[35].c_str(), NULL, 10);
            item.base.name = field.size() > 36 ? field[36] : std::string();
            item.base.allowableClass = (uint32)strtoul(field[5].c_str(), NULL, 10);
            item.base.allowableRace = (uint32)strtoul(field[6].c_str(), NULL, 10);
            item.base.requiredLevel = (uint32)strtoul(field[7].c_str(), NULL, 10);
            item.reqSkill = (uint32)strtoul(field[8].c_str(), NULL, 10);
            item.reqSpell = (uint32)strtoul(field[9].c_str(), NULL, 10);
            item.base.damageMin = (float)atof(field[10].c_str());
            item.base.damageMax = (float)atof(field[11].c_str());
            item.base.delay = (uint32)strtoul(field[12].c_str(), NULL, 10);

            for (int s = 0; s < 10; ++s)
            {
                item.base.statType[s] = (uint32)strtoul(field[13 + s * 2].c_str(), NULL, 10);
                item.base.statValue[s] = (int32)strtol(field[14 + s * 2].c_str(), NULL, 10);
            }

            items[item.base.itemId] = item;
        }

        return true;
    }

    bool LoadQuests(const char* path, std::vector<QuestRow>& quests)
    {
        std::ifstream in(path);
        if (!in)
        {
            std::cerr << "cannot open " << path << "\n";
            return false;
        }

        std::string line;
        while (std::getline(in, line))
        {
            if (line.empty())
            {
                continue;
            }

            std::vector<std::string> field = Split(line, '\t');
            if (field.size() < 3)
            {
                continue;
            }

            QuestRow quest;
            quest.id = (uint32)strtoul(field[0].c_str(), NULL, 10);
            quest.minLevel = (uint32)strtoul(field[1].c_str(), NULL, 10);
            for (size_t i = 2; i < field.size(); ++i)
            {
                uint32 id = (uint32)strtoul(field[i].c_str(), NULL, 10);
                if (id)
                {
                    quest.items.push_back(id);
                }
            }

            if (quest.items.size() >= 2)
            {
                quests.push_back(quest);
            }
        }

        return true;
    }

    struct PassInfo
    {
        int best;
        int winner;
        bool tie;
        bool anyUsable;
    };

    PassInfo Analyse(std::vector<Item> const& list, std::vector<Choice> const& choices, bool useDefault)
    {
        PassInfo info;
        info.best = 0;
        info.winner = -1;
        info.tie = false;
        info.anyUsable = false;

        for (size_t i = 0; i < list.size(); ++i)
        {
            if (!choices[i].usable)
            {
                continue;
            }
            info.anyUsable = true;

            int score = useDefault ? choices[i].defaultScore : choices[i].score;
            if (score > info.best)
            {
                info.best = score;
                info.winner = (int)i;
                info.tie = false;
            }
            else if (score == info.best)
            {
                info.tie = true;
            }
        }

        return info;
    }

    std::string DescribeQuest(QuestRow const& quest, ClassRow const& cls, int tab, uint32 level)
    {
        std::ostringstream out;
        out << "quest " << quest.id << " " << cls.name << " tab " << tab << " lvl " << level;
        return out.str();
    }

    void CheckDecision(QuestRow const& quest, ClassRow const& cls, Context const& ctx,
                       std::vector<Item> const& list, Decision const& decision)
    {
        std::string where = DescribeQuest(quest, cls, ctx.specTab, ctx.level);
        std::vector<Choice> const& choices = decision.choices;

        Check(choices.size() == list.size(), where + ": choice count mismatch");
        Check(decision.chosen >= -1 && decision.chosen < (int)list.size(),
              where + ": chosen index out of range");

        PassInfo cur = Analyse(list, choices, false);
        PassInfo def = Analyse(list, choices, true);

        int usableCount = 0;
        bool allNonEquip = true;
        for (size_t i = 0; i < choices.size(); ++i)
        {
            if (choices[i].usable)
            {
                ++usableCount;
                if (list[i].inventoryType != INVTYPE_NON_EQUIP)
                {
                    allNonEquip = false;
                }
            }
        }
        bool trivialPick = (usableCount == 1) || (usableCount > 1 && allNonEquip);

        if (usableCount == 0 && !list.empty())
        {
            // Nothing wearable: pick the most valuable item instead of asking.
            int expected = 0;
            for (size_t i = 1; i < list.size(); ++i)
            {
                if (BetterFallbackValue(list[i], list[expected]))
                {
                    expected = (int)i;
                }
            }
            Check(decision.chosen == expected, where + ": fallback should pick the best value item");
            Check(decision.reason == REASON_VALUE, where + ": fallback reason mismatch");
        }
        else if (decision.chosen >= 0)
        {
            int chosen = decision.chosen;
            Check(choices[chosen].usable, where + ": chose an unusable item");
            Check(IsUsable(list[chosen], ctx), where + ": IsUsable disagrees with choice");

            if (trivialPick)
            {
                // Single wearable item, or only non-equipment rewards: the
                // selector takes one even if every score is zero.
                if (usableCount > 1 && allNonEquip)
                {
                    int firstFood = -1;
                    int firstDrink = -1;
                    for (size_t i = 0; i < choices.size(); ++i)
                    {
                        if (!choices[i].usable)
                        {
                            continue;
                        }
                        ConsumableKind kind = GetConsumableKind(list[i]);
                        if (kind == CONSUMABLE_FOOD && firstFood < 0)
                        {
                            firstFood = (int)i;
                        }
                        else if (kind == CONSUMABLE_DRINK && firstDrink < 0)
                        {
                            firstDrink = (int)i;
                        }
                    }
                    int expected = NeedsMana(ctx.cls) ? firstDrink : firstFood;
                    if (expected >= 0)
                    {
                        Check(decision.chosen == expected,
                              where + ": wrong food/drink for class resource");
                    }
                }
            }
            else if (decision.reason == REASON_CURRENT)
            {
                Check(cur.winner == chosen, where + ": current winner mismatch");
                Check(!cur.tie, where + ": chose during a current-spec tie");
                Check(cur.best > 0, where + ": chose on a zero score");
            }
            else if (decision.reason == REASON_DEFAULT)
            {
                Check(def.winner == chosen, where + ": default winner mismatch");
                Check(!def.tie, where + ": chose during a default tie");
                Check(def.best > 0, where + ": chose on a zero default score");
                Check(!(cur.winner >= 0 && !cur.tie && cur.best > 0),
                      where + ": default used although current spec had a unique winner");
            }
            else
            {
                Fail(where + ": chose with REASON_NONE");
            }
        }
        else
        {
            Check(decision.reason == REASON_NONE, where + ": no choice but reason set");
            Check(usableCount != 0, where + ": asked although all rewards are unusable");
            Check(usableCount != 1, where + ": asked although exactly one item is usable");
            Check(!(usableCount > 1 && allNonEquip),
                  where + ": asked although all usable rewards are non-equipment");
            Check(!cur.anyUsable || cur.tie || cur.best == 0,
                  where + ": asked although current spec had a unique winner");
            Check(!def.anyUsable || def.tie || def.best == 0,
                  where + ": asked although default branch had a unique winner");
        }

        // Determinism: the same input must produce the same answer.
        Decision again = Decide(list, ctx);
        Check(again.chosen == decision.chosen && again.reason == decision.reason,
              where + ": decision is not deterministic");
    }

    Item MakeItem(uint32 id, uint32 itemClass, uint32 subClass, uint32 armor,
                  int stat1Type, int stat1Value, int stat2Type, int stat2Value,
                  float dmgMin, float dmgMax, uint32 delay)
    {
        Item item;
        item.itemId = id;
        item.itemClass = itemClass;
        item.subClass = subClass;
        item.inventoryType = 5;
        item.armor = armor;
        item.allowableClass = 0xFFFFFFFF;
        item.allowableRace = 0xFFFFFFFF;
        item.requiredLevel = 0;
        item.damageMin = dmgMin;
        item.damageMax = dmgMax;
        item.delay = delay;
        item.canUseItem = true;
        item.statType[0] = stat1Type;
        item.statValue[0] = stat1Value;
        item.statType[1] = stat2Type;
        item.statValue[1] = stat2Value;
        return item;
    }

    Context MakeContext(uint8 cls, uint8 race, int tab, uint32 level)
    {
        Context ctx;
        ctx.cls = cls;
        ctx.race = race;
        ctx.specTab = tab;
        ctx.level = level;
        return ctx;
    }

    void CraftedCases()
    {
        // Rogue: leather (armor 18) beats cloth (armor 9) even without stats.
        {
            std::vector<Item> list;
            list.push_back(MakeItem(1, ITEM_CLASS_ARMOR, ITEM_SUBCLASS_ARMOR_LEATHER, 18, 0, 0, 0, 0, 0, 0, 0));
            list.push_back(MakeItem(2, ITEM_CLASS_ARMOR, ITEM_SUBCLASS_ARMOR_CLOTH, 9, 0, 0, 0, 0, 0, 0, 0));
            Decision d = Decide(list, MakeContext(CLASS_ROGUE, 1, -1, 70));
            Check(d.chosen == 0 && d.reason == REASON_CURRENT, "crafted: rogue leather vs cloth");
        }

        // Mage: leather is not wearable, cloth wins by exclusion.
        {
            std::vector<Item> list;
            list.push_back(MakeItem(1, ITEM_CLASS_ARMOR, ITEM_SUBCLASS_ARMOR_LEATHER, 40, 0, 0, 0, 0, 0, 0, 0));
            list.push_back(MakeItem(2, ITEM_CLASS_ARMOR, ITEM_SUBCLASS_ARMOR_CLOTH, 10, 0, 0, 0, 0, 0, 0, 0));
            Decision d = Decide(list, MakeContext(CLASS_MAGE, 1, -1, 70));
            Check(d.chosen == 1 && d.reason == REASON_CURRENT, "crafted: mage cannot wear leather");
        }

        // Warrior: plate beats mail at equal stats.
        {
            std::vector<Item> list;
            list.push_back(MakeItem(1, ITEM_CLASS_ARMOR, ITEM_SUBCLASS_ARMOR_MAIL, 30, 0, 0, 0, 0, 0, 0, 0));
            list.push_back(MakeItem(2, ITEM_CLASS_ARMOR, ITEM_SUBCLASS_ARMOR_PLATE, 40, 0, 0, 0, 0, 0, 0, 0));
            Decision d = Decide(list, MakeContext(CLASS_WARRIOR, 1, -1, 70));
            Check(d.chosen == 1 && d.reason == REASON_CURRENT, "crafted: warrior plate vs mail");
        }

        // Warrior DPS tab scores strength, tank tab scores stamina.
        {
            std::vector<Item> list;
            list.push_back(MakeItem(1, ITEM_CLASS_ARMOR, ITEM_SUBCLASS_ARMOR_PLATE, 40, ITEM_MOD_STRENGTH, 20, 0, 0, 0, 0, 0));
            list.push_back(MakeItem(2, ITEM_CLASS_ARMOR, ITEM_SUBCLASS_ARMOR_PLATE, 40, ITEM_MOD_STAMINA, 20, 0, 0, 0, 0, 0));
            Decision dps = Decide(list, MakeContext(CLASS_WARRIOR, 1, 0, 70));
            Decision tank = Decide(list, MakeContext(CLASS_WARRIOR, 1, 2, 70));
            Check(dps.chosen == 0, "crafted: arms warrior takes strength");
            Check(tank.chosen == 1, "crafted: protection warrior takes stamina");
        }

        // Priest: caster stats on a staff beat a plain wand.
        {
            std::vector<Item> list;
            list.push_back(MakeItem(1, ITEM_CLASS_WEAPON, ITEM_SUBCLASS_WEAPON_STAFF, 0, ITEM_MOD_INTELLECT, 10, ITEM_MOD_SPIRIT, 5, 10, 20, 2000));
            list.push_back(MakeItem(2, ITEM_CLASS_WEAPON, ITEM_SUBCLASS_WEAPON_WAND, 0, ITEM_MOD_INTELLECT, 5, 0, 0, 10, 20, 1500));
            Decision d = Decide(list, MakeContext(CLASS_PRIEST, 1, 1, 70));
            Check(d.chosen == 0, "crafted: priest staff with intellect/spirit");
        }

        // Rogue: class weapon table still allows daggers; higher dps wins.
        {
            std::vector<Item> list;
            list.push_back(MakeItem(1, ITEM_CLASS_WEAPON, ITEM_SUBCLASS_WEAPON_DAGGER, 0, 0, 0, 0, 0, 30, 50, 1500));
            list.push_back(MakeItem(2, ITEM_CLASS_WEAPON, ITEM_SUBCLASS_WEAPON_MACE, 0, 0, 0, 0, 0, 20, 30, 2000));
            Decision d = Decide(list, MakeContext(CLASS_ROGUE, 1, -1, 70));
            Check(d.chosen == 0, "crafted: rogue picks the higher dps dagger");
        }

        // Warrior: a mage-only sword is excluded even though the class table
        // normally allows swords.
        {
            std::vector<Item> list;
            Item mageSword = MakeItem(1, ITEM_CLASS_WEAPON, ITEM_SUBCLASS_WEAPON_SWORD, 0, ITEM_MOD_INTELLECT, 30, 0, 0, 40, 60, 2000);
            mageSword.allowableClass = ClassMask(CLASS_MAGE) | ClassMask(CLASS_WARLOCK);
            list.push_back(mageSword);
            list.push_back(MakeItem(2, ITEM_CLASS_WEAPON, ITEM_SUBCLASS_WEAPON_MACE, 0, ITEM_MOD_STRENGTH, 5, 0, 0, 10, 20, 2000));
            Decision d = Decide(list, MakeContext(CLASS_WARRIOR, 1, -1, 70));
            Check(d.chosen == 1, "crafted: class restriction on a weapon is respected");
        }

        // Two identical items cannot be decided.
        {
            std::vector<Item> list;
            list.push_back(MakeItem(1, ITEM_CLASS_ARMOR, ITEM_SUBCLASS_ARMOR_CLOTH, 10, ITEM_MOD_INTELLECT, 10, 0, 0, 0, 0, 0));
            list.push_back(MakeItem(2, ITEM_CLASS_ARMOR, ITEM_SUBCLASS_ARMOR_CLOTH, 10, ITEM_MOD_INTELLECT, 10, 0, 0, 0, 0, 0));
            Decision d = Decide(list, MakeContext(CLASS_MAGE, 1, -1, 70));
            Check(d.chosen == -1 && d.reason == REASON_NONE, "crafted: identical items ask the master");
        }

        // Nothing wearable: pick by item level, then sell price, then name.
        {
            Item plate = MakeItem(1, ITEM_CLASS_ARMOR, ITEM_SUBCLASS_ARMOR_PLATE, 40, 0, 0, 0, 0, 0, 0, 0);
            Item leather = MakeItem(2, ITEM_CLASS_ARMOR, ITEM_SUBCLASS_ARMOR_LEATHER, 20, 0, 0, 0, 0, 0, 0, 0);
            plate.itemLevel = 22;
            plate.sellPrice = 10;
            plate.name = "Shucking Gloves";
            leather.itemLevel = 20;
            leather.sellPrice = 999;
            leather.name = "Crustacean Boots";

            std::vector<Item> list;
            list.push_back(plate);
            list.push_back(leather);
            Item& p = list[0];
            Item& l = list[1];

            Decision d = Decide(list, MakeContext(CLASS_MAGE, 1, -1, 70));
            Check(d.chosen == 0 && d.reason == REASON_VALUE,
                  "crafted: unusable fallback prefers higher item level");

            l.itemLevel = 22;
            d = Decide(list, MakeContext(CLASS_MAGE, 1, -1, 70));
            Check(d.chosen == 1 && d.reason == REASON_VALUE,
                  "crafted: unusable fallback prefers higher sell price at equal item level");

            l.sellPrice = 10;
            d = Decide(list, MakeContext(CLASS_MAGE, 1, -1, 70));
            Check(d.chosen == 1,
                  "crafted: unusable fallback picks alphabetically earlier name (Crustacean < Shucking)");

            l.name = "shucking gloves";
            d = Decide(list, MakeContext(CLASS_MAGE, 1, -1, 70));
            Check(d.chosen == 0,
                  "crafted: unusable fallback name compare is case-insensitive");

            l.name = "Beta Leather";
            p.name = "Alpha Plate";
            d = Decide(list, MakeContext(CLASS_MAGE, 1, -1, 70));
            Check(d.chosen == 0, "crafted: unusable fallback picks Alpha before Beta");

            std::vector<Item> reversed;
            reversed.push_back(l);
            reversed.push_back(p);
            d = Decide(reversed, MakeContext(CLASS_MAGE, 1, -1, 70));
            Check(d.chosen == 1 && d.reason == REASON_VALUE,
                  "crafted: unusable fallback is order independent");
        }

        // A zero-score consumable does not beat wearable armor.
        {
            std::vector<Item> list;
            Item bag = MakeItem(1, ITEM_CLASS_CONTAINER, 0, 0, 0, 0, 0, 0, 0, 0, 0);
            bag.inventoryType = INVTYPE_NON_EQUIP;
            list.push_back(bag);
            list.push_back(MakeItem(2, ITEM_CLASS_ARMOR, ITEM_SUBCLASS_ARMOR_PLATE, 10, ITEM_MOD_STAMINA, 5, 0, 0, 0, 0, 0));
            Decision d = Decide(list, MakeContext(CLASS_WARRIOR, 1, 2, 70));
            Check(d.chosen == 1, "crafted: armor beats a zero-score bag");
        }

        // Food vs drink: mana classes take water, rage/energy classes take food.
        {
            Item foodItem = MakeItem(1, ITEM_CLASS_CONSUMABLE, ITEM_SUBCLASS_FOOD, 0, 0, 0, 0, 0, 0, 0, 0);
            foodItem.inventoryType = INVTYPE_NON_EQUIP;
            foodItem.foodType = 1;

            Item drinkItem = MakeItem(2, ITEM_CLASS_CONSUMABLE, ITEM_SUBCLASS_FOOD, 0, 0, 0, 0, 0, 0, 0, 0);
            drinkItem.inventoryType = INVTYPE_NON_EQUIP;
            drinkItem.foodType = 0;

            std::vector<Item> list;
            list.push_back(foodItem);
            list.push_back(drinkItem);

            Decision mage = Decide(list, MakeContext(CLASS_MAGE, 1, -1, 70));
            Decision priest = Decide(list, MakeContext(CLASS_PRIEST, 1, -1, 70));
            Decision warrior = Decide(list, MakeContext(CLASS_WARRIOR, 1, -1, 70));
            Decision rogue = Decide(list, MakeContext(CLASS_ROGUE, 1, -1, 70));
            Check(mage.chosen == 1, "crafted: mage takes drink");
            Check(priest.chosen == 1, "crafted: priest takes drink");
            Check(warrior.chosen == 0, "crafted: warrior takes food");
            Check(rogue.chosen == 0, "crafted: rogue takes food");

            // Order must not matter.
            std::vector<Item> reversed;
            reversed.push_back(drinkItem);
            reversed.push_back(foodItem);
            Decision mageReversed = Decide(reversed, MakeContext(CLASS_MAGE, 1, -1, 70));
            Decision warriorReversed = Decide(reversed, MakeContext(CLASS_WARRIOR, 1, -1, 70));
            Check(mageReversed.chosen == 0, "crafted: mage takes drink when listed first");
            Check(warriorReversed.chosen == 1, "crafted: warrior takes food when listed second");

            // Only food on offer: a mana class still takes it.
            std::vector<Item> onlyFood;
            onlyFood.push_back(foodItem);
            onlyFood.push_back(MakeItem(3, ITEM_CLASS_CONSUMABLE, ITEM_SUBCLASS_FOOD, 0, 0, 0, 0, 0, 0, 0, 0));
            onlyFood[1].inventoryType = INVTYPE_NON_EQUIP;
            onlyFood[1].foodType = 2;
            Decision mageOnlyFood = Decide(onlyFood, MakeContext(CLASS_MAGE, 1, -1, 70));
            Check(mageOnlyFood.chosen >= 0, "crafted: mana class falls back to food");
        }

        // Level requirement is enforced inside the selector for weapons
        // (they bypass CanUseItem because weapon skill is ignored).
        {
            std::vector<Item> list;
            Item high = MakeItem(1, ITEM_CLASS_WEAPON, ITEM_SUBCLASS_WEAPON_STAFF, 0, ITEM_MOD_INTELLECT, 20, 0, 0, 50, 70, 2000);
            high.requiredLevel = 60;
            list.push_back(high);
            list.push_back(MakeItem(2, ITEM_CLASS_WEAPON, ITEM_SUBCLASS_WEAPON_STAFF, 0, ITEM_MOD_INTELLECT, 1, 0, 0, 5, 10, 2000));
            Decision d = Decide(list, MakeContext(CLASS_MAGE, 1, -1, 10));
            Check(d.chosen == 1, "crafted: level requirement excludes high-level weapon");
        }

        // Armor relies on the caller's CanUseItem() result.
        {
            std::vector<Item> list;
            Item armor = MakeItem(1, ITEM_CLASS_ARMOR, ITEM_SUBCLASS_ARMOR_CLOTH, 50, ITEM_MOD_INTELLECT, 20, 0, 0, 0, 0, 0);
            armor.canUseItem = false;
            list.push_back(armor);
            list.push_back(MakeItem(2, ITEM_CLASS_ARMOR, ITEM_SUBCLASS_ARMOR_CLOTH, 5, ITEM_MOD_INTELLECT, 1, 0, 0, 0, 0, 0));
            Decision d = Decide(list, MakeContext(CLASS_MAGE, 1, -1, 10));
            Check(d.chosen == 1, "crafted: caller CanUseItem result is respected");
        }
    }
}

int main(int argc, char** argv)
{
    if (argc < 3)
    {
        std::cerr << "usage: " << argv[0] << " <items.tsv> <quests.tsv> [report.csv]\n";
        return 2;
    }

    std::map<uint32, TestItem> items;
    std::vector<QuestRow> quests;
    if (!LoadItems(argv[1], items) || !LoadQuests(argv[2], quests))
    {
        return 2;
    }

    std::ofstream report;
    bool writeReport = argc >= 4;
    if (writeReport)
    {
        report.open(argv[3]);
        report << "quest,minLevel,class,race,tab,level,itemCount,usableCount,chosenItem,reason,score,usable\n";
    }

    CraftedCases();

    long long evaluations = 0;
    long long currentPicks = 0;
    long long defaultPicks = 0;
    long long valuePicks = 0;
    long long asks = 0;
    std::map<std::string, long long> askByClass;

    const int tabStates[] = { -1, 0, 1, 2 };

    for (size_t q = 0; q < quests.size(); ++q)
    {
        QuestRow const& quest = quests[q];

        for (size_t c = 0; c < sizeof(kClasses) / sizeof(kClasses[0]); ++c)
        {
            ClassRow const& cls = kClasses[c];

            uint32 levels[2];
            levels[0] = quest.minLevel + 2 > 70 ? 70 : quest.minLevel + 2;
            levels[1] = 70;

            for (int levelIndex = 0; levelIndex < 2; ++levelIndex)
            {
                if (levelIndex == 1 && levels[1] == levels[0])
                {
                    continue;
                }

                uint32 level = levels[levelIndex];
                Context ctx = MakeContext(cls.cls, cls.race, -1, level);

                std::vector<Item> list;
                for (size_t i = 0; i < quest.items.size(); ++i)
                {
                    std::map<uint32, TestItem>::iterator found = items.find(quest.items[i]);
                    if (found == items.end())
                    {
                        continue;
                    }

                    TestItem const& src = found->second;
                    Item item = src.base;
                    item.canUseItem =
                        (item.allowableClass & ClassMask(cls.cls)) != 0 &&
                        (item.allowableRace & RaceMask(cls.race)) != 0 &&
                        level >= item.requiredLevel &&
                        src.reqSkill == 0 && src.reqSpell == 0;
                    list.push_back(item);
                }

                if (list.size() < 2)
                {
                    continue;
                }

                for (size_t t = 0; t < sizeof(tabStates) / sizeof(tabStates[0]); ++t)
                {
                    ctx.specTab = tabStates[t];
                    Decision d = Decide(list, ctx);

                    ++evaluations;
                    if (d.chosen >= 0)
                    {
                        if (d.reason == REASON_CURRENT)
                        {
                            ++currentPicks;
                        }
                        else if (d.reason == REASON_DEFAULT)
                        {
                            ++defaultPicks;
                        }
                        else
                        {
                            ++valuePicks;
                        }
                    }
                    else
                    {
                        ++asks;
                        ++askByClass[cls.name];
                    }

                    CheckDecision(quest, cls, ctx, list, d);

                    if (writeReport)
                    {
                        int score = d.chosen >= 0
                            ? (d.reason == REASON_DEFAULT ? d.choices[d.chosen].defaultScore : d.choices[d.chosen].score)
                            : 0;
                        int usableCount = 0;
                        for (size_t u = 0; u < d.choices.size(); ++u)
                        {
                            if (d.choices[u].usable)
                            {
                                ++usableCount;
                            }
                        }
                        report << quest.id << "," << quest.minLevel << "," << cls.name << ","
                               << (int)cls.race << "," << tabStates[t] << "," << level << ","
                               << list.size() << "," << usableCount << ","
                               << (d.chosen >= 0 ? (int)list[d.chosen].itemId : 0) << ","
                               << (d.reason == REASON_CURRENT ? "current" :
                                   d.reason == REASON_DEFAULT ? "default" :
                                   d.reason == REASON_VALUE ? "value" : "ask") << ","
                               << score << ","
                               << (d.chosen >= 0 && d.choices[d.chosen].usable ? 1 : 0) << "\n";
                    }
                }
            }
        }
    }

    std::cout << "quests=" << quests.size()
              << " items=" << items.size()
              << " evaluations=" << evaluations << "\n";
    std::cout << "picked_current=" << currentPicks
              << " picked_default=" << defaultPicks
              << " picked_value=" << valuePicks
              << " asked_master=" << asks << "\n";
    for (std::map<std::string, long long>::iterator i = askByClass.begin(); i != askByClass.end(); ++i)
    {
        std::cout << "  asked " << i->first << ": " << i->second << "\n";
    }

    std::cout << "checks=" << g_checks << " failures=" << g_failures << "\n";
    for (size_t i = 0; i < g_failureText.size(); ++i)
    {
        std::cout << "FAIL: " << g_failureText[i] << "\n";
    }

    return g_failures ? 1 : 0;
}
