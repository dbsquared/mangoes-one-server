#include "../botpch.h"
#include "playerbot.h"
#include "GearEvaluator.h"

#include "DBCStores.h"
#include "DBCEnums.h"
#include "ItemPrototype.h"
#include "SpellMgr.h"
#include "UpdateFields.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <algorithm>

using namespace ai;
using namespace std;

namespace
{
    // Composite score threshold in points; below it the pieces count as tied and item level decides.
    float const GEAR_SCORE_TIE = 0.25f;

    float Clamp(float v, float lo, float hi)
    {
        return v < lo ? lo : (v > hi ? hi : v);
    }

    // Armour mitigation, same curve as Unit::CalcArmorReducedDamage (UnitDamage.cpp:80)
    float ArmorReduction(float armor, uint32 level)
    {
        if (armor <= 0.0f)
        {
            return 0.0f;
        }

        float levelModifier = float(level);
        if (levelModifier > 59)
        {
            levelModifier = levelModifier + (4.5f * (levelModifier - 59));
        }

        float tmp = 0.1f * armor / (8.5f * levelModifier + 40.0f);
        tmp = tmp / (1.0f + tmp);
        return Clamp(tmp, 0.0f, 0.75f);
    }

    bool IsWeaponInventoryType(uint32 type)
    {
        switch (type)
        {
            case INVTYPE_WEAPON:
            case INVTYPE_WEAPONMAINHAND:
            case INVTYPE_WEAPONOFFHAND:
            case INVTYPE_2HWEAPON:
            case INVTYPE_RANGED:
            case INVTYPE_RANGEDRIGHT:
            case INVTYPE_THROWN:
            case INVTYPE_RELIC:
                return true;
        }
        return false;
    }

    struct GearWeights
    {
        float melee;
        float ranged;
        float spell;
        float heal;
        float ehp;
        float mana;
    };

    // Role weights: every metric is a relative change in percent; weights add up to about 1
    GearWeights WeightsForRole(int role)
    {
        switch (role)
        {
            case 1:  return { 0.70f, 0.00f, 0.10f, 0.00f, 1.00f, 0.10f };  // tank
            case 2:  return { 0.05f, 1.00f, 0.00f, 0.00f, 0.20f, 0.15f };  // ranged physical
            case 3:  return { 0.00f, 0.00f, 1.00f, 0.10f, 0.12f, 0.25f };  // caster dps
            case 4:  return { 0.00f, 0.00f, 0.30f, 1.00f, 0.20f, 0.45f };  // healer
            default: return { 1.00f, 0.00f, 0.00f, 0.00f, 0.25f, 0.00f };  // melee dps
        }
    }

    enum GearRole
    {
        GEAR_ROLE_MELEE = 0,
        GEAR_ROLE_TANK = 1,
        GEAR_ROLE_RANGED = 2,
        GEAR_ROLE_CASTER = 3,
        GEAR_ROLE_HEALER = 4
    };

    // Extra agility-to-dodge factor, copied from Player::GetDodgeFromAgility (PlayerStats.cpp:234)
    float CritToDodge(uint8 cls)
    {
        static float const table[MAX_CLASSES] =
        {
            1.1f, 1.0f, 1.6f, 2.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 1.7f
        };
        return (cls >= 1 && cls <= MAX_CLASSES) ? table[cls - 1] : 1.0f;
    }

    string Number(float v)
    {
        char buf[32];
        if (fabs(v - floor(v + 0.5f)) < 0.05f)
        {
            snprintf(buf, sizeof(buf), "%d", int(floor(v + 0.5f)));
        }
        else
        {
            snprintf(buf, sizeof(buf), "%.1f", v);
        }
        return string(buf);
    }

    string Signed(float v)
    {
        return (v > 0 ? "+" : "") + Number(v);
    }

    string Percent(float v)
    {
        char buf[32];
        snprintf(buf, sizeof(buf), "%+.1f%%", v);
        return string(buf);
    }
}

GearStats::GearStats()
{
    item = NULL;
    proto = NULL;
    itemId = 0;
    quality = 0;
    itemLevel = 0;

    str = agi = sta = intel = spirit = 0.0f;
    health = mana = 0.0f;
    armor = blockValue = 0.0f;
    attackPower = rangedAttackPower = 0.0f;
    spellPower = healingPower = mp5 = 0.0f;
    hitRating = critRating = hasteRating = expertiseRating = 0.0f;
    defenseRating = dodgeRating = parryRating = blockRating = resilience = 0.0f;
    critPct = hitPct = spellCritPct = 0.0f;
    weaponMin = weaponMax = weaponSpeed = 0.0f;
    bonusWeaponDamage = 0.0f;
    weaponDps = 0.0f;
    isWeapon = isTwoHand = isShield = isOffhandOnly = false;
}

void GearStats::AddStat(uint32 itemMod, float value)
{
    switch (itemMod)
    {
        case ITEM_MOD_MANA:                     mana += value; break;
        case ITEM_MOD_HEALTH:                   health += value; break;
        case ITEM_MOD_AGILITY:                  agi += value; break;
        case ITEM_MOD_STRENGTH:                 str += value; break;
        case ITEM_MOD_INTELLECT:                intel += value; break;
        case ITEM_MOD_SPIRIT:                   spirit += value; break;
        case ITEM_MOD_STAMINA:                  sta += value; break;
        case ITEM_MOD_DEFENSE_SKILL_RATING:     defenseRating += value; break;
        case ITEM_MOD_DODGE_RATING:             dodgeRating += value; break;
        case ITEM_MOD_PARRY_RATING:             parryRating += value; break;
        case ITEM_MOD_BLOCK_RATING:             blockRating += value; break;
        case ITEM_MOD_HIT_MELEE_RATING:
        case ITEM_MOD_HIT_RANGED_RATING:
        case ITEM_MOD_HIT_SPELL_RATING:
        case ITEM_MOD_HIT_RATING:               hitRating += value; break;
        case ITEM_MOD_CRIT_MELEE_RATING:
        case ITEM_MOD_CRIT_RANGED_RATING:
        case ITEM_MOD_CRIT_SPELL_RATING:
        case ITEM_MOD_CRIT_RATING:              critRating += value; break;
        case ITEM_MOD_HIT_TAKEN_MELEE_RATING:
        case ITEM_MOD_HIT_TAKEN_RANGED_RATING:
        case ITEM_MOD_HIT_TAKEN_SPELL_RATING:
        case ITEM_MOD_HIT_TAKEN_RATING:         break;
        case ITEM_MOD_CRIT_TAKEN_MELEE_RATING:
        case ITEM_MOD_CRIT_TAKEN_RANGED_RATING:
        case ITEM_MOD_CRIT_TAKEN_SPELL_RATING:
        case ITEM_MOD_CRIT_TAKEN_RATING:
        case ITEM_MOD_RESILIENCE_RATING:        resilience += value; break;
        case ITEM_MOD_HASTE_MELEE_RATING:
        case ITEM_MOD_HASTE_RANGED_RATING:
        case ITEM_MOD_HASTE_SPELL_RATING:
        case ITEM_MOD_HASTE_RATING:             hasteRating += value; break;
        case ITEM_MOD_EXPERTISE_RATING:         expertiseRating += value; break;
    }
}

void GearStats::Accumulate(GearStats const& o, float sign)
{
    str += o.str * sign;            agi += o.agi * sign;
    sta += o.sta * sign;            intel += o.intel * sign;
    spirit += o.spirit * sign;
    health += o.health * sign;      mana += o.mana * sign;
    armor += o.armor * sign;        blockValue += o.blockValue * sign;
    attackPower += o.attackPower * sign;
    rangedAttackPower += o.rangedAttackPower * sign;
    spellPower += o.spellPower * sign;
    healingPower += o.healingPower * sign;
    mp5 += o.mp5 * sign;
    hitRating += o.hitRating * sign;
    critRating += o.critRating * sign;
    hasteRating += o.hasteRating * sign;
    expertiseRating += o.expertiseRating * sign;
    defenseRating += o.defenseRating * sign;
    dodgeRating += o.dodgeRating * sign;
    parryRating += o.parryRating * sign;
    blockRating += o.blockRating * sign;
    resilience += o.resilience * sign;
    critPct += o.critPct * sign;
    hitPct += o.hitPct * sign;
    spellCritPct += o.spellCritPct * sign;
    bonusWeaponDamage += o.bonusWeaponDamage * sign;
    weaponDps += o.weaponDps * sign;
}

GearMetrics::GearMetrics()
{
    meleeDps = rangedDps = spellPower = healingPower = effectiveHp = manaPool = 0.0f;
}

GearSwap::GearSwap()
{
    slot = 0;
    from = NULL;
    to = NULL;
    autoSwap = false;
    gain = 0.0f;
}

GearEvaluator::GearEvaluator(PlayerbotAI* ai) : ai(ai), bot(ai->GetBot())
{
    baseHp = baseMana = baseArmor = 0.0f;
    baseAp = baseRap = baseSpellPower = baseHealing = baseMp5 = 0.0f;
    baseCrit = baseSpellCrit = baseHit = baseHaste = 0.0f;
    baseDodge = baseParry = baseBlock = 0.0f;
    critPerAgi = dodgePerAgi = spellCritPerInt = 0.0f;
}

char const* GearEvaluator::SlotName(uint8 slot)
{
    switch (slot)
    {
        case EQUIPMENT_SLOT_HEAD:      return "Head";
        case EQUIPMENT_SLOT_NECK:      return "Neck";
        case EQUIPMENT_SLOT_SHOULDERS: return "Shoulders";
        case EQUIPMENT_SLOT_BACK:      return "Back";
        case EQUIPMENT_SLOT_CHEST:     return "Chest";
        case EQUIPMENT_SLOT_WAIST:     return "Waist";
        case EQUIPMENT_SLOT_LEGS:      return "Legs";
        case EQUIPMENT_SLOT_FEET:      return "Feet";
        case EQUIPMENT_SLOT_WRISTS:    return "Wrists";
        case EQUIPMENT_SLOT_HANDS:     return "Hands";
        case EQUIPMENT_SLOT_FINGER1:   return "Ring 1";
        case EQUIPMENT_SLOT_FINGER2:   return "Ring 2";
        case EQUIPMENT_SLOT_TRINKET1:  return "Trinket 1";
        case EQUIPMENT_SLOT_TRINKET2:  return "Trinket 2";
        case EQUIPMENT_SLOT_MAINHAND:  return "Main Hand";
        case EQUIPMENT_SLOT_OFFHAND:   return "Off Hand";
        case EQUIPMENT_SLOT_RANGED:    return "Ranged";
    }
    return "Gear";
}

void GearEvaluator::CollectItemSpells(Item* item, uint32 spellId, int32 amountOverride, GearStats& out) const
{
    SpellEntry const* spell = sSpellStore.LookupEntry(spellId);
    if (!spell)
    {
        return;
    }

    for (uint32 e = 0; e < MAX_EFFECT_INDEX; ++e)
    {
        if (spell->Effect[e] != SPELL_EFFECT_APPLY_AURA)
        {
            continue;
        }

        float amount = amountOverride > 0 ? float(amountOverride) : float(spell->CalculateSimpleValue(SpellEffectIndex(e)));
        if (amount == 0.0f)
        {
            continue;
        }

        switch (spell->EffectAura[e])
        {
            case SPELL_AURA_MOD_STAT:
                switch (spell->EffectMiscValue[e])
                {
                    case STAT_STRENGTH:  out.str += amount; break;
                    case STAT_AGILITY:   out.agi += amount; break;
                    case STAT_STAMINA:   out.sta += amount; break;
                    case STAT_INTELLECT: out.intel += amount; break;
                    case STAT_SPIRIT:    out.spirit += amount; break;
                }
                break;
            case SPELL_AURA_MOD_TOTAL_STAT_PERCENTAGE:
                // percentage stat mods are negligible for a comparison, skip them
                break;
            case SPELL_AURA_MOD_ATTACK_POWER:        out.attackPower += amount; break;
            case SPELL_AURA_MOD_RANGED_ATTACK_POWER: out.rangedAttackPower += amount; break;
            case SPELL_AURA_MOD_DAMAGE_DONE:
                if (spell->EffectMiscValue[e] & SPELL_SCHOOL_MASK_MAGIC)
                {
                    out.spellPower += amount;
                }
                else if (spell->EffectMiscValue[e] & SPELL_SCHOOL_MASK_NORMAL)
                {
                    out.bonusWeaponDamage += amount;
                }
                break;
            case SPELL_AURA_MOD_HEALING:
            case SPELL_AURA_MOD_HEALING_DONE:        out.healingPower += amount; break;
            case SPELL_AURA_MOD_POWER_REGEN:         out.mp5 += amount; break;
            case SPELL_AURA_MOD_CRIT_PERCENT:        out.critPct += amount; break;
            case SPELL_AURA_MOD_HIT_CHANCE:          out.hitPct += amount; break;
            case SPELL_AURA_MOD_SPELL_CRIT_CHANCE:   out.spellCritPct += amount; break;
            case SPELL_AURA_MOD_INCREASE_HEALTH:     out.health += amount; break;
            default:
                break;
        }
    }
}

void GearEvaluator::CollectEnchant(Item* item, uint32 enchantId, GearStats& out) const
{
    SpellItemEnchantmentEntry const* enchant = sSpellItemEnchantmentStore.LookupEntry(enchantId);
    if (!enchant)
    {
        return;
    }

    int32 randomPropId = item->GetItemRandomPropertyId();

    for (uint32 e = 0; e < 3; ++e)
    {
        uint32 type = enchant->Effect[e];
        float amount = float(enchant->EffectPointsMin[e]);
        uint32 arg = enchant->EffectArg[e];

        // Random suffix: amount = AllocationPct * suffixFactor / 10000
        // same scaling as Player::ApplyEnchantment (PlayerItemEnchant.cpp:344)
        if (amount == 0.0f && randomPropId != 0)
        {
            ItemRandomSuffixEntry const* suffix = sItemRandomSuffixStore.LookupEntry(abs(randomPropId));
            if (suffix)
            {
                for (uint32 k = 0; k < 3; ++k)
                {
                    if (suffix->Enchantment[k] == enchantId)
                    {
                        amount = float(suffix->AllocationPct[k] * item->GetItemSuffixFactor() / 10000);
                        break;
                    }
                }
            }
        }

        if (amount == 0.0f && type != ITEM_ENCHANTMENT_TYPE_EQUIP_SPELL)
        {
            continue;
        }

        switch (type)
        {
            case ITEM_ENCHANTMENT_TYPE_STAT:
                out.AddStat(arg, amount);
                break;
            case ITEM_ENCHANTMENT_TYPE_DAMAGE:
                out.bonusWeaponDamage += amount;
                break;
            case ITEM_ENCHANTMENT_TYPE_EQUIP_SPELL:
                if (arg)
                {
                    CollectItemSpells(item, arg, int32(amount), out);
                }
                break;
            default:
                break;
        }
    }
}

GearStats GearEvaluator::Collect(Item* item)
{
    GearStats s;
    if (!item)
    {
        return s;
    }

    ItemPrototype const* proto = item->GetProto();
    if (!proto)
    {
        return s;
    }

    s.item = item;
    s.proto = proto;
    s.itemId = proto->ItemId;
    s.quality = proto->Quality;
    s.itemLevel = proto->ItemLevel;

    for (uint32 i = 0; i < MAX_ITEM_PROTO_STATS; ++i)
    {
        if (proto->ItemStat[i].ItemStatValue == 0)
        {
            continue;
        }

        s.AddStat(proto->ItemStat[i].ItemStatType, float(proto->ItemStat[i].ItemStatValue));
    }

    s.armor = float(proto->Armor);
    if (proto->ArmorDamageModifier > 0.0f)
    {
        s.armor += proto->ArmorDamageModifier;
    }
    s.blockValue = float(proto->Block);

    s.isWeapon = (proto->Class == ITEM_CLASS_WEAPON && IsWeaponInventoryType(proto->InventoryType));
    s.isTwoHand = (proto->InventoryType == INVTYPE_2HWEAPON);
    s.isShield = (proto->InventoryType == INVTYPE_SHIELD);
    s.isOffhandOnly = (proto->InventoryType == INVTYPE_WEAPONOFFHAND || proto->InventoryType == INVTYPE_HOLDABLE);

    if (s.isWeapon && proto->Delay > 0)
    {
        s.weaponMin = proto->Damage[0].DamageMin;
        s.weaponMax = proto->Damage[0].DamageMax;
        s.weaponSpeed = proto->Delay / 1000.0f;
        s.weaponDps = (s.weaponMin + s.weaponMax) / 2.0f * 1000.0f / s.weaponSpeed;
    }

    // The item's own equip spells (attack power, spell power, healing, mp5...)
    for (uint32 i = 0; i < MAX_ITEM_PROTO_SPELLS; ++i)
    {
        if (!proto->Spells[i].SpellId || proto->Spells[i].SpellTrigger != ITEM_SPELLTRIGGER_ON_EQUIP)
        {
            continue;
        }

        CollectItemSpells(item, proto->Spells[i].SpellId, 0, s);
    }

    // Enchants, gems and random prefixes/suffixes
    for (uint32 slot = 0; slot < MAX_ENCHANTMENT_SLOT; ++slot)
    {
        uint32 enchantId = item->GetEnchantmentId(EnchantmentSlot(slot));
        if (!enchantId)
        {
            continue;
        }

        CollectEnchant(item, enchantId, s);
    }

    return s;
}

GearStats const& GearEvaluator::Stats(Item* item)
{
    static GearStats empty;
    if (!item)
    {
        return empty;
    }

    std::map<Item*, GearStats>::iterator i = cache.find(item);
    if (i != cache.end())
    {
        return i->second;
    }

    cache[item] = Collect(item);
    return cache[item];
}

void GearEvaluator::SnapshotLive()
{
    uint32 level = bot->getLevel();
    if (level > GT_MAX_LEVEL)
    {
        level = GT_MAX_LEVEL;
    }

    baseHp = float(bot->GetMaxHealth());
    baseMana = float(bot->GetMaxPower(POWER_MANA));
    baseArmor = float(bot->GetArmor());
    baseAp = bot->GetTotalAttackPowerValue(BASE_ATTACK);
    baseRap = bot->GetTotalAttackPowerValue(RANGED_ATTACK);
    baseSpellPower = float(bot->SpellBaseDamageBonusDone(SpellSchoolMask(SPELL_SCHOOL_MASK_MAGIC)));
    baseHealing = float(bot->SpellBaseHealingBonusDone(SpellSchoolMask(SPELL_SCHOOL_MASK_ALL)));
    baseMp5 = bot->GetFloatValue(PLAYER_FIELD_MOD_MANA_REGEN);

    baseCrit = bot->GetFloatValue(PLAYER_CRIT_PERCENTAGE);
    baseSpellCrit = bot->GetFloatValue(PLAYER_SPELL_CRIT_PERCENTAGE1);
    baseDodge = bot->GetFloatValue(PLAYER_DODGE_PERCENTAGE);
    baseParry = bot->GetFloatValue(PLAYER_PARRY_PERCENTAGE);
    baseBlock = bot->GetFloatValue(PLAYER_BLOCK_PERCENTAGE);
    baseHit = float(bot->GetUInt32Value(PLAYER_FIELD_COMBAT_RATING_1 + CR_HIT_MELEE)) *
        bot->GetRatingMultiplier(CR_HIT_MELEE);
    baseHaste = 0.0f;

    // Agility and intellect conversion factors from the GT tables (PlayerStats.cpp:211 / 288)
    uint8 cls = bot->getClass();
    GtChanceToMeleeCritEntry const* meleeCrit = sGtChanceToMeleeCritStore.LookupEntry((cls - 1) * GT_MAX_LEVEL + level - 1);
    critPerAgi = meleeCrit ? meleeCrit->Data * 100.0f : 0.0f;
    dodgePerAgi = meleeCrit ? meleeCrit->Data * 100.0f * CritToDodge(cls) : 0.0f;

    GtChanceToSpellCritEntry const* spellCrit = sGtChanceToSpellCritStore.LookupEntry((cls - 1) * GT_MAX_LEVEL + level - 1);
    spellCritPerInt = spellCrit ? spellCrit->Data * 100.0f : 0.0f;
}

GearStats GearEvaluator::SumStats(std::map<uint8, Item*> const& loadout)
{
    GearStats total;

    bool twoHand = false;
    std::map<uint8, Item*>::const_iterator mh = loadout.find(EQUIPMENT_SLOT_MAINHAND);
    if (mh != loadout.end() && mh->second && mh->second->GetProto() &&
        mh->second->GetProto()->InventoryType == INVTYPE_2HWEAPON)
    {
        twoHand = true;
    }

    for (std::map<uint8, Item*>::const_iterator i = loadout.begin(); i != loadout.end(); ++i)
    {
        if (!i->second)
        {
            continue;
        }

        // a two-hander in the main hand always means an empty off hand
        if (twoHand && i->first == EQUIPMENT_SLOT_OFFHAND)
        {
            continue;
        }

        total.Accumulate(Stats(i->second), 1.0f);
    }

    return total;
}

GearMetrics GearEvaluator::BuildMetrics(std::map<uint8, Item*> const& loadout)
{
    GearStats total = SumStats(loadout);
    GearStats d;
    d.Accumulate(total, 1.0f);
    d.Accumulate(liveGear, -1.0f);

    GearMetrics m;

    // Attack power coefficients matching Player::UpdateAttackPowerAndDamage (StatSystem.cpp:287)
    float strToAp = 0.0f, agiToAp = 0.0f, agiToRap = 0.0f, strToRap = 0.0f;
    switch (bot->getClass())
    {
        case CLASS_WARRIOR:   strToAp = 2.0f;                     agiToRap = 1.0f; break;
        case CLASS_PALADIN:   strToAp = 2.0f;                                      break;
        case CLASS_ROGUE:     strToAp = 1.0f; agiToAp = 1.0f;     agiToRap = 1.0f; break;
        case CLASS_HUNTER:    strToAp = 1.0f; agiToAp = 1.0f;     agiToRap = 1.0f; break;
        case CLASS_SHAMAN:    strToAp = 2.0f;                     agiToRap = 1.0f; break;
        case CLASS_DRUID:     strToAp = 2.0f; agiToAp = 1.0f;     agiToRap = 1.0f; break;
        default:              strToAp = 1.0f;                                      break;
    }

    float ap = baseAp + d.attackPower + d.str * strToAp + d.agi * agiToAp;
    float rap = baseRap + d.rangedAttackPower + d.agi * agiToRap + d.str * strToRap;
    ap = max(ap, 0.0f);
    rap = max(rap, 0.0f);

    float hp = max(10.0f, baseHp + d.sta * 10.0f + d.health);       // 10 health per stamina; the first 20 points are 1:1 and ignored here
    float mana = baseMana + d.intel * 15.0f + d.mana;
    float armor = max(0.0f, baseArmor + d.armor + d.agi * 2.0f);    // 2 armour per agility

    float spellPower = max(0.0f, baseSpellPower + d.spellPower);
    float healing = max(0.0f, baseHealing + d.healingPower);

    float crit = baseCrit + d.agi * critPerAgi + d.critRating * bot->GetRatingMultiplier(CR_CRIT_MELEE) + d.critPct;
    float spellCrit = baseSpellCrit + d.intel * spellCritPerInt +
        d.critRating * bot->GetRatingMultiplier(CR_CRIT_SPELL) + d.spellCritPct;
    float hit = baseHit + d.hitRating * bot->GetRatingMultiplier(CR_HIT_MELEE) + d.hitPct;
    float haste = baseHaste + d.hasteRating * bot->GetRatingMultiplier(CR_HASTE_MELEE);

    float dodge = baseDodge + d.agi * dodgePerAgi + d.dodgeRating * bot->GetRatingMultiplier(CR_DODGE) +
        d.defenseRating * bot->GetRatingMultiplier(CR_DEFENSE_SKILL) * 0.04f;
    float parry = baseParry + d.parryRating * bot->GetRatingMultiplier(CR_PARRY) +
        d.defenseRating * bot->GetRatingMultiplier(CR_DEFENSE_SKILL) * 0.04f;
    float block = baseBlock + d.blockRating * bot->GetRatingMultiplier(CR_BLOCK) +
        d.defenseRating * bot->GetRatingMultiplier(CR_DEFENSE_SKILL) * 0.04f;

    float critFactor = 1.0f + max(0.0f, crit) / 100.0f * 0.5f;
    float hitFactor = 1.0f + Clamp(hit, 0.0f, 8.0f) / 100.0f;
    float hasteFactor = 1.0f + Clamp(haste, 0.0f, 20.0f) / 100.0f;
    float spellCritFactor = 1.0f + max(0.0f, spellCrit) / 100.0f * 0.5f;

    // White-hit dps from weapon damage (Player::CalculateMinMaxDamage, StatSystem.cpp:439)
    float mhDps = 0.0f;
    float ohDps = 0.0f;

    std::map<uint8, Item*>::const_iterator mh = loadout.find(EQUIPMENT_SLOT_MAINHAND);
    std::map<uint8, Item*>::const_iterator oh = loadout.find(EQUIPMENT_SLOT_OFFHAND);
    bool twoHand = (mh != loadout.end() && mh->second && mh->second->GetProto() &&
        mh->second->GetProto()->InventoryType == INVTYPE_2HWEAPON);

    if (mh != loadout.end() && mh->second && mh->second->GetProto() && mh->second->GetProto()->Delay > 0)
    {
        GearStats const& w = Stats(mh->second);
        float speed = w.weaponSpeed;
        float avg = (w.weaponMin + w.weaponMax) / 2.0f + w.bonusWeaponDamage + ap / 14.0f * speed;
        mhDps = avg * 1000.0f / speed;
    }

    if (!twoHand && oh != loadout.end() && oh->second && oh->second->GetProto() &&
        oh->second->GetProto()->Delay > 0 && !oh->second->GetProto()->Block && bot->CanDualWield())
    {
        GearStats const& w = Stats(oh->second);
        float speed = w.weaponSpeed;
        float avg = (w.weaponMin + w.weaponMax) / 2.0f + w.bonusWeaponDamage + ap / 14.0f * speed;
        ohDps = 0.5f * avg * 1000.0f / speed * 0.81f;       // the off hand deals 50% damage and takes the dual-wield hit penalty
    }

    m.meleeDps = (mhDps + ohDps) * critFactor * hitFactor * hasteFactor;

    std::map<uint8, Item*>::const_iterator rng = loadout.find(EQUIPMENT_SLOT_RANGED);
    if (rng != loadout.end() && rng->second && rng->second->GetProto() && rng->second->GetProto()->Delay > 0)
    {
        GearStats const& w = Stats(rng->second);
        float speed = w.weaponSpeed;
        float avg = (w.weaponMin + w.weaponMax) / 2.0f + w.bonusWeaponDamage + rap / 14.0f * speed;
        m.rangedDps = avg * 1000.0f / speed * critFactor * hitFactor * hasteFactor;
    }

    // Casters: spell power as the effective output proxy (no rotation, comparison only)
    m.spellPower = spellPower * spellCritFactor * (1.0f + Clamp(hit, 0.0f, 17.0f) / 100.0f);
    m.healingPower = healing * spellCritFactor;

    float dr = ArmorReduction(armor, bot->getLevel());
    float avoidance = Clamp((max(0.0f, dodge) + max(0.0f, parry) + max(0.0f, block) * 0.5f) / 100.0f, 0.0f, 0.6f);
    m.effectiveHp = hp / max(0.05f, 1.0f - dr) / max(0.4f, 1.0f - avoidance);

    m.manaPool = mana + max(0.0f, baseMp5 + d.mp5) * 20.0f;

    return m;
}

float GearEvaluator::Relative(float from, float to, float floor) const
{
    float base = max(from, floor);
    return (to - from) / base * 100.0f;
}

float GearEvaluator::WeightedGain(GearMetrics const& from, GearMetrics const& to) const
{
    GearWeights w = WeightsForRole(Role());

    float gain = 0.0f;
    gain += w.melee    * Relative(from.meleeDps,     to.meleeDps,     40.0f);
    gain += w.ranged   * Relative(from.rangedDps,    to.rangedDps,    40.0f);
    gain += w.spell    * Relative(from.spellPower,   to.spellPower,   200.0f);
    gain += w.heal     * Relative(from.healingPower, to.healingPower, 200.0f);
    gain += w.ehp      * Relative(from.effectiveHp,  to.effectiveHp,  2000.0f);
    gain += w.mana     * Relative(from.manaPool,     to.manaPool,     2000.0f);

    return gain;
}

int GearEvaluator::MainTalentTab() const
{
    uint32 points[3] = { 0, 0, 0 };
    uint32 classMask = bot->getClassMask();

    for (uint32 i = 0; i < sTalentStore.GetNumRows(); ++i)
    {
        TalentEntry const* talent = sTalentStore.LookupEntry(i);
        if (!talent)
        {
            continue;
        }

        TalentTabEntry const* tab = sTalentTabStore.LookupEntry(talent->TalentTab);
        if (!tab || !(tab->ClassMask & classMask) || tab->OrderIndex >= 3)
        {
            continue;
        }

        for (uint32 rank = 0; rank < MAX_TALENT_RANK; ++rank)
        {
            if (!talent->SpellRank[rank])
            {
                break;
            }

            if (bot->HasSpell(talent->SpellRank[rank]))
            {
                points[tab->OrderIndex] = std::max(points[tab->OrderIndex], rank + 1);
            }
        }
    }

    int best = 0;
    for (int i = 1; i < 3; ++i)
    {
        if (points[i] > points[best])
        {
            best = i;
        }
    }

    return best;
}

int GearEvaluator::Role() const
{
    uint8 cls = bot->getClass();

    if (ai->IsHeal(bot))
    {
        return GEAR_ROLE_HEALER;
    }

    if (ai->IsTank(bot))
    {
        return GEAR_ROLE_TANK;
    }

    if (ai->IsRanged(bot))
    {
        return GEAR_ROLE_RANGED;
    }

    int tab = MainTalentTab();

    switch (cls)
    {
        case CLASS_WARRIOR:
            return tab == 2 ? GEAR_ROLE_TANK : GEAR_ROLE_MELEE;
        case CLASS_PALADIN:
            if (tab == 0) return GEAR_ROLE_HEALER;
            if (tab == 1) return GEAR_ROLE_TANK;
            return GEAR_ROLE_MELEE;
        case CLASS_DRUID:
            if (tab == 0) return GEAR_ROLE_CASTER;
            if (tab == 1) return GEAR_ROLE_MELEE;
            return GEAR_ROLE_HEALER;
        case CLASS_SHAMAN:
            if (tab == 0) return GEAR_ROLE_CASTER;
            if (tab == 1) return GEAR_ROLE_MELEE;
            return GEAR_ROLE_HEALER;
        case CLASS_PRIEST:
            return tab == 2 ? GEAR_ROLE_CASTER : GEAR_ROLE_HEALER;
        case CLASS_MAGE:
        case CLASS_WARLOCK:
            return GEAR_ROLE_CASTER;
        case CLASS_HUNTER:
            return GEAR_ROLE_RANGED;
        case CLASS_ROGUE:
            return GEAR_ROLE_MELEE;
    }

    return GEAR_ROLE_MELEE;
}

bool GearEvaluator::HasProficiency(ItemPrototype const* proto) const
{
    if (proto->Class == ITEM_CLASS_ARMOR)
    {
        uint32 mask = bot->GetArmorProficiency();
        // a zero mask means no armour proficiency was learned (bad data), so do not filter
        if (mask == 0)
        {
            return true;
        }

        // a higher armour proficiency may wear lower tiers (plate wearers can use mail/leather/cloth)
        uint32 plate = 1u << ITEM_SUBCLASS_ARMOR_PLATE;
        uint32 mail = 1u << ITEM_SUBCLASS_ARMOR_MAIL;
        uint32 leather = 1u << ITEM_SUBCLASS_ARMOR_LEATHER;

        if (mask & (1u << proto->SubClass))
        {
            return true;
        }

        switch (proto->SubClass)
        {
            case ITEM_SUBCLASS_ARMOR_CLOTH:   return true;
            case ITEM_SUBCLASS_ARMOR_LEATHER: return (mask & (leather | mail | plate)) != 0;
            case ITEM_SUBCLASS_ARMOR_MAIL:    return (mask & (mail | plate)) != 0;
            case ITEM_SUBCLASS_ARMOR_PLATE:   return (mask & plate) != 0;
        }

        return false;
    }

    if (proto->Class == ITEM_CLASS_WEAPON)
    {
        uint32 mask = bot->GetWeaponProficiency();
        return mask == 0 || (mask & (1u << proto->SubClass)) != 0;
    }

    return true;
}

std::vector<uint8> GearEvaluator::SlotsFor(ItemPrototype const* proto) const
{
    std::vector<uint8> slots;

    switch (proto->InventoryType)
    {
        case INVTYPE_HEAD:      slots.push_back(EQUIPMENT_SLOT_HEAD); break;
        case INVTYPE_NECK:      slots.push_back(EQUIPMENT_SLOT_NECK); break;
        case INVTYPE_SHOULDERS: slots.push_back(EQUIPMENT_SLOT_SHOULDERS); break;
        case INVTYPE_CLOAK:     slots.push_back(EQUIPMENT_SLOT_BACK); break;
        case INVTYPE_CHEST:
        case INVTYPE_ROBE:      slots.push_back(EQUIPMENT_SLOT_CHEST); break;
        case INVTYPE_WAIST:     slots.push_back(EQUIPMENT_SLOT_WAIST); break;
        case INVTYPE_LEGS:      slots.push_back(EQUIPMENT_SLOT_LEGS); break;
        case INVTYPE_FEET:      slots.push_back(EQUIPMENT_SLOT_FEET); break;
        case INVTYPE_WRISTS:    slots.push_back(EQUIPMENT_SLOT_WRISTS); break;
        case INVTYPE_HANDS:     slots.push_back(EQUIPMENT_SLOT_HANDS); break;
        case INVTYPE_FINGER:
            slots.push_back(EQUIPMENT_SLOT_FINGER1);
            slots.push_back(EQUIPMENT_SLOT_FINGER2);
            break;
        case INVTYPE_TRINKET:
            slots.push_back(EQUIPMENT_SLOT_TRINKET1);
            slots.push_back(EQUIPMENT_SLOT_TRINKET2);
            break;
        case INVTYPE_WEAPON:
            slots.push_back(EQUIPMENT_SLOT_MAINHAND);
            if (bot->CanDualWield())
            {
                slots.push_back(EQUIPMENT_SLOT_OFFHAND);
            }
            break;
        case INVTYPE_WEAPONMAINHAND:
        case INVTYPE_2HWEAPON:
            slots.push_back(EQUIPMENT_SLOT_MAINHAND);
            break;
        case INVTYPE_WEAPONOFFHAND:
        case INVTYPE_SHIELD:
        case INVTYPE_HOLDABLE:
            slots.push_back(EQUIPMENT_SLOT_OFFHAND);
            break;
        case INVTYPE_RANGED:
        case INVTYPE_RANGEDRIGHT:
        case INVTYPE_THROWN:
        case INVTYPE_RELIC:
            slots.push_back(EQUIPMENT_SLOT_RANGED);
            break;
    }

    return slots;
}

bool GearEvaluator::IsCandidate(Item* item) const
{
    if (!item)
    {
        return false;
    }

    ItemPrototype const* proto = item->GetProto();
    if (!proto)
    {
        return false;
    }

    if (proto->Class != ITEM_CLASS_WEAPON && proto->Class != ITEM_CLASS_ARMOR)
    {
        return false;
    }

    if (proto->InventoryType == INVTYPE_TRINKET && proto->Class != ITEM_CLASS_ARMOR)
    {
        return false;
    }

    if (item->HasTemporaryLoot())
    {
        return false;
    }

    return true;
}

bool GearEvaluator::ValidateSlot(Item* item, uint8 slot) const
{
    uint16 dest = 0;
    InventoryResult result = bot->CanEquipItem(slot, dest, item, true, true);
    if (result != EQUIP_ERR_OK)
    {
        return false;
    }

    return dest == (((uint16)INVENTORY_SLOT_BAG_0 << 8) | slot);
}

void GearEvaluator::CollectBagItems(std::vector<Item*>& items) const
{
    for (int i = INVENTORY_SLOT_ITEM_START; i < INVENTORY_SLOT_ITEM_END; ++i)
    {
        if (Item* item = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, i))
        {
            items.push_back(item);
        }
    }

    for (int i = INVENTORY_SLOT_BAG_START; i < INVENTORY_SLOT_BAG_END; ++i)
    {
        Bag* bag = (Bag*)bot->GetItemByPos(INVENTORY_SLOT_BAG_0, i);
        if (!bag)
        {
            continue;
        }

        for (uint32 j = 0; j < bag->GetBagSize(); ++j)
        {
            if (Item* item = bag->GetItemByPos(j))
            {
                items.push_back(item);
            }
        }
    }
}

bool GearEvaluator::ShouldSwap(Item* from, Item* to, float gain) const
{
    if (!to)
    {
        return false;
    }

    if (from && from->GetEntry() == to->GetEntry())
    {
        return false;
    }

    if (gain > GEAR_SCORE_TIE)
    {
        return true;
    }

    if (gain < -GEAR_SCORE_TIE)
    {
        return false;
    }

    // Tied on score: fall back to item level
    uint32 fromLevel = from ? from->GetProto()->ItemLevel : 0;
    return to->GetProto()->ItemLevel > fromLevel;
}

void GearEvaluator::DecideAuto(GearSwap& swap) const
{
    swap.autoSwap = false;
    swap.blockedBy.clear();

    ItemPrototype const* to = swap.to->GetProto();
    ItemPrototype const* from = swap.from ? swap.from->GetProto() : NULL;

    if (to->Quality >= ITEM_QUALITY_EPIC || (from && from->Quality >= ITEM_QUALITY_EPIC))
    {
        swap.blockedBy = "epic or higher";
        return;
    }

    if (to->ItemSet != 0 || (from && from->ItemSet != 0))
    {
        swap.blockedBy = "set item";
        return;
    }

    if (to->InventoryType == INVTYPE_TRINKET)
    {
        swap.blockedBy = "trinket";
        return;
    }

    swap.autoSwap = true;
}

void GearEvaluator::AddSwap(std::list<GearSwap>& swaps, uint8 slot, Item* from, Item* to, float gain,
    GearMetrics const& fromMetrics, GearMetrics const& toMetrics)
{
    if (!to || !ShouldSwap(from, to, gain))
    {
        return;
    }

    GearSwap swap;
    swap.slot = slot;
    swap.from = from;
    swap.to = to;
    swap.gain = gain;
    swap.delta.Accumulate(Stats(to), 1.0f);
    if (from)
    {
        swap.delta.Accumulate(Stats(from), -1.0f);
    }
    swap.fromMetrics = fromMetrics;
    swap.toMetrics = toMetrics;

    DecideAuto(swap);
    swaps.push_back(swap);
}

void GearEvaluator::PrepareJunkScan()
{
    liveLoadout.clear();
    cache.clear();

    for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
    {
        Item* item = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
        if (item)
        {
            liveLoadout[slot] = item;
        }
    }

    SnapshotLive();
    liveGear = SumStats(liveLoadout);
    liveMetrics = BuildMetrics(liveLoadout);
}

bool GearEvaluator::IsCommonGearDowngrade(Item* item)
{
    ItemPrototype const* proto = item ? item->GetProto() : NULL;
    if (!proto)
    {
        return false;
    }

    if (proto->Quality != ITEM_QUALITY_NORMAL)
    {
        return false;
    }

    if (proto->Class != ITEM_CLASS_ARMOR && proto->Class != ITEM_CLASS_WEAPON)
    {
        return false;
    }

    // Trinket procs and set bonuses are not measurable from raw stats.
    if (proto->InventoryType == INVTYPE_TRINKET || proto->ItemSet != 0)
    {
        return false;
    }

    // Quest starters and temporary loot are never treated as vendor junk.
    if (proto->StartQuest != 0 || item->HasTemporaryLoot())
    {
        return false;
    }

    if (!HasProficiency(proto))
    {
        return false;
    }

    std::vector<uint8> slots = SlotsFor(proto);
    if (slots.empty())
    {
        return false;
    }

    bool compared = false;
    for (std::vector<uint8>::iterator s = slots.begin(); s != slots.end(); ++s)
    {
        uint8 slot = *s;

        // A two-hander clears the off hand, so CanEquipItem on the main hand
        // is too strict here. Other slots must pass the normal equip check.
        if (proto->InventoryType != INVTYPE_2HWEAPON && !ValidateSlot(item, slot))
        {
            continue;
        }

        Item* current = liveLoadout.count(slot) ? liveLoadout[slot] : NULL;
        if (!current || !current->GetProto())
        {
            // An empty slot may still need this item, so it is not junk.
            return false;
        }

        if (current->GetEntry() == item->GetEntry())
        {
            return false;
        }

        if (proto->ItemLevel > current->GetProto()->ItemLevel)
        {
            return false;
        }

        std::map<uint8, Item*> config = liveLoadout;
        config[slot] = item;
        if (proto->InventoryType == INVTYPE_2HWEAPON)
        {
            config.erase(EQUIPMENT_SLOT_OFFHAND);
        }

        GearMetrics toMetrics = BuildMetrics(config);
        float gain = WeightedGain(liveMetrics, toMetrics);
        if (gain > -GEAR_SCORE_TIE)
        {
            return false;
        }

        compared = true;
    }

    return compared;
}

void GearEvaluator::Evaluate(std::list<GearSwap>& swaps)
{
    PrepareJunkScan();

    // Candidate items from the bags, grouped by the slot they can go into
    std::vector<Item*> items;
    CollectBagItems(items);

    std::map<uint8, std::vector<Item*> > candidates;
    for (std::vector<Item*>::iterator i = items.begin(); i != items.end(); ++i)
    {
        Item* item = *i;
        if (!IsCandidate(item) || !HasProficiency(item->GetProto()))
        {
            continue;
        }

        std::vector<uint8> slots = SlotsFor(item->GetProto());
        if (slots.empty())
        {
            continue;
        }

        for (std::vector<uint8>::iterator s = slots.begin(); s != slots.end(); ++s)
        {
            if (ValidateSlot(item, *s))
            {
                candidates[*s].push_back(item);
            }
        }
    }

    // Evaluate step by step, applying the best change to the working loadout each time
    std::map<uint8, Item*> working = liveLoadout;
    GearMetrics workingMetrics = liveMetrics;

    // 1) Weapons: both hands are scored as one group (1H + offhand versus 2H)
    {
        std::vector<Item*> mhCandidates = candidates[EQUIPMENT_SLOT_MAINHAND];
        std::vector<Item*> ohCandidates = candidates[EQUIPMENT_SLOT_OFFHAND];

        // keep the equipped item as an option, otherwise "swap the off hand only" is missed
        if (working.count(EQUIPMENT_SLOT_MAINHAND) && working[EQUIPMENT_SLOT_MAINHAND])
        {
            mhCandidates.push_back(working[EQUIPMENT_SLOT_MAINHAND]);
        }

        if (working.count(EQUIPMENT_SLOT_OFFHAND) && working[EQUIPMENT_SLOT_OFFHAND])
        {
            ohCandidates.push_back(working[EQUIPMENT_SLOT_OFFHAND]);
        }

        if (mhCandidates.empty())
        {
            mhCandidates.push_back(NULL);
        }

        ohCandidates.push_back(NULL);

        std::map<uint8, Item*> base = working;
        std::map<uint8, Item*> best = base;
        float bestGain = 0.0f;

        for (std::vector<Item*>::iterator m = mhCandidates.begin(); m != mhCandidates.end(); ++m)
        {
            Item* mh = *m;
            bool twoHand = mh && mh->GetProto() && mh->GetProto()->InventoryType == INVTYPE_2HWEAPON;

            for (std::vector<Item*>::iterator o = ohCandidates.begin(); o != ohCandidates.end(); ++o)
            {
                Item* oh = *o;
                if (twoHand && oh)
                {
                    continue;
                }

                // the same item cannot fill both hands
                if (mh && oh && mh == oh)
                {
                    continue;
                }

                std::map<uint8, Item*> config = base;
                if (mh) config[EQUIPMENT_SLOT_MAINHAND] = mh; else config.erase(EQUIPMENT_SLOT_MAINHAND);
                if (oh) config[EQUIPMENT_SLOT_OFFHAND] = oh; else config.erase(EQUIPMENT_SLOT_OFFHAND);

                float gain = WeightedGain(workingMetrics, BuildMetrics(config));
                if (gain > bestGain)
                {
                    bestGain = gain;
                    best = config;
                }
            }
        }

        for (int pass = 0; pass < 2; ++pass)
        {
            uint8 slot = pass == 0 ? EQUIPMENT_SLOT_MAINHAND : EQUIPMENT_SLOT_OFFHAND;
            Item* cur = working.count(slot) ? working[slot] : NULL;
            Item* target = best.count(slot) ? best[slot] : NULL;
            if (cur == target)
            {
                continue;
            }

            std::map<uint8, Item*> config = working;
            if (target) config[slot] = target; else config.erase(slot);

            GearMetrics configMetrics = BuildMetrics(config);
            float gain = WeightedGain(workingMetrics, configMetrics);

            // switching to a two-hander unequips the off hand; no separate message for that
            if (target)
            {
                AddSwap(swaps, slot, cur, target, gain, workingMetrics, configMetrics);
            }

            working = config;
            workingMetrics = configMetrics;
        }
    }

    // 2) Ordinary single slots
    static uint8 const singleSlots[] =
    {
        EQUIPMENT_SLOT_HEAD, EQUIPMENT_SLOT_NECK, EQUIPMENT_SLOT_SHOULDERS, EQUIPMENT_SLOT_BACK,
        EQUIPMENT_SLOT_CHEST, EQUIPMENT_SLOT_WAIST, EQUIPMENT_SLOT_LEGS, EQUIPMENT_SLOT_FEET,
        EQUIPMENT_SLOT_WRISTS, EQUIPMENT_SLOT_HANDS, EQUIPMENT_SLOT_RANGED
    };

    for (uint32 i = 0; i < sizeof(singleSlots) / sizeof(singleSlots[0]); ++i)
    {
        uint8 slot = singleSlots[i];
        Item* cur = working.count(slot) ? working[slot] : NULL;
        Item* best = cur;
        float bestGain = 0.0f;

        std::vector<Item*>& list = candidates[slot];
        for (std::vector<Item*>::iterator c = list.begin(); c != list.end(); ++c)
        {
            if (*c == cur)
            {
                continue;
            }

            std::map<uint8, Item*> config = working;
            config[slot] = *c;

            float gain = WeightedGain(workingMetrics, BuildMetrics(config));
            if (ShouldSwap(cur, *c, gain) && (best == cur || gain > bestGain))
            {
                best = *c;
                bestGain = gain;
            }
        }

        if (best == cur)
        {
            continue;
        }

        std::map<uint8, Item*> config = working;
        config[slot] = best;

        GearMetrics configMetrics = BuildMetrics(config);
        AddSwap(swaps, slot, cur, best, bestGain, workingMetrics, configMetrics);
        working = config;
        workingMetrics = configMetrics;
    }

    // 3) Rings are evaluated as a pair
    {
        std::vector<Item*> pool;
        uint8 pair[2] = { EQUIPMENT_SLOT_FINGER1, EQUIPMENT_SLOT_FINGER2 };

        for (int i = 0; i < 2; ++i)
        {
            if (working.count(pair[i]) && working[pair[i]])
            {
                pool.push_back(working[pair[i]]);
            }
        }

        std::vector<Item*>& list = candidates[EQUIPMENT_SLOT_FINGER1];
        for (std::vector<Item*>::iterator c = list.begin(); c != list.end(); ++c)
        {
            if (std::find(pool.begin(), pool.end(), *c) == pool.end())
            {
                pool.push_back(*c);
            }
        }

        // an empty finger is an option too, otherwise a single ring can never be improved
        if (!working.count(pair[0]) || !working[pair[0]] ||
            !working.count(pair[1]) || !working[pair[1]])
        {
            pool.push_back(NULL);
        }

        Item* bestA = working.count(pair[0]) ? working[pair[0]] : NULL;
        Item* bestB = working.count(pair[1]) ? working[pair[1]] : NULL;
        float bestGain = 0.0f;

        for (size_t a = 0; a < pool.size(); ++a)
        {
            for (size_t b = a + 1; b < pool.size(); ++b)
            {
                if (!pool[a] && !pool[b])
                {
                    continue;
                }

                std::map<uint8, Item*> config = working;
                if (pool[a]) config[pair[0]] = pool[a]; else config.erase(pair[0]);
                if (pool[b]) config[pair[1]] = pool[b]; else config.erase(pair[1]);

                float gain = WeightedGain(workingMetrics, BuildMetrics(config));
                if (gain > bestGain)
                {
                    bestGain = gain;
                    bestA = pool[a];
                    bestB = pool[b];
                }
            }
        }

        for (int i = 0; i < 2; ++i)
        {
            Item* target = i == 0 ? bestA : bestB;
            Item* cur = working.count(pair[i]) ? working[pair[i]] : NULL;
            if (target == cur)
            {
                continue;
            }

            std::map<uint8, Item*> config = working;
            if (target) config[pair[i]] = target; else config.erase(pair[i]);

            GearMetrics configMetrics = BuildMetrics(config);
            float gain = WeightedGain(workingMetrics, configMetrics);
            if (target)
            {
                AddSwap(swaps, pair[i], cur, target, gain, workingMetrics, configMetrics);
            }

            working = config;
            workingMetrics = configMetrics;
        }
    }

    // 4) Trinkets: suggestion only, their procs cannot be measured from stats
    {
        std::vector<Item*> pool;
        uint8 pair[2] = { EQUIPMENT_SLOT_TRINKET1, EQUIPMENT_SLOT_TRINKET2 };

        for (int i = 0; i < 2; ++i)
        {
            if (working.count(pair[i]) && working[pair[i]])
            {
                pool.push_back(working[pair[i]]);
            }
        }

        std::vector<Item*>& list = candidates[EQUIPMENT_SLOT_TRINKET1];
        for (std::vector<Item*>::iterator c = list.begin(); c != list.end(); ++c)
        {
            if (std::find(pool.begin(), pool.end(), *c) == pool.end())
            {
                pool.push_back(*c);
            }
        }

        for (std::vector<Item*>::iterator c = list.begin(); c != list.end(); ++c)
        {
            if (std::find(pool.begin(), pool.end(), *c) != pool.end())
            {
                continue;
            }

            for (int i = 0; i < 2; ++i)
            {
                Item* cur = working.count(pair[i]) ? working[pair[i]] : NULL;
                if (cur && cur->GetProto()->ItemLevel >= (*c)->GetProto()->ItemLevel)
                {
                    continue;
                }

                std::map<uint8, Item*> config = working;
                config[pair[i]] = *c;

                GearMetrics configMetrics = BuildMetrics(config);
                float gain = WeightedGain(workingMetrics, configMetrics);
                AddSwap(swaps, pair[i], cur, *c, gain, workingMetrics, configMetrics);
                break;
            }
        }
    }

    // Emit in evaluation order: weapons, armour, rings, trinkets.
    // Do not reorder by gain: a 2H to 1H + shield swap would then run in the wrong order.
}

std::string GearEvaluator::FormatStats(GearStats const& d) const
{
    struct Entry
    {
        float value;
        char const* name;
    };

    Entry entries[] =
    {
        { d.str, "Strength" }, { d.agi, "Agility" }, { d.sta, "Stamina" }, { d.intel, "Intellect" }, { d.spirit, "Spirit" },
        { d.attackPower, "Attack Power" }, { d.rangedAttackPower, "Ranged AP" },
        { d.spellPower, "Spell Power" }, { d.healingPower, "Healing" }, { d.mp5, "mp5" },
        { d.critRating, "Crit Rating" }, { d.hitRating, "Hit Rating" }, { d.hasteRating, "Haste Rating" },
        { d.expertiseRating, "Expertise Rating" }, { d.defenseRating, "Defense Rating" },
        { d.dodgeRating, "Dodge Rating" }, { d.parryRating, "Parry Rating" }, { d.blockRating, "Block Rating" },
        { d.resilience, "Resilience" }, { d.armor, "Armor" }, { d.blockValue, "Block Value" },
        { d.health, "Health" }, { d.mana, "Mana" }, { d.weaponDps, "Weapon DPS" }
    };

    string text;
    int shown = 0;

    for (uint32 i = 0; i < sizeof(entries) / sizeof(entries[0]) && shown < 7; ++i)
    {
        if (fabs(entries[i].value) < 0.5f)
        {
            continue;
        }

        if (!text.empty())
        {
            text += ", ";
        }

        text += entries[i].name;
        text += Signed(entries[i].value);
        ++shown;
    }

    if (text.empty())
    {
        text = "no stat change";
    }

    return text;
}

std::string GearEvaluator::FormatMetrics(GearSwap const& swap) const
{
    GearWeights w = WeightsForRole(Role());
    string text;

    struct Entry
    {
        char const* name;
        float weight;
        float from;
        float to;
        float floor;
    };

    Entry entries[] =
    {
        { "Damage",     w.melee,  swap.fromMetrics.meleeDps,     swap.toMetrics.meleeDps,     40.0f },
        { "Ranged Damage", w.ranged, swap.fromMetrics.rangedDps,    swap.toMetrics.rangedDps,    40.0f },
        { "Spell Damage", w.spell,  swap.fromMetrics.spellPower,   swap.toMetrics.spellPower,   200.0f },
        { "Healing",     w.heal,   swap.fromMetrics.healingPower, swap.toMetrics.healingPower, 200.0f },
        { "Effective HP", w.ehp,    swap.fromMetrics.effectiveHp,  swap.toMetrics.effectiveHp,  2000.0f },
        { "Mana",     w.mana,   swap.fromMetrics.manaPool,     swap.toMetrics.manaPool,     2000.0f }
    };

    for (uint32 i = 0; i < sizeof(entries) / sizeof(entries[0]); ++i)
    {
        if (entries[i].weight < 0.05f)
        {
            continue;
        }

        float rel = Relative(entries[i].from, entries[i].to, entries[i].floor);
        if (fabs(rel) < 0.05f)
        {
            continue;
        }

        if (!text.empty())
        {
            text += ", ";
        }

        text += entries[i].name;
        text += Percent(rel);
    }

    if (text.empty())
    {
        text = "final stats roughly unchanged";
    }

    return text;
}
