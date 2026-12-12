#include "botpch.h"
#include "../../playerbot.h"
#include "GearScanAction.h"
#include "../../GearEvaluator.h"
#include "ItemPrototype.h"
#include "PlayerbotAIConfig.h"

#include <iomanip>

using namespace ai;

namespace
{
    // Last scan time and bag fingerprint per bot, keyed by the raw ObjectGuid value
    std::map<uint64, time_t> lastScanTime;
    std::map<uint64, uint32> lastScanFingerprint;

    // Minimum seconds between two scans, so a loot streak does not recompute every item
    time_t const GEAR_SCAN_COOLDOWN = 3;
}

uint32 GearScanAction::Fingerprint()
{
    uint32 hash = 2166136261u;

    for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
    {
        Item* item = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
        if (!item)
        {
            continue;
        }

        hash = (hash ^ item->GetEntry()) * 16777619u;
        hash = (hash ^ uint32(item->GetItemSuffixFactor())) * 16777619u;
    }

    std::vector<Item*> items;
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

    for (std::vector<Item*>::iterator i = items.begin(); i != items.end(); ++i)
    {
        ItemPrototype const* proto = (*i)->GetProto();
        if (!proto || (proto->Class != ITEM_CLASS_WEAPON && proto->Class != ITEM_CLASS_ARMOR))
        {
            continue;
        }

        // the GUID separates identically named items, so a second copy still counts as a change
        hash = (hash ^ (*i)->GetGUIDLow()) * 16777619u;
        hash = (hash ^ proto->ItemId) * 16777619u;
    }

    return hash;
}

bool GearScanAction::Execute(Event event)
{
    if (!bot || !bot->IsInWorld())
    {
        return false;
    }

    string name = event.getSource();
    bool manual = (name == "gear");

    // manual commands answer the player who asked; automatic scans use the master
    replyTo = manual ? event.getOwner() : NULL;
    if (!replyTo)
    {
        replyTo = ai->GetMaster();
    }

    if (manual)
    {
        sLog.outString("playerbot gear: manual request on %s (master=%d owner=%d)",
            bot->GetName(), ai->GetMaster() ? 1 : 0, event.getOwner() ? 1 : 0);
    }

    if (!sPlayerbotAIConfig.gearUpgradeEnabled && !manual)
    {
        return false;
    }

    // automatic scans only run for bots with a master; random bots keep their gear
    if (!manual && !ai->GetMaster())
    {
        return false;
    }

    if (!bot->IsAlive() || bot->IsInCombat() || bot->IsNonMeleeSpellCasted(false) || bot->IsBeingTeleported())
    {
        if (manual)
        {
            Say("Cannot change gear right now (dead / in combat / casting / teleporting) - try again later.");
        }
        return false;
    }

    uint64 guid = bot->GetObjectGuid().GetRawValue();
    time_t now = time(0);

    if (!manual)
    {
        if (lastScanTime[guid] && now - lastScanTime[guid] < GEAR_SCAN_COOLDOWN)
        {
            return false;
        }

        uint32 fingerprint = Fingerprint();
        if (lastScanFingerprint[guid] == fingerprint)
        {
            return false;
        }
    }

    lastScanTime[guid] = now;
    RunScan(manual);

    // re-read the fingerprint after swapping so our own change is not taken for new loot
    lastScanFingerprint[guid] = Fingerprint();
    return true;
}

void GearScanAction::Say(string const& text)
{
    // prefer a normal whisper; if it is filtered (distance, security, repeat), send directly
    if (ai->TellMaster(text))
    {
        return;
    }

    Player* to = replyTo ? replyTo : ai->GetMaster();
    if (to && to->GetSession())
    {
        ChatHandler(to->GetSession()).PSendSysMessage("%s", text.c_str());
    }
}

void GearScanAction::RunScan(bool manual)
{
    GearEvaluator evaluator(ai);

    std::list<GearSwap> swaps;
    evaluator.Evaluate(swaps);

    if (manual)
    {
        sLog.outString("playerbot gear: %s evaluated %u candidate swaps", bot->GetName(), uint32(swaps.size()));
    }

    if (swaps.empty())
    {
        if (manual)
        {
            Say("Gear check: nothing better in my bags.");
        }
        return;
    }

    int applied = 0;

    for (std::list<GearSwap>::iterator i = swaps.begin(); i != swaps.end(); ++i)
    {
        GearSwap& swap = *i;
        if (!swap.to || !swap.to->GetProto())
        {
            continue;
        }

        bool ok = false;
        if (swap.autoSwap)
        {
            ok = ApplySwap(swap);
            if (ok)
            {
                ++applied;
            }
        }

        TellSwap(swap, evaluator, ok);
    }

    if (manual)
    {
        std::ostringstream out;
        out << "Gear check: " << swaps.size() << " upgrade(s) found, " << applied << " equipped automatically.";
        Say(out.str());
    }
}

bool GearScanAction::ApplySwap(GearSwap& swap)
{
    Item* item = swap.to;
    if (!item || !item->GetProto() || item->IsEquipped())
    {
        return false;
    }

    uint16 src = (uint16(item->GetBagSlot()) << 8) | item->GetSlot();
    uint16 dst = ((uint16)INVENTORY_SLOT_BAG_0 << 8) | swap.slot;

    bot->SwapItem(src, dst);

    Item* equipped = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, swap.slot);
    if (equipped == item)
    {
        sLog.outString("playerbot gear: %s equips %s (%s slot %u, gain %.1f%%)",
            bot->GetName(), item->GetProto()->Name1,
            swap.from ? swap.from->GetProto()->Name1 : "-", uint32(swap.slot), swap.gain);
        return true;
    }

    if (item->IsEquipped())
    {
        sLog.outString("playerbot gear: %s equips %s (%s slot %u, gain %.1f%%)",
            bot->GetName(), item->GetProto()->Name1,
            swap.from ? swap.from->GetProto()->Name1 : "-", uint32(swap.slot), swap.gain);
        return true;
    }

    return false;
}

void GearScanAction::TellSwap(GearSwap const& swap, GearEvaluator& evaluator, bool applied)
{
    std::ostringstream out;

    if (swap.autoSwap)
    {
        out << (applied ? "Equipped " : "Equip failed ");
    }
    else
    {
        out << "Suggestion ";
    }

    if (swap.from)
    {
        out << chat->formatItem(swap.from->GetProto());
    }
    else
    {
        out << "[empty]";
    }

    out << " -> " << chat->formatItem(swap.to->GetProto());
    out << " (" << GearEvaluator::SlotName(swap.slot) << ")";
    Say(out.str());

    std::ostringstream detail;
    detail << "  " << GearEvaluator::SlotName(swap.slot) << ": " << evaluator.FormatStats(swap.delta);
    detail << " | " << evaluator.FormatMetrics(swap);
    detail << " | overall " << (swap.gain >= 0.0f ? "+" : "");
    detail << std::fixed << std::setprecision(1) << swap.gain << "%";

    if (!swap.autoSwap && !swap.blockedBy.empty())
    {
        detail << " [suggestion only: " << swap.blockedBy << "]";
    }

    Say(detail.str());
}
