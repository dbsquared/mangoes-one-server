#pragma once

#include "../Action.h"

namespace ai
{
    // Categories of weapon temporary enchant consumables (oils, stones, rogue poisons).
    enum WeaponBuffKind
    {
        WBUFF_NONE = 0,
        WBUFF_SPELL_POWER,
        WBUFF_MANA_REGEN,
        WBUFF_MELEE_SHARPEN,
        WBUFF_MELEE_WEIGHT,
        WBUFF_POISON_INSTANT,
        WBUFF_POISON_DEADLY,
        WBUFF_POISON_WOUND
    };

    struct WeaponBuffItem
    {
        uint32 itemId;
        uint32 spellId;
        uint32 enchantId;
        uint8 kind;
        uint8 power;
        uint8 reqLevel;
    };

    namespace WeaponBuffPolicy
    {
        // Ordered by class/talent/role; at most 6 kinds per hand.
        void GetPreferredKinds(PlayerbotAI* ai, bool offHand, uint8 kinds[6], int& count);
        const WeaponBuffItem* FindByItemId(uint32 itemId);
        const WeaponBuffItem* FindByEnchantId(uint32 enchantId);
        // Best consumable for this weapon: preferred kind first, then lowest level/power.
        Item* FindBestItem(PlayerbotAI* ai, Item* weapon, bool offHand, uint32& spellId);
        // Highest usable catalog item of a kind (for stocking bot inventories).
        const WeaponBuffItem* FindStockItem(uint8 kind, uint8 level);
    }

    class ApplyWeaponBuffAction : public Action
    {
    public:
        ApplyWeaponBuffAction(PlayerbotAI* ai) : Action(ai, "apply weapon buff") {}
        virtual bool Execute(Event event);
    };

    class UseItemAction : public Action {
    public:
        UseItemAction(PlayerbotAI* ai, string name = "use", bool selfOnly = false) : Action(ai, name), selfOnly(selfOnly) {}

    public:
        virtual bool Execute(Event event);
        virtual bool isPossible();

    private:
        bool UseItemAuto(Item* item);
        bool UseItemOnGameObject(Item* item, ObjectGuid go);
        bool UseItemOnItem(Item* item, Item* itemTarget);
        bool UseItem(Item* item, ObjectGuid go, Item* itemTarget);
        bool UseGameObject(ObjectGuid guid);
        bool SocketItem(Item * item, Item * gem, bool replace = false);

    private:
        bool selfOnly;
    };

    class UseSpellItemAction : public UseItemAction {
    public:
        UseSpellItemAction(PlayerbotAI* ai, string name, bool selfOnly = false) : UseItemAction(ai, name, selfOnly) {}

    public:
        virtual bool isUseful();
    };

    class UseHealingPotion : public UseItemAction {
    public:
        UseHealingPotion(PlayerbotAI* ai) : UseItemAction(ai, "healing potion") {}
        virtual bool isUseful() { return AI_VALUE2(bool, "combat", "self target"); }
    };

    class UseManaPotion : public UseItemAction
    {
    public:
        UseManaPotion(PlayerbotAI* ai) : UseItemAction(ai, "mana potion") {}
        virtual bool isUseful() { return AI_VALUE2(bool, "combat", "self target"); }
    };
}
