#include "botpch.h"
#include "../../playerbot.h"
#include "../../GearEvaluator.h"
#include "VendorAction.h"
#include "../ItemVisitors.h"

using namespace ai;

namespace
{
    // Profession tools stay in the bags even when white and unused. The core
    // tool slots carry a TotemCategory entry (skinning knives, rods, picks,
    // alchemy stones, blacksmith hammers and engineering tools). Shaman totems
    // also use TotemCategory and are deliberately not treated as tools.
    static bool IsProfessionTool(ItemPrototype const* proto)
    {
        if (!proto)
        {
            return false;
        }

        // All fishing poles share the dedicated weapon subclass.
        if (proto->Class == ITEM_CLASS_WEAPON &&
            proto->SubClass == ITEM_SUBCLASS_WEAPON_FISHING_POLE)
        {
            return true;
        }

        switch (proto->TotemCategory)
        {
        case TC_SKINNING_SKIFE:     // Skinning knife
        case TC_COPPER_ROD:         // Enchanting rod
        case TC_SILVER_ROD:         // Enchanting rod
        case TC_GOLDEN_ROD:         // Enchanting rod
        case TC_TRUESILVER_ROD:     // Enchanting rod
        case TC_ARCANITE_ROD:       // Enchanting rod
        case TC_MINING_PICK:        // Mining pick
        case TC_PHILOSOPHERS_STONE: // Alchemy stone
        case TC_BLACKSMITH_HAMMER:  // Blacksmith hammer
        case TC_ARCLIGHT_SPANNER:   // Engineering wrench
        case TC_GYROMATIC_MA:       // Engineering adjustor
        case TC_FEL_IRON_ROD:       // Enchanting rod
        case TC_ADAMANTITE_ROD:     // Enchanting rod
        case TC_ETERNIUM_ROD:       // Enchanting rod
            return true;
        default:
            break;
        }

        // Tools that have no TotemCategory entry in the item data.
        switch (proto->ItemId)
        {
        case 4471:  // Flint and Tinder (cooking fire tool)
        case 4616:  // Ryedol's Lucky Pick (alternate mining pick)
        case 5060:  // Thieves' Tools
        case 20815: // Jeweler's Kit
        case 20824: // Simple Grinder
            return true;
        default:
            return false;
        }
    }

    class SellJunkVisitor : public IterateItemsVisitor
    {
    public:
        SellJunkVisitor(Player* bot, ObjectGuid vendorGuid, uint32* whiteSold)
            : bot(bot), vendorGuid(vendorGuid), whiteSold(whiteSold), sold(0) {}

        virtual bool Visit(Item* item)
        {
            ItemPrototype const* proto = item->GetProto();
            if (!proto)
            {
                return true;
            }

            bool isGray = proto->Quality == ITEM_QUALITY_POOR;
            // Anything still in the bags after the upgrade pass is not being worn.
            // Only white weapons/armour are junk; cloth, potions and recipes stay.
            bool isWhite = proto->Quality == ITEM_QUALITY_NORMAL &&
                (proto->Class == ITEM_CLASS_ARMOR || proto->Class == ITEM_CLASS_WEAPON);
            if (!isGray && !isWhite)
            {
                return true;
            }

            // Profession tools stay in the bags even when they are white.
            if (IsProfessionTool(proto))
            {
                return true;
            }

            // Never sell something the bot may need for combat or quests.
            switch (proto->Class)
            {
            case ITEM_CLASS_PROJECTILE:
            case ITEM_CLASS_QUEST:
            case ITEM_CLASS_CONTAINER:
            case ITEM_CLASS_KEY:
                return true;
            default:
                break;
            }

            if (Creature* vendor = bot->GetMap()->GetAnyTypeCreature(vendorGuid))
            {
                bot->SetFacingToObject(vendor);
            }

            WorldPacket p;
            p << vendorGuid << item->GetObjectGuid() << uint32(item->GetCount());
            bot->GetSession()->HandleSellItemOpcode(p);
            ++sold;
            if (isWhite && whiteSold)
            {
                ++*whiteSold;
            }
            return true;
        }

        uint32 GetSoldCount() const { return sold; }

    private:
        Player* bot;
        ObjectGuid vendorGuid;
        uint32* whiteSold;
        uint32 sold;
    };

    // Resolve a candidate guid through the player's own interaction check.
    // This uses the map directly instead of the AI's cached creature list,
    // which may not contain the NPC the master clicked.
    static void CollectVendorCandidate(Player* bot, ObjectGuid guid,
        Creature** vendor, Creature** repairer, bool* sawUnreachableFlagged)
    {
        if (!guid || !bot->IsInWorld() || !bot->GetMap())
        {
            return;
        }

        Creature* raw = bot->GetMap()->GetAnyTypeCreature(guid);
        bool rawVendor = raw && raw->HasFlag(UNIT_NPC_FLAGS, UNIT_NPC_FLAG_VENDOR);
        bool rawRepairer = raw && raw->HasFlag(UNIT_NPC_FLAGS, UNIT_NPC_FLAG_REPAIR);

        Creature* creature = bot->GetNPCIfCanInteractWith(guid, 0);
        if (!creature)
        {
            if (rawVendor || rawRepairer)
            {
                *sawUnreachableFlagged = true;
            }
            return;
        }

        if (!*vendor && creature->HasFlag(UNIT_NPC_FLAGS, UNIT_NPC_FLAG_VENDOR))
        {
            *vendor = creature;
        }
        if (!*repairer && creature->HasFlag(UNIT_NPC_FLAGS, UNIT_NPC_FLAG_REPAIR))
        {
            *repairer = creature;
        }
    }

    // Free room for the chosen ammo in equipped quivers/ammo pouches. Partial
    // stacks of the same ammo count toward the room; slots holding other ammo
    // do not. Sets hasAmmoBag when a compatible ammo bag is equipped.
    static uint32 GetAmmoBagRoom(Player* bot, uint32 subClass, uint32 ammoId,
        uint32 stackSize, bool& hasAmmoBag)
    {
        hasAmmoBag = false;
        if (!bot || !stackSize)
        {
            return 0;
        }

        uint32 family = 0;
        if (subClass == ITEM_SUBCLASS_ARROW)
        {
            family = BAG_FAMILY_ARROWS;
        }
        else if (subClass == ITEM_SUBCLASS_BULLET)
        {
            family = BAG_FAMILY_BULLETS;
        }
        else
        {
            return 0;
        }

        uint32 room = 0;
        for (uint8 bagSlot = INVENTORY_SLOT_BAG_START; bagSlot < INVENTORY_SLOT_BAG_END; ++bagSlot)
        {
            Item* container = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, bagSlot);
            if (!container)
            {
                continue;
            }
            ItemPrototype const* bagProto = container->GetProto();
            if (!bagProto || bagProto->Class != ITEM_CLASS_QUIVER ||
                (bagProto->BagFamily & family) == 0)
            {
                continue;
            }

            hasAmmoBag = true;
            Bag* bag = (Bag*)container;
            for (uint8 slot = 0; slot < bag->GetBagSize(); ++slot)
            {
                Item* item = bag->GetItemByPos(slot);
                if (!item)
                {
                    room += stackSize;
                    continue;
                }
                ItemPrototype const* itemProto = item->GetProto();
                if (!itemProto || itemProto->ItemId != ammoId)
                {
                    continue;
                }
                uint32 count = item->GetCount();
                if (count < stackSize)
                {
                    room += stackSize - count;
                }
            }
        }
        return room;
    }
}

bool VendorAction::Execute(Event event)
{
    if (!bot || !bot->IsAlive() || !bot->IsInWorld())
    {
        return false;
    }

    Creature* vendor = NULL;
    Creature* repairer = NULL;
    bool sawUnreachableFlagged = false;

    // The gossip packet carries the NPC the master actually clicked. Prefer it,
    // then fall back to master's selection, then to the bot's nearest NPCs.
    CollectVendorCandidate(bot, event.getObject(), &vendor, &repairer, &sawUnreachableFlagged);

    if (GetMaster())
    {
        CollectVendorCandidate(bot, GetMaster()->GetSelectionGuid(), &vendor, &repairer, &sawUnreachableFlagged);
    }

    list<ObjectGuid> npcs = AI_VALUE(list<ObjectGuid>, "nearest npcs");
    for (list<ObjectGuid>::iterator i = npcs.begin(); i != npcs.end(); ++i)
    {
        CollectVendorCandidate(bot, *i, &vendor, &repairer, &sawUnreachableFlagged);
        if (vendor && repairer)
        {
            break;
        }
    }

    if (!vendor && !repairer)
    {
        if (sawUnreachableFlagged)
        {
            ai->TellMaster("Vendor: merchant or repair NPC found, but the bot is too far away. Move the bot closer.");
        }
        return false;
    }

    uint32 sold = 0, whiteSold = 0, equipped = 0, repairCost = 0, bought = 0;

    if (vendor)
    {
        bot->SetFacingToObject(vendor);
        sold = SellJunk(vendor, whiteSold, equipped);
        bought = RestockAmmo(vendor);
    }
    if (repairer)
    {
        repairCost = Repair(repairer);
    }

    if (!sold && !equipped && !repairCost && !bought)
    {
        ai->TellMaster("Vendor: nothing to equip, sell, repair or restock at this merchant.");
        return true;
    }

    ostringstream out;
    out << "Vendor run:";
    if (equipped)
    {
        out << " equipped " << equipped << " upgrade(s)";
    }
    if (sold)
    {
        out << " sold " << sold << " junk item(s)";
        if (whiteSold)
        {
            out << " (" << whiteSold << " white gear item(s))";
        }
    }
    if (repairCost)
    {
        out << " repair " << chat->formatMoney(repairCost);
    }
    if (bought)
    {
        out << " restocked " << bought << " ammo";
    }
    ai->TellMasterNoFacing(out.str());

    return true;
}

uint32 VendorAction::SellJunk(Creature* vendor, uint32& whiteSold, uint32& equipped)
{
    // Equip anything better from the bags first, using the same evaluator as ~gear.
    // Items that get equipped are no longer in the bags, so the sweep below can sell
    // the white gear the bot decided not to wear.
    if (!bot->IsInCombat() && !bot->IsNonMeleeSpellCasted(false))
    {
        GearEvaluator evaluator(ai);
        std::list<GearSwap> swaps;
        evaluator.Evaluate(swaps);

        for (std::list<GearSwap>::iterator i = swaps.begin(); i != swaps.end(); ++i)
        {
            GearSwap& swap = *i;
            if (!swap.autoSwap || !swap.to || !swap.to->GetProto() || swap.to->IsEquipped())
            {
                continue;
            }

            Item* item = swap.to;
            uint16 src = (uint16(item->GetBagSlot()) << 8) | item->GetSlot();
            uint16 dst = ((uint16)INVENTORY_SLOT_BAG_0 << 8) | swap.slot;
            bot->SwapItem(src, dst);

            Item* now = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, swap.slot);
            if (now == item || item->IsEquipped())
            {
                ++equipped;
                sLog.outString("playerbot vendor: %s equips %s (%s slot %u)",
                    bot->GetName(), item->GetProto()->Name1,
                    swap.from ? swap.from->GetProto()->Name1 : "-", uint32(swap.slot));
            }
        }
    }

    SellJunkVisitor visitor(bot, vendor->GetObjectGuid(), &whiteSold);
    IterateItems(&visitor);
    return visitor.GetSoldCount();
}

uint32 VendorAction::Repair(Creature* vendor)
{
    if (!vendor->HasFlag(UNIT_NPC_FLAGS, UNIT_NPC_FLAG_REPAIR))
    {
        return 0;
    }

    bot->SetFacingToObject(vendor);
    return bot->DurabilityRepairAll(true, 1.0f, false);
}

uint32 VendorAction::RestockAmmo(Creature* vendor)
{
    Item* ranged = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_RANGED);
    if (!ranged || !ranged->GetProto())
    {
        return 0;
    }

    uint32 subClass = 0;
    switch (ranged->GetProto()->SubClass)
    {
    case ITEM_SUBCLASS_WEAPON_BOW:
    case ITEM_SUBCLASS_WEAPON_CROSSBOW:
        subClass = ITEM_SUBCLASS_ARROW;
        break;
    case ITEM_SUBCLASS_WEAPON_GUN:
        subClass = ITEM_SUBCLASS_BULLET;
        break;
    default:
        return 0;
    }

    uint32 ammoId = bot->GetUInt32Value(PLAYER_AMMO_ID);
    ItemPrototype const* proto = ammoId ? sObjectMgr.GetItemPrototype(ammoId) : NULL;
    if (!proto || proto->Class != ITEM_CLASS_PROJECTILE || proto->SubClass != subClass)
    {
        ammoId = ai->SelectAmmoFromBags(subClass);
        if (ammoId)
        {
            bot->SetAmmo(ammoId);
        }
    }

    uint32 chosenId = 0;
    uint32 chosenBuyCount = 0;
    uint32 bestLevel = 0;
    bool preferCurrent = ammoId != 0;

    VendorItemData const* lists[2] = { vendor->GetVendorItems(), vendor->GetVendorTemplateItems() };
    for (uint32 listIndex = 0; listIndex < 2; ++listIndex)
    {
        VendorItemData const* items = lists[listIndex];
        if (!items)
        {
            continue;
        }

        for (uint32 slot = 0; slot < items->GetItemCount(); ++slot)
        {
            VendorItem const* entry = items->GetItem(slot);
            if (!entry || entry->ExtendedCost || entry->conditionId)
            {
                continue;
            }

            ItemPrototype const* itemProto = sObjectMgr.GetItemPrototype(entry->item);
            if (!itemProto || itemProto->Class != ITEM_CLASS_PROJECTILE || itemProto->SubClass != subClass)
            {
                continue;
            }
            if (itemProto->RequiredLevel > bot->getLevel())
            {
                continue;
            }
            if (bot->CanUseAmmo(entry->item) != EQUIP_ERR_OK)
            {
                continue;
            }

            if (preferCurrent && entry->item == ammoId)
            {
                chosenId = entry->item;
                chosenBuyCount = itemProto->BuyCount;
                bestLevel = 0xFFFFFFFE;
                continue;
            }

            if (itemProto->RequiredLevel > bestLevel ||
                (itemProto->RequiredLevel == bestLevel && entry->item > chosenId))
            {
                chosenId = entry->item;
                chosenBuyCount = itemProto->BuyCount;
                bestLevel = itemProto->RequiredLevel;
            }
        }
    }

    if (!chosenId || !chosenBuyCount)
    {
        return 0;
    }

    ItemPrototype const* chosenProto = sObjectMgr.GetItemPrototype(chosenId);
    uint32 stackSize = chosenProto ? chosenProto->GetMaxStackSize() : 0;
    if (!stackSize)
    {
        stackSize = chosenBuyCount;
    }

    bool hasAmmoBag = false;
    uint32 needed = GetAmmoBagRoom(bot, subClass, chosenId, stackSize, hasAmmoBag);

    // No quiver/ammo pouch: fill ten full stacks across the regular bags.
    if (!hasAmmoBag)
    {
        static const uint32 AMMO_BACKUP_STACKS = 10;
        uint32 target = AMMO_BACKUP_STACKS * stackSize;
        uint32 have = bot->GetItemCount(chosenId);
        needed = have < target ? target - have : 0;
    }

    if (!needed)
    {
        return 0;
    }

    uint32 units = needed / chosenBuyCount;
    if (needed % chosenBuyCount)
    {
        ++units;
    }
    if (units > 255)
    {
        units = 255;
    }
    if (!units)
    {
        units = 1;
    }

    if (!bot->BuyItemFromVendor(vendor->GetObjectGuid(), chosenId, uint8(units), NULL_BAG, NULL_SLOT))
    {
        return 0;
    }

    if (!ammoId)
    {
        bot->SetAmmo(chosenId);
    }

    return units * chosenBuyCount;
}
