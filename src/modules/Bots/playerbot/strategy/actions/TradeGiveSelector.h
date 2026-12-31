#pragma once

// Pure "give to master" decision for playerbot trades.
// Works on plain data (no Player, no ObjectMgr, no database), mirroring
// QuestRewardSelector.h, so the real rules can be exercised by a standalone
// unit test over every item and profession combination.
// A profession skill whose value is 0 or 1 counts as not learned at all and is
// ignored by every rule (profession claims, use-rank gate, reagent ownership
// and recipes of that profession).

#include "ItemPrototype.h"
#include "SharedDefines.h"
#include "SpellAuraDefines.h"

#include <map>
#include <set>
#include <utility>
#include <vector>

namespace ai
{
namespace tradegive
{
    // Bit of a profession skill in the masks below, 0 for unrelated skills.
    inline uint32 ProfessionBit(uint32 skill)
    {
        switch (skill)
        {
            case SKILL_TAILORING:      return 1u << 0;
            case SKILL_LEATHERWORKING: return 1u << 1;
            case SKILL_ENGINEERING:    return 1u << 2;
            case SKILL_BLACKSMITHING:  return 1u << 3;
            case SKILL_ALCHEMY:        return 1u << 4;
            case SKILL_ENCHANTING:     return 1u << 5;
            case SKILL_FISHING:        return 1u << 6;
            case SKILL_FIRST_AID:      return 1u << 7;
            case SKILL_COOKING:        return 1u << 8;
            case SKILL_MINING:         return 1u << 9;
            case SKILL_HERBALISM:      return 1u << 10;
            case SKILL_SKINNING:       return 1u << 11;
            case SKILL_JEWELCRAFTING:  return 1u << 12;
            default:                   return 0;
        }
    }

    // Gathering professions only gather raw resources; what they refine (the
    // bars a miner smelts) is a material for the crafting professions.
    inline bool IsGatheringProfession(uint32 skill)
    {
        return skill == SKILL_MINING || skill == SKILL_HERBALISM ||
               skill == SKILL_SKINNING || skill == SKILL_FISHING;
    }

    inline uint32 GatheringProfessions()
    {
        return ProfessionBit(SKILL_MINING) | ProfessionBit(SKILL_HERBALISM) |
               ProfessionBit(SKILL_SKINNING) | ProfessionBit(SKILL_FISHING);
    }

    inline uint32 const* ProfessionSkills()
    {
        static uint32 const skills[] =
        {
            SKILL_TAILORING, SKILL_LEATHERWORKING, SKILL_ENGINEERING,
            SKILL_BLACKSMITHING, SKILL_ALCHEMY, SKILL_ENCHANTING, SKILL_FISHING,
            SKILL_FIRST_AID, SKILL_COOKING, SKILL_MINING, SKILL_HERBALISM,
            SKILL_SKINNING, SKILL_JEWELCRAFTING
        };
        return skills;
    }

    inline uint32 ProfessionSkillCount()
    {
        return 13;
    }

    // Profession that learns recipes of the given item subclass, or 0 when the
    // subclass is not a profession recipe (e.g. plain books).
    inline uint32 RecipeProfessionSkill(uint32 subClass)
    {
        switch (subClass)
        {
            case ITEM_SUBCLASS_LEATHERWORKING_PATTERN: return SKILL_LEATHERWORKING;
            case ITEM_SUBCLASS_TAILORING_PATTERN:     return SKILL_TAILORING;
            case ITEM_SUBCLASS_ENGINEERING_SCHEMATIC: return SKILL_ENGINEERING;
            case ITEM_SUBCLASS_BLACKSMITHING:         return SKILL_BLACKSMITHING;
            case ITEM_SUBCLASS_COOKING_RECIPE:        return SKILL_COOKING;
            case ITEM_SUBCLASS_ALCHEMY_RECIPE:        return SKILL_ALCHEMY;
            case ITEM_SUBCLASS_FIRST_AID_MANUAL:      return SKILL_FIRST_AID;
            case ITEM_SUBCLASS_ENCHANTING_FORMULA:    return SKILL_ENCHANTING;
            case ITEM_SUBCLASS_FISHING_MANUAL:        return SKILL_FISHING;
            case ITEM_SUBCLASS_JEWELCRAFTING_RECIPE:  return SKILL_JEWELCRAFTING;
            default:                                  return 0;
        }
    }

    // Profession tools the TBC spell data does not reference at all (the
    // jewelcrafting kit is a plain trade good mechanically). They stay only
    // with bots that learned the profession.
    inline uint32 UnreferencedToolBit(uint32 itemId)
    {
        switch (itemId)
        {
            case 20815: return ProfessionBit(SKILL_JEWELCRAFTING); // Jeweler's Kit
            default:    return 0;
        }
    }

    // Class practice items that carry no spell requirement in the item data
    // but are only useful to one class. Rogues pick Practice Lock (6712)
    // with their Lockpicking skill.
    inline bool IsClassPracticeItem(uint32 itemId, uint8 cls)
    {
        return itemId == 6712 && cls == CLASS_ROGUE;
    }

    // True when a Lock.dbc row offers a Lockpicking case (rogue lockboxes).
    // Mirrors Spell::CanOpenLock(): Type == LOCK_KEY_SKILL and the lock index
    // is LOCKTYPE_PICKLOCK.
    inline bool LockNeedsLockpicking(uint32 const* types, uint32 const* indexes)
    {
        for (uint32 j = 0; j < 8; ++j)
        {
            if (types[j] == LOCK_KEY_SKILL && indexes[j] == LOCKTYPE_PICKLOCK)
            {
                return true;
            }
        }
        return false;
    }

    // One non-empty effect of an on-use spell, flattened over all on-use spells
    // of the item.
    struct Effect
    {
        uint32 effect;
        uint32 aura;
        int32 miscValue;
    };

    // Plain copy of the ItemPrototype fields the rules read, plus the DBC
    // facts resolved from the item's spells.
    struct ItemInfo
    {
        uint32 itemId;
        uint32 itemClass;
        uint32 subClass;
        uint32 quality;
        uint32 flags;
        bool startQuest;

        uint32 requiredLevel;
        uint32 allowableClass;
        uint32 allowableRace;
        uint32 requiredSkill;
        uint32 requiredSkillRank;
        uint32 requiredSpell;
        uint32 totemCategory;

        bool onUse;                        // item has an on-use spell
        bool requiresLockpicking;          // lock opens with Lockpicking (Lock.dbc)
        uint32 recipeSkill;                // profession skill taught by recipe subclass (0 if none)
        uint32 recipeTaughtSpell;          // spell learned by using the recipe (0 if unknown)

        std::vector<Effect> useEffects;    // non-NONE effects of the on-use spells
    };

    // Per-bot state needed by the rules.
    struct BotInfo
    {
        uint8 cls;
        uint8 race;
        uint32 level;
        uint32 classMask;
        uint32 raceMask;
        std::map<uint32, uint32> skills;        // skill line -> value (> 0)
        std::set<uint32> knownSpells;
    };

    // DBC-derived lookup tables, built once by the caller (or by the test from
    // exported data).
    struct RuleTables
    {
        std::map<uint32, uint32> producedBy;          // item -> non-gathering profession bits that create it
        std::set<uint32> craftedItems;                // items created by any profession spell
        std::set<uint32> trainerSpells;               // profession spells learnable from trainers
        std::map<uint32, uint32> reagentProfessions;  // item -> profession bits of trainer-taught recipes consuming it
        std::map<uint32, uint32> spellProfessions;    // profession spell -> profession bits
        std::map<uint32, uint32> totemProfessions;    // required totem category -> profession bits
        std::map<uint32, std::pair<uint32, uint32> > totemCategories; // id -> (type, mask)
    };

    inline uint32 BotSkillValue(BotInfo const& bot, uint32 skill)
    {
        std::map<uint32, uint32>::const_iterator itr = bot.skills.find(skill);
        return itr != bot.skills.end() ? itr->second : 0;
    }

    inline bool BotKnowsSpell(BotInfo const& bot, uint32 spellId)
    {
        return bot.knownSpells.find(spellId) != bot.knownSpells.end();
    }

    // Professions whose items the bot keeps because it learned them. Only the
    // professions actually learned count; skill value 0 or 1 means the bot
    // does not really have the profession and is ignored by the trade rules.
    inline uint32 ClaimedProfessions(BotInfo const& bot)
    {
        uint32 mask = 0;
        uint32 const* skills = ProfessionSkills();
        for (uint32 i = 0; i < ProfessionSkillCount(); ++i)
        {
            if (BotSkillValue(bot, skills[i]) > 1)
            {
                mask |= ProfessionBit(skills[i]);
            }
        }
        return mask;
    }

    // Every use prerequisite of the item is met by the bot (class, race,
    // level, required skill and rank, required spell).
    inline bool MeetsRequirements(BotInfo const& bot, ItemInfo const& item)
    {
        if ((item.allowableClass & bot.classMask) == 0)
        {
            return false;
        }
        if ((item.allowableRace & bot.raceMask) == 0)
        {
            return false;
        }
        if (item.requiredLevel && bot.level < item.requiredLevel)
        {
            return false;
        }
        if (item.requiredSkill)
        {
            uint32 value = BotSkillValue(bot, item.requiredSkill);
            if (value <= 1 || value < item.requiredSkillRank)
            {
                return false;
            }
        }
        if (item.requiredSpell && !BotKnowsSpell(bot, item.requiredSpell))
        {
            return false;
        }
        return true;
    }

    // Same rule as core IsTotemCategoryCompatiableWith().
    inline bool TotemCompatible(uint32 itemCategory, uint32 requiredCategory,
                                RuleTables const& tables)
    {
        if (!requiredCategory)
        {
            return true;
        }
        if (!itemCategory)
        {
            return false;
        }
        std::map<uint32, std::pair<uint32, uint32> >::const_iterator item =
            tables.totemCategories.find(itemCategory);
        std::map<uint32, std::pair<uint32, uint32> >::const_iterator required =
            tables.totemCategories.find(requiredCategory);
        if (item == tables.totemCategories.end() || required == tables.totemCategories.end())
        {
            return false;
        }
        if (item->second.first != required->second.first)
        {
            return false;
        }
        return (item->second.second & required->second.second) == required->second.second;
    }

    inline bool NeedsProfessionTool(uint32 claimed, uint32 totemCategory, RuleTables const& tables)
    {
        if (!claimed || !totemCategory)
        {
            return false;
        }
        for (std::map<uint32, uint32>::const_iterator i = tables.totemProfessions.begin();
             i != tables.totemProfessions.end(); ++i)
        {
            if (!(i->second & claimed))
            {
                continue;
            }
            if (TotemCompatible(totemCategory, i->first, tables))
            {
                return true;
            }
        }
        return false;
    }

    // True when the class has the given power type and can therefore benefit
    // from effects that restore or buff it.
    inline bool ClassHasPower(uint8 cls, int32 power)
    {
        switch (power)
        {
            case POWER_MANA:   return cls != CLASS_WARRIOR && cls != CLASS_ROGUE;
            case POWER_RAGE:   return cls == CLASS_WARRIOR || cls == CLASS_DRUID;
            case POWER_ENERGY: return cls == CLASS_ROGUE || cls == CLASS_DRUID;
            default:           return true;
        }
    }

    inline bool ClassUsesStat(uint8 cls, uint32 stat)
    {
        switch (stat)
        {
            case STAT_STRENGTH:
                return cls == CLASS_WARRIOR || cls == CLASS_PALADIN || cls == CLASS_ROGUE ||
                       cls == CLASS_SHAMAN || cls == CLASS_DRUID;
            case STAT_AGILITY:
                return cls == CLASS_WARRIOR || cls == CLASS_PALADIN || cls == CLASS_HUNTER ||
                       cls == CLASS_ROGUE || cls == CLASS_SHAMAN || cls == CLASS_DRUID;
            case STAT_STAMINA:
                return true;
            case STAT_INTELLECT:
            case STAT_SPIRIT:
                return ClassHasPower(cls, POWER_MANA);
            default:
                return true;
        }
    }

    inline bool IsClassPower(int32 power)
    {
        return power == POWER_MANA || power == POWER_RAGE || power == POWER_ENERGY;
    }

    // True only when the effect is provably wasted on this class. Neutral,
    // unknown or universally useful effects return false so the item is kept.
    inline bool EffectIsWasted(Effect const& effect, uint8 cls, bool& evaluated)
    {
        switch (effect.effect)
        {
            case SPELL_EFFECT_APPLY_AURA:
                switch (effect.aura)
                {
                    case SPELL_AURA_MOD_STAT:
                    {
                        int32 stat = effect.miscValue;
                        if (stat < 0 || stat >= MAX_STATS)
                        {
                            return false;       // all stats -> useful to everyone
                        }
                        evaluated = true;
                        return !ClassUsesStat(cls, uint32(stat));
                    }
                    case SPELL_AURA_PERIODIC_ENERGIZE:
                    case SPELL_AURA_MOD_POWER_REGEN:
                    case SPELL_AURA_MOD_POWER_REGEN_PERCENT:
                    case SPELL_AURA_MOD_INCREASE_ENERGY:
                    {
                        int32 power = effect.miscValue;
                        if (!IsClassPower(power))
                        {
                            return false;       // health etc. -> useful to everyone
                        }
                        evaluated = true;
                        return !ClassHasPower(cls, power);
                    }
                    default:
                        return false;
                }
            case SPELL_EFFECT_ENERGIZE:
            {
                int32 power = effect.miscValue;
                if (!IsClassPower(power))
                {
                    return false;
                }
                evaluated = true;
                return !ClassHasPower(cls, power);
            }
            default:
                return false;
        }
    }

    // True when every effect of the consumed spells is a class-specific effect
    // this class cannot use (mana potion on a warrior, spirit scroll on a
    // rogue). General or unrecognised effects keep the item.
    inline bool ConsumableIsUseless(uint8 cls, std::vector<Effect> const& effects)
    {
        bool evaluated = false;
        for (std::vector<Effect>::const_iterator i = effects.begin(); i != effects.end(); ++i)
        {
            if (!EffectIsWasted(*i, cls, evaluated))
            {
                return false;
            }
        }
        return evaluated;
    }

    // Adds the items consumed as reagents by any trainer-taught recipe of the
    // professions the bot learned. The whole learned profession counts, not
    // only recipes the bot already knows: an alchemist keeps herbs before
    // learning the recipe that uses them. Reagents that only appear in
    // drop/quest recipes (never taught by a trainer) are not claimed.
    // Gathering professions never claim items that some profession spell
    // creates (bars), so a miner keeps ore but not bars.
    inline void CollectRecipeReagents(BotInfo const& bot, RuleTables const& tables,
                                      std::set<uint32>& reagents)
    {
        uint32 const claimed = ClaimedProfessions(bot);
        if (!claimed)
        {
            return;
        }
        for (std::map<uint32, uint32>::const_iterator itr = tables.reagentProfessions.begin();
             itr != tables.reagentProfessions.end(); ++itr)
        {
            if (itr->second & claimed)
            {
                reagents.insert(itr->first);
            }
        }
    }

    // True when this bot should hand the item to its master: the item is not
    // needed by its learned professions, cannot be used by it and is not a
    // reagent of one of its learned professions.
    inline bool ShouldGiveToMaster(BotInfo const& bot, ItemInfo const& item,
                                   RuleTables const& tables, std::set<uint32> const& reagents)
    {
        // Poor quality is vendor trash and would only flood the six trade slots.
        if (item.quality == ITEM_QUALITY_POOR)
        {
            return false;
        }

        // Never give away conjured items or quest starters.
        if (item.flags & ITEM_FLAG_CONJURED)
        {
            return false;
        }
        if (item.startQuest)
        {
            return false;
        }

        // Locked things a rogue can open with Lockpicking (lockboxes, locked
        // chests) stay with rogues; other classes hand them over.
        if (item.requiresLockpicking && bot.cls == CLASS_ROGUE)
        {
            return false;
        }

        switch (item.itemClass)
        {
            case ITEM_CLASS_TRADE_GOODS:
            case ITEM_CLASS_MISC:
            case ITEM_CLASS_REAGENT:
            {
                // Reagents for spells the bot knows (class reagents and its
                // own recipes) are needed - keep them.
                if (reagents.find(item.itemId) != reagents.end())
                {
                    return false;
                }

                // MISC on-use items (Hearthstone, lures, mounts, ...) are not
                // materials; keep them regardless of requirements.
                if (item.itemClass == ITEM_CLASS_MISC && item.onUse)
                {
                    return false;
                }

                // Class practice items (the rogue's Practice Lock) stay with
                // the class able to use them.
                if (IsClassPracticeItem(item.itemId, bot.cls))
                {
                    return false;
                }

                // A trade good the bot meets all requirements to use (bombs,
                // dynamite, engineering gadgets) is usable by this bot only;
                // hand nobody who lacks the profession can use it.
                if (item.itemClass == ITEM_CLASS_TRADE_GOODS && item.onUse &&
                    MeetsRequirements(bot, item))
                {
                    return false;
                }

                // Keep materials of any profession the bot learned (its known
                // recipes claim them above) and goods its own crafting
                // professions create.
                uint32 claimed = ClaimedProfessions(bot);
                uint32 itemProfessions = 0;

                std::map<uint32, uint32>::const_iterator produced = tables.producedBy.find(item.itemId);
                if (produced != tables.producedBy.end())
                {
                    itemProfessions |= produced->second;
                }

                // Jewelcrafting goods (wires, settings, gems and grinders) are
                // trade goods with no reagent use in the spell data.
                if (item.itemClass == ITEM_CLASS_TRADE_GOODS &&
                    item.subClass == ITEM_SUBCLASS_JEWELCRAFTING)
                {
                    itemProfessions |= ProfessionBit(SKILL_JEWELCRAFTING);
                }

                // Tools of the bot's own professions.
                if (NeedsProfessionTool(claimed, item.totemCategory, tables))
                {
                    return false;
                }
                itemProfessions |= UnreferencedToolBit(item.itemId);

                return (itemProfessions & claimed) == 0;
            }
            case ITEM_CLASS_RECIPE:
            {
                uint32 skill = item.recipeSkill;
                if (!skill)
                {
                    return false;
                }

                // Profession not learned (skill value 0 or 1): the recipe is of
                // no use to this bot.
                if (BotSkillValue(bot, skill) <= 1)
                {
                    return true;
                }

                if (!item.recipeTaughtSpell)
                {
                    return false;
                }

                // A duplicate of a recipe the bot already knows.
                return BotKnowsSpell(bot, item.recipeTaughtSpell);
            }
            case ITEM_CLASS_CONSUMABLE:
            {
                switch (item.subClass)
                {
                    case ITEM_SUBCLASS_POTION:
                    case ITEM_SUBCLASS_ELIXIR:
                    case ITEM_SUBCLASS_FLASK:
                    case ITEM_SUBCLASS_SCROLL:
                        break;
                    default:
                        return false;
                }

                // Class / race / level / skill / spell locked: the bot can
                // never use it.
                if (!MeetsRequirements(bot, item))
                {
                    return true;
                }

                if (item.useEffects.empty())
                {
                    return false;
                }

                return ConsumableIsUseless(bot.cls, item.useEffects);
            }
            default:
                return false;
        }
    }
}
}




