#include <list>
#include "botpch.h"
#include "../../playerbot.h"
#include "NonCombatStrategy.h"
#include "../triggers/TriggerContext.h"
#include "../actions/UseItemAction.h"

using namespace ai;

bool NoWeaponBuffTrigger::IsActive()
{
    if (bot->IsInCombat())
        return false;

    uint8 slots[2] = { EQUIPMENT_SLOT_MAINHAND, EQUIPMENT_SLOT_OFFHAND };
    for (int s = 0; s < 2; ++s)
    {
        Item* weapon = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slots[s]);
        if (!weapon || weapon->GetProto()->Class != ITEM_CLASS_WEAPON)
            continue;
        if (weapon->GetEnchantmentId(TEMP_ENCHANTMENT_SLOT) != 0)
            continue; // v1: only fill empty slots, never overwrite existing buffs

        uint32 spellId = 0;
        if (WeaponBuffPolicy::FindBestItem(ai, weapon, slots[s] == EQUIPMENT_SLOT_OFFHAND, spellId))
            return true;
    }
    return false;
}

void NonCombatStrategy::InitTriggers(std::list<TriggerNode*> &triggers)
{
    triggers.push_back(new TriggerNode(
        "timer",
        NextAction::array(0, new NextAction("check mount state", 1.0f), NULL)));

    triggers.push_back(new TriggerNode(
        "no weapon buff",
        NextAction::array(0, new NextAction("apply weapon buff", ACTION_NORMAL), NULL)));
}


void LfgStrategy::InitTriggers(std::list<TriggerNode*> &triggers)
{
    triggers.push_back(new TriggerNode(
        "no possible targets",
        NextAction::array(0, new NextAction("lfg join", 1.0f), NULL)));

    triggers.push_back(new TriggerNode(
        "lfg proposal",
        NextAction::array(0, new NextAction("lfg accept", 1.0f), NULL)));

    triggers.push_back(new TriggerNode(
        "lfg proposal active",
        NextAction::array(0, new NextAction("lfg accept", 1.0f), NULL)));
}
