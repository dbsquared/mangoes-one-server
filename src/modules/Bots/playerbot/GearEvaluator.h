#pragma once

#include <map>
#include <string>
#include <list>
#include <vector>

#include "playerbot.h"

namespace ai
{
    enum GearRole
    {
        GEAR_ROLE_MELEE = 0,
        GEAR_ROLE_TANK = 1,
        GEAR_ROLE_PALADIN_TANK = 2,
        GEAR_ROLE_RANGED = 3,
        GEAR_ROLE_CASTER = 4,
        GEAR_ROLE_HEALER = 5
    };

    /**
     * Raw stat contribution of a single item.
     *
     * Covers the base stats, the item's own equip spells (attack power, spell power,
     * healing, mp5...), enchants, gems and random suffixes (scaled by AllocationPct).
     */
    struct GearStats
    {
        GearStats();

        Item* item;
        ItemPrototype const* proto;
        uint32 itemId;
        uint32 quality;
        uint32 itemLevel;

        float str, agi, sta, intel, spirit;
        float health, mana;
        float armor, blockValue;
        float attackPower, rangedAttackPower;
        float spellPower, healingPower, mp5;
        float hitRating, critRating, hasteRating, expertiseRating;
        float defenseRating, dodgeRating, parryRating, blockRating, resilience;
        float critPct, hitPct, spellCritPct;

        float weaponMin, weaponMax, weaponSpeed;    // weaponSpeed in seconds
        float bonusWeaponDamage;                    // flat weapon damage from enchants or sharpening stones
        float weaponDps;

        bool isWeapon, isTwoHand, isShield, isOffhandOnly;

        // accumulate by ItemModType; enchants, gems and random properties all use it
        void AddStat(uint32 itemMod, float value);
        // this += other * sign
        void Accumulate(GearStats const& other, float sign);
    };

    // Final sheet values: estimates for relative comparison, not a combat simulation
    struct GearMetrics
    {
        GearMetrics();
        float meleeDps;
        float rangedDps;
        float spellPower;
        float healingPower;
        float effectiveHp;
        float manaPool;
    };

    struct GearSwap
    {
        GearSwap();

        uint8 slot;                 // target equipment slot (EQUIPMENT_SLOT_*)
        Item* from;                 // currently equipped item, may be null
        Item* to;                   // candidate taken from the bags
        bool autoSwap;              // true when the bot may swap it on its own
        std::string blockedBy;      // why it is suggestion-only
        GearStats delta;            // to - from
        GearMetrics fromMetrics;
        GearMetrics toMetrics;
        float gain;                 // composite score change in points
    };

    /**
     * Gear scorer: scans equipped items and bags and picks the best set for the current spec.
     */
    class GearEvaluator
    {
    public:
        explicit GearEvaluator(PlayerbotAI* ai);

        // Scan and fill in the swap plan, in evaluation order
        void Evaluate(std::list<GearSwap>& swaps);

        // Stat delta text, e.g. "Strength+8, Stamina-4"
        std::string FormatStats(GearStats const& delta) const;
        // Sheet delta text, e.g. "Damage+1.7%, Effective HP-0.3%"
        std::string FormatMetrics(GearSwap const& swap) const;

        static char const* SlotName(uint8 slot);

        // Class/talent/active-strategy role used by gear scoring and weapon buffs.
        int Role() const;

    private:
        GearStats Collect(Item* item);
        GearStats const& Stats(Item* item);
        void CollectItemSpells(Item* item, uint32 spellId, int32 amountOverride, GearStats& out) const;
        void CollectEnchant(Item* item, uint32 enchantId, GearStats& out) const;

        void SnapshotLive();
        GearStats SumStats(std::map<uint8, Item*> const& loadout);
        GearMetrics BuildMetrics(std::map<uint8, Item*> const& loadout);
        float WeightedGain(GearMetrics const& from, GearMetrics const& to) const;
        float Relative(float from, float to, float floor) const;

        void CollectBagItems(std::vector<Item*>& items) const;
        bool IsCandidate(Item* item) const;
        bool HasProficiency(ItemPrototype const* proto) const;
        std::vector<uint8> SlotsFor(ItemPrototype const* proto) const;
        bool ValidateSlot(Item* item, uint8 slot) const;

        void AddSwap(std::list<GearSwap>& swaps, uint8 slot, Item* from, Item* to, float gain,
            GearMetrics const& fromMetrics, GearMetrics const& toMetrics);
        bool ShouldSwap(Item* from, Item* to, float gain) const;
        void DecideAuto(GearSwap& swap) const;

        int MainTalentTab() const;

        PlayerbotAI* ai;
        Player* bot;

        std::map<Item*, GearStats> cache;
        std::map<uint8, Item*> liveLoadout;
        GearStats liveGear;
        GearMetrics liveMetrics;

        // Live sheet snapshot; BuildMetrics applies deltas on top of it
        float baseHp, baseMana, baseArmor;
        float baseAp, baseRap, baseSpellPower, baseHealing, baseMp5;
        float baseCrit, baseSpellCrit, baseHit, baseHaste;
        float baseDodge, baseParry, baseBlock;
        float critPerAgi, dodgePerAgi, spellCritPerInt;
    };
}
