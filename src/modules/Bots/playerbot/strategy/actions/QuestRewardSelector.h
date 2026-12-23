#pragma once

/**
 * Pure quest-reward selection logic.
 *
 * Everything here works on plain data (no Player, no ObjectMgr, no database),
 * so the real rules can be exercised by a standalone unit test over the whole
 * quest/item table. TalkToQuestGiverAction only converts ItemPrototype into
 * Item and acts on the returned Decision.
 */

#include "ItemPrototype.h"
#include "SharedDefines.h"

#include <vector>
#include <string>
#include <cstdint>

namespace ai
{
namespace questreward
{
    enum Role
    {
        ROLE_TANK = 0,
        ROLE_HEAL,
        ROLE_MELEE_DPS,
        ROLE_CASTER_DPS
    };

    enum ConsumableKind
    {
        CONSUMABLE_NONE = 0,
        CONSUMABLE_FOOD,
        CONSUMABLE_DRINK
    };

    struct Item
    {
        uint32 itemId = 0;
        uint32 itemClass = 0;
        uint32 subClass = 0;
        uint32 inventoryType = 0;
        uint32 foodType = 0;    // > 0 for food, 0 for drink, only for subclass 5
        uint32 armor = 0;
        uint32 allowableClass = 0;
        uint32 allowableRace = 0;
        uint32 requiredLevel = 0;
        float damageMin = 0.0f;
        float damageMax = 0.0f;
        uint32 delay = 0;
        uint32 statType[10] = {};
        int32 statValue[10] = {};
        bool canUseItem = false;    // Player::CanUseItem() result; ignored for weapons
        uint32 itemLevel = 0;       // fallback ranking when no reward is usable
        uint32 sellPrice = 0;
        std::string name;
    };

    struct Context
    {
        uint8 cls;
        uint8 race;
        uint32 level;
        int specTab;        // -1 = no clear main talent tab
    };

    struct Choice
    {
        uint8 index;        // index into the item vector
        bool usable;
        int score;          // score under the current (or default) role
        int defaultScore;   // score under the class default role
    };

    enum Reason
    {
        REASON_NONE = 0,
        REASON_CURRENT,
        REASON_DEFAULT,
        REASON_VALUE        // no usable reward: best item level / sell price / name
    };

    struct Decision
    {
        std::vector<Choice> choices;
        int chosen;         // index into the item vector, -1 = ask the master
        Reason reason;
        Role role;
        int specTab;
    };

    inline uint32 ClassMask(uint8 cls)
    {
        return cls ? (1u << (cls - 1)) : 0;
    }

    inline uint32 RaceMask(uint8 race)
    {
        return race ? (1u << (race - 1)) : 0;
    }

    // Same class-weapon table as PlayerbotFactory::CanEquipWeapon. Weapon
    // skill is deliberately ignored: a bot may not have trained the weapon yet.
    inline bool ClassSupportsWeapon(uint8 cls, uint32 subClass)
    {
        switch (cls)
        {
        case CLASS_PRIEST:
            return subClass == ITEM_SUBCLASS_WEAPON_STAFF ||
                   subClass == ITEM_SUBCLASS_WEAPON_WAND ||
                   subClass == ITEM_SUBCLASS_WEAPON_MACE;
        case CLASS_MAGE:
        case CLASS_WARLOCK:
            return subClass == ITEM_SUBCLASS_WEAPON_STAFF ||
                   subClass == ITEM_SUBCLASS_WEAPON_WAND ||
                   subClass == ITEM_SUBCLASS_WEAPON_DAGGER ||
                   subClass == ITEM_SUBCLASS_WEAPON_SWORD;
        case CLASS_WARRIOR:
            return subClass == ITEM_SUBCLASS_WEAPON_MACE2 ||
                   subClass == ITEM_SUBCLASS_WEAPON_AXE ||
                   subClass == ITEM_SUBCLASS_WEAPON_POLEARM ||
                   subClass == ITEM_SUBCLASS_WEAPON_SWORD2 ||
                   subClass == ITEM_SUBCLASS_WEAPON_MACE ||
                   subClass == ITEM_SUBCLASS_WEAPON_SWORD ||
                   subClass == ITEM_SUBCLASS_WEAPON_GUN ||
                   subClass == ITEM_SUBCLASS_WEAPON_CROSSBOW ||
                   subClass == ITEM_SUBCLASS_WEAPON_BOW ||
                   subClass == ITEM_SUBCLASS_WEAPON_THROWN;
        case CLASS_PALADIN:
            return subClass == ITEM_SUBCLASS_WEAPON_MACE2 ||
                   subClass == ITEM_SUBCLASS_WEAPON_SWORD2 ||
                   subClass == ITEM_SUBCLASS_WEAPON_MACE ||
                   subClass == ITEM_SUBCLASS_WEAPON_AXE2 ||
                   subClass == ITEM_SUBCLASS_WEAPON_SWORD;
        case CLASS_SHAMAN:
            return subClass == ITEM_SUBCLASS_WEAPON_MACE ||
                   subClass == ITEM_SUBCLASS_WEAPON_AXE ||
                   subClass == ITEM_SUBCLASS_WEAPON_FIST ||
                   subClass == ITEM_SUBCLASS_WEAPON_MACE2 ||
                   subClass == ITEM_SUBCLASS_WEAPON_AXE2 ||
                   subClass == ITEM_SUBCLASS_WEAPON_DAGGER ||
                   subClass == ITEM_SUBCLASS_WEAPON_STAFF;
        case CLASS_DRUID:
            return subClass == ITEM_SUBCLASS_WEAPON_MACE ||
                   subClass == ITEM_SUBCLASS_WEAPON_MACE2 ||
                   subClass == ITEM_SUBCLASS_WEAPON_DAGGER ||
                   subClass == ITEM_SUBCLASS_WEAPON_STAFF;
        case CLASS_HUNTER:
            return subClass == ITEM_SUBCLASS_WEAPON_AXE2 ||
                   subClass == ITEM_SUBCLASS_WEAPON_AXE ||
                   subClass == ITEM_SUBCLASS_WEAPON_SWORD2 ||
                   subClass == ITEM_SUBCLASS_WEAPON_POLEARM ||
                   subClass == ITEM_SUBCLASS_WEAPON_FIST ||
                   subClass == ITEM_SUBCLASS_WEAPON_GUN ||
                   subClass == ITEM_SUBCLASS_WEAPON_CROSSBOW ||
                   subClass == ITEM_SUBCLASS_WEAPON_STAFF ||
                   subClass == ITEM_SUBCLASS_WEAPON_BOW;
        case CLASS_ROGUE:
            return subClass == ITEM_SUBCLASS_WEAPON_DAGGER ||
                   subClass == ITEM_SUBCLASS_WEAPON_SWORD ||
                   subClass == ITEM_SUBCLASS_WEAPON_FIST ||
                   subClass == ITEM_SUBCLASS_WEAPON_MACE ||
                   subClass == ITEM_SUBCLASS_WEAPON_GUN ||
                   subClass == ITEM_SUBCLASS_WEAPON_CROSSBOW ||
                   subClass == ITEM_SUBCLASS_WEAPON_BOW ||
                   subClass == ITEM_SUBCLASS_WEAPON_THROWN;
        default:
            return true;
        }
    }

    // Player::CanUseItem() does not check armor proficiency, so a caster would
    // otherwise be offered leather/mail rewards it cannot really wear.
    inline bool ClassCanWearArmor(uint8 cls, uint32 subClass)
    {
        if (subClass == ITEM_SUBCLASS_ARMOR_SHIELD)
        {
            return cls == CLASS_WARRIOR || cls == CLASS_PALADIN || cls == CLASS_SHAMAN;
        }
        if (subClass < ITEM_SUBCLASS_ARMOR_CLOTH || subClass > ITEM_SUBCLASS_ARMOR_PLATE)
        {
            return true;
        }

        int maxType = 0;
        switch (cls)
        {
        case CLASS_WARRIOR:
        case CLASS_PALADIN:
            maxType = ITEM_SUBCLASS_ARMOR_PLATE;
            break;
        case CLASS_HUNTER:
        case CLASS_SHAMAN:
            maxType = ITEM_SUBCLASS_ARMOR_MAIL;
            break;
        case CLASS_ROGUE:
        case CLASS_DRUID:
            maxType = ITEM_SUBCLASS_ARMOR_LEATHER;
            break;
        case CLASS_PRIEST:
        case CLASS_MAGE:
        case CLASS_WARLOCK:
            maxType = ITEM_SUBCLASS_ARMOR_CLOTH;
            break;
        default:
            return true;
        }
        return (int)subClass <= maxType;
    }

    // Food & Drink share subclass 5; only food has a non-zero FoodType.
    inline ConsumableKind GetConsumableKind(Item const& item)
    {
        if (item.itemClass != ITEM_CLASS_CONSUMABLE ||
            item.subClass != ITEM_SUBCLASS_FOOD)
        {
            return CONSUMABLE_NONE;
        }
        return item.foodType > 0 ? CONSUMABLE_FOOD : CONSUMABLE_DRINK;
    }

    // Warriors and rogues have no mana bar, so they prefer food over water.
    inline bool NeedsMana(uint8 cls)
    {
        return cls != CLASS_WARRIOR && cls != CLASS_ROGUE;
    }

    // Case-insensitive alphabetical order, used as the last fallback
    // tie-breaker when every reward is unusable for the bot.
    inline int CompareNameNoCase(std::string const& a, std::string const& b)
    {
        size_t n = a.size() < b.size() ? a.size() : b.size();
        for (size_t i = 0; i < n; ++i)
        {
            unsigned char ca = (unsigned char)a[i];
            unsigned char cb = (unsigned char)b[i];
            if (ca >= 'A' && ca <= 'Z')
            {
                ca = (unsigned char)(ca - 'A' + 'a');
            }
            if (cb >= 'A' && cb <= 'Z')
            {
                cb = (unsigned char)(cb - 'A' + 'a');
            }
            if (ca != cb)
            {
                return ca < cb ? -1 : 1;
            }
        }
        if (a.size() == b.size())
        {
            return 0;
        }
        return a.size() < b.size() ? -1 : 1;
    }

    // When nothing on offer is wearable, still finish the turn-in: prefer the
    // higher item level, then the higher sell price, then the earlier name.
    inline bool BetterFallbackValue(Item const& a, Item const& b)
    {
        if (a.itemLevel != b.itemLevel)
        {
            return a.itemLevel > b.itemLevel;
        }
        if (a.sellPrice != b.sellPrice)
        {
            return a.sellPrice > b.sellPrice;
        }
        return CompareNameNoCase(a.name, b.name) < 0;
    }

    inline bool IsUsable(Item const& item, Context const& ctx)
    {
        if (item.itemClass == ITEM_CLASS_WEAPON)
        {
            if ((item.allowableClass & ClassMask(ctx.cls)) == 0 ||
                (item.allowableRace & RaceMask(ctx.race)) == 0)
            {
                return false;
            }
            if (ctx.level < item.requiredLevel)
            {
                return false;
            }
            return ClassSupportsWeapon(ctx.cls, item.subClass);
        }

        // Consumables, bags and other non-equipment rewards cannot be worn,
        // but they are still usable; keep them as zero-score fallbacks.
        if (item.inventoryType == INVTYPE_NON_EQUIP)
        {
            return true;
        }

        if (item.itemClass == ITEM_CLASS_ARMOR &&
            !ClassCanWearArmor(ctx.cls, item.subClass))
        {
            return false;
        }

        return item.canUseItem;
    }

    // Armor type is a strong class signal even when two rewards have no stat
    // modifiers at all (e.g. low-level leather vs cloth bracers).
    inline int ArmorSubClassScore(uint8 cls, uint32 subClass)
    {
        int preferred = 0;
        switch (cls)
        {
        case CLASS_WARRIOR:
        case CLASS_PALADIN:
            preferred = ITEM_SUBCLASS_ARMOR_PLATE;
            break;
        case CLASS_HUNTER:
        case CLASS_SHAMAN:
            preferred = ITEM_SUBCLASS_ARMOR_MAIL;
            break;
        case CLASS_ROGUE:
        case CLASS_DRUID:
            preferred = ITEM_SUBCLASS_ARMOR_LEATHER;
            break;
        case CLASS_PRIEST:
        case CLASS_MAGE:
        case CLASS_WARLOCK:
            preferred = ITEM_SUBCLASS_ARMOR_CLOTH;
            break;
        default:
            return 0;
        }

        if ((int)subClass == preferred)
        {
            return 10;
        }
        if ((int)subClass == preferred - 1)
        {
            return 3;
        }
        return 0;
    }

    inline int StatWeight(uint32 mod, Role role)
    {
        switch (role)
        {
        case ROLE_TANK:
            switch (mod)
            {
            case ITEM_MOD_STAMINA:
            case ITEM_MOD_HEALTH:
            case ITEM_MOD_DEFENSE_SKILL_RATING:
                return 10;
            case ITEM_MOD_DODGE_RATING:
            case ITEM_MOD_PARRY_RATING:
                return 8;
            case ITEM_MOD_BLOCK_RATING:
                return 6;
            case ITEM_MOD_STRENGTH:
                return 5;
            case ITEM_MOD_AGILITY:
            case ITEM_MOD_EXPERTISE_RATING:
                return 4;
            case ITEM_MOD_HIT_RATING:
            case ITEM_MOD_HIT_MELEE_RATING:
            case ITEM_MOD_HIT_RANGED_RATING:
                return 3;
            case ITEM_MOD_INTELLECT:
            case ITEM_MOD_SPIRIT:
            case ITEM_MOD_MANA:
            case ITEM_MOD_RESILIENCE_RATING:
            case ITEM_MOD_CRIT_RATING:
            case ITEM_MOD_CRIT_MELEE_RATING:
            case ITEM_MOD_CRIT_RANGED_RATING:
            case ITEM_MOD_HASTE_RATING:
            case ITEM_MOD_HASTE_MELEE_RATING:
            case ITEM_MOD_HASTE_RANGED_RATING:
                return 2;
            default:
                return 0;
            }
        case ROLE_HEAL:
            switch (mod)
            {
            case ITEM_MOD_INTELLECT:
                return 10;
            case ITEM_MOD_SPIRIT:
                return 8;
            case ITEM_MOD_HASTE_SPELL_RATING:
            case ITEM_MOD_HASTE_RATING:
                return 7;
            case ITEM_MOD_MANA:
            case ITEM_MOD_HIT_SPELL_RATING:
            case ITEM_MOD_HIT_RATING:
            case ITEM_MOD_CRIT_SPELL_RATING:
            case ITEM_MOD_CRIT_RATING:
                return 6;
            case ITEM_MOD_STAMINA:
            case ITEM_MOD_HEALTH:
                return 2;
            default:
                return 0;
            }
        case ROLE_MELEE_DPS:
            switch (mod)
            {
            case ITEM_MOD_AGILITY:
                return 10;
            case ITEM_MOD_STRENGTH:
                return 8;
            case ITEM_MOD_HIT_RATING:
            case ITEM_MOD_HIT_MELEE_RATING:
            case ITEM_MOD_HIT_RANGED_RATING:
            case ITEM_MOD_CRIT_RATING:
            case ITEM_MOD_CRIT_MELEE_RATING:
            case ITEM_MOD_CRIT_RANGED_RATING:
                return 7;
            case ITEM_MOD_HASTE_RATING:
            case ITEM_MOD_HASTE_MELEE_RATING:
            case ITEM_MOD_HASTE_RANGED_RATING:
            case ITEM_MOD_EXPERTISE_RATING:
                return 6;
            case ITEM_MOD_STAMINA:
            case ITEM_MOD_HEALTH:
                return 2;
            case ITEM_MOD_INTELLECT:
                return 1;
            default:
                return 0;
            }
        case ROLE_CASTER_DPS:
            switch (mod)
            {
            case ITEM_MOD_INTELLECT:
                return 10;
            case ITEM_MOD_HIT_SPELL_RATING:
            case ITEM_MOD_HIT_RATING:
            case ITEM_MOD_CRIT_SPELL_RATING:
            case ITEM_MOD_CRIT_RATING:
            case ITEM_MOD_HASTE_SPELL_RATING:
            case ITEM_MOD_HASTE_RATING:
                return 8;
            case ITEM_MOD_SPIRIT:
                return 6;
            case ITEM_MOD_MANA:
                return 5;
            case ITEM_MOD_STAMINA:
            case ITEM_MOD_HEALTH:
                return 2;
            default:
                return 0;
            }
        }
        return 0;
    }

    inline int ScoreItem(Item const& item, uint8 cls, Role role)
    {
        int score = 0;
        for (uint32 i = 0; i < 10; ++i)
        {
            if (item.statValue[i] > 0)
            {
                score += StatWeight(item.statType[i], role) * item.statValue[i];
            }
        }

        // Armor value is the primary signal for otherwise-statless armor
        // rewards: when the bot can wear both, the higher-armor one wins.
        if (item.itemClass == ITEM_CLASS_ARMOR)
        {
            score += ArmorSubClassScore(cls, item.subClass);
            if (role == ROLE_TANK || role == ROLE_MELEE_DPS)
            {
                score += (int)item.armor * 2;
            }
            else
            {
                score += (int)item.armor;
            }
        }

        // Weapon damage only matters for physical roles.
        if (item.itemClass == ITEM_CLASS_WEAPON && item.delay > 0)
        {
            float dps = (item.damageMin + item.damageMax) * 500.0f / (float)item.delay;
            if (role == ROLE_MELEE_DPS)
            {
                score += (int)(dps * 3.0f);
            }
            else if (role == ROLE_TANK)
            {
                score += (int)(dps * 1.0f);
            }
        }

        return score;
    }

    inline bool RoleForTab(uint8 cls, int tab, Role& role)
    {
        switch (cls)
        {
        case CLASS_WARRIOR:
            role = (tab == 2) ? ROLE_TANK : ROLE_MELEE_DPS;
            return true;
        case CLASS_PALADIN:
            role = (tab == 1) ? ROLE_TANK : ROLE_MELEE_DPS;
            return true;
        case CLASS_PRIEST:
            role = (tab == 2) ? ROLE_CASTER_DPS : ROLE_HEAL;
            return true;
        case CLASS_SHAMAN:
            role = (tab == 0) ? ROLE_CASTER_DPS :
                   (tab == 2) ? ROLE_HEAL : ROLE_MELEE_DPS;
            return true;
        case CLASS_DRUID:
            role = (tab == 0) ? ROLE_CASTER_DPS :
                   (tab == 2) ? ROLE_HEAL : ROLE_TANK;
            return true;
        case CLASS_MAGE:
        case CLASS_WARLOCK:
            role = ROLE_CASTER_DPS;
            return true;
        case CLASS_HUNTER:
        case CLASS_ROGUE:
            role = ROLE_MELEE_DPS;
            return true;
        default:
            return false;
        }
    }

    inline Role DefaultRoleForClass(uint8 cls)
    {
        switch (cls)
        {
        case CLASS_WARRIOR:
        case CLASS_PALADIN:
            return ROLE_TANK;
        case CLASS_PRIEST:
            return ROLE_HEAL;
        case CLASS_MAGE:
        case CLASS_WARLOCK:
        case CLASS_DRUID:
            return ROLE_CASTER_DPS;
        case CLASS_HUNTER:
        case CLASS_ROGUE:
        case CLASS_SHAMAN:
        default:
            return ROLE_MELEE_DPS;
        }
    }

    inline const char* RoleName(Role role)
    {
        switch (role)
        {
        case ROLE_TANK:       return "Tank";
        case ROLE_HEAL:       return "Healer";
        case ROLE_CASTER_DPS: return "Caster DPS";
        default:              return "Melee DPS";
        }
    }

    inline const char* TabName(uint8 cls, int tab)
    {
        static const char* const names[][3] =
        {
            { "Arms",          "Fury",         "Protection"   }, // WARRIOR
            { "Discipline",    "Holy",         "Shadow"       }, // PRIEST
            { "Arcane",        "Fire",         "Frost"        }, // MAGE
            { "Affliction",    "Demonology",   "Destruction"  }, // WARLOCK
            { "Holy",          "Protection",   "Retribution"  }, // PALADIN
            { "Elemental",     "Enhancement",  "Restoration"  }, // SHAMAN
            { "Balance",       "Feral",        "Restoration"  }, // DRUID
            { "Beast Mastery", "Marksmanship", "Survival"     }, // HUNTER
            { "Assassination", "Combat",       "Subtlety"     }  // ROGUE
        };

        int row = -1;
        switch (cls)
        {
        case CLASS_WARRIOR: row = 0; break;
        case CLASS_PRIEST:  row = 1; break;
        case CLASS_MAGE:    row = 2; break;
        case CLASS_WARLOCK: row = 3; break;
        case CLASS_PALADIN: row = 4; break;
        case CLASS_SHAMAN:  row = 5; break;
        case CLASS_DRUID:   row = 6; break;
        case CLASS_HUNTER:  row = 7; break;
        case CLASS_ROGUE:   row = 8; break;
        }
        if (row < 0 || tab < 0 || tab > 2)
        {
            return "unknown";
        }
        return names[row][tab];
    }

    inline Decision Decide(std::vector<Item> const& items, Context const& ctx)
    {
        Decision decision;
        decision.chosen = -1;
        decision.reason = REASON_NONE;
        decision.specTab = ctx.specTab;
        decision.role = DefaultRoleForClass(ctx.cls);

        bool hasCurrentSpec = false;
        Role currentRole = DefaultRoleForClass(ctx.cls);
        if (ctx.specTab >= 0 && RoleForTab(ctx.cls, ctx.specTab, currentRole))
        {
            hasCurrentSpec = true;
            decision.role = currentRole;
        }
        Role defaultRole = DefaultRoleForClass(ctx.cls);

        decision.choices.resize(items.size());
        for (size_t i = 0; i < items.size(); ++i)
        {
            Choice choice;
            choice.index = (uint8)i;
            choice.usable = IsUsable(items[i], ctx);
            choice.score = choice.usable ? ScoreItem(items[i], ctx.cls,
                    hasCurrentSpec ? currentRole : defaultRole) : 0;
            choice.defaultScore = choice.usable ? ScoreItem(items[i], ctx.cls, defaultRole) : 0;
            decision.choices[i] = choice;
        }

        int currentWinner = -1;
        int defaultWinner = -1;
        int currentBest = 0;
        int defaultBest = 0;
        bool currentTie = false;
        bool defaultTie = false;
        int usableCount = 0;
        int onlyUsable = -1;

        for (size_t i = 0; i < decision.choices.size(); ++i)
        {
            Choice& choice = decision.choices[i];
            if (!choice.usable)
            {
                continue;
            }

            ++usableCount;
            onlyUsable = (int)i;

            if (choice.score > currentBest)
            {
                currentBest = choice.score;
                currentWinner = (int)i;
                currentTie = false;
            }
            else if (choice.score == currentBest)
            {
                currentTie = true;
            }

            if (choice.defaultScore > defaultBest)
            {
                defaultBest = choice.defaultScore;
                defaultWinner = (int)i;
                defaultTie = false;
            }
            else if (choice.defaultScore == defaultBest)
            {
                defaultTie = true;
            }
        }

        if (!currentTie && currentWinner >= 0 && currentBest > 0)
        {
            decision.chosen = currentWinner;
            decision.reason = REASON_CURRENT;
        }
        else if (!defaultTie && defaultWinner >= 0 && defaultBest > 0)
        {
            decision.chosen = defaultWinner;
            decision.reason = REASON_DEFAULT;
            decision.role = defaultRole;
        }
        else if (usableCount == 1)
        {
            // Only one wearable reward: take it even when it has no stats.
            // Asking the master here would just waste a turn-in.
            decision.chosen = onlyUsable;
            decision.reason = hasCurrentSpec ? REASON_CURRENT : REASON_DEFAULT;
            decision.role = hasCurrentSpec ? currentRole : defaultRole;
        }
        else if (usableCount > 1)
        {
            // Nothing wearable on offer. Food and drink both restore a
            // resource, so pick by class: mana users take drink/water, the
            // rest take food. Any other non-equipment choice falls back to
            // the first usable one.
            bool allNonEquip = true;
            int firstUsable = -1;
            int firstFood = -1;
            int firstDrink = -1;
            for (size_t i = 0; i < items.size(); ++i)
            {
                if (!decision.choices[i].usable)
                {
                    continue;
                }
                if (firstUsable < 0)
                {
                    firstUsable = (int)i;
                }
                if (items[i].inventoryType != INVTYPE_NON_EQUIP)
                {
                    allNonEquip = false;
                    break;
                }

                ConsumableKind kind = GetConsumableKind(items[i]);
                if (kind == CONSUMABLE_FOOD && firstFood < 0)
                {
                    firstFood = (int)i;
                }
                else if (kind == CONSUMABLE_DRINK && firstDrink < 0)
                {
                    firstDrink = (int)i;
                }
            }
            if (allNonEquip && firstUsable >= 0)
            {
                int preferred = NeedsMana(ctx.cls) ? firstDrink : firstFood;
                decision.chosen = preferred >= 0 ? preferred : firstUsable;
                decision.reason = hasCurrentSpec ? REASON_CURRENT : REASON_DEFAULT;
                decision.role = hasCurrentSpec ? currentRole : defaultRole;
            }
        }
        else if (usableCount == 0 && !items.empty())
        {
            // Every reward is unsuitable for this bot. Rather than blocking
            // the turn-in on a master reply, take the most valuable item:
            // higher item level, then higher sell price, then alphabetical.
            int best = 0;
            for (size_t i = 1; i < items.size(); ++i)
            {
                if (BetterFallbackValue(items[i], items[best]))
                {
                    best = (int)i;
                }
            }
            decision.chosen = best;
            decision.reason = REASON_VALUE;
        }

        return decision;
    }
}
}
