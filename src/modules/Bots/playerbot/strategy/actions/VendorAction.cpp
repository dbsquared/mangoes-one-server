#include "botpch.h"
#include "../../playerbot.h"
#include "VendorAction.h"
#include "../ItemVisitors.h"

using namespace ai;

namespace
{
    class SellJunkVisitor : public IterateItemsVisitor
    {
    public:
        SellJunkVisitor(Player* bot, ObjectGuid vendorGuid) : bot(bot), vendorGuid(vendorGuid), sold(0) {}

        virtual bool Visit(Item* item)
        {
            ItemPrototype const* proto = item->GetProto();
            if (!proto || proto->Quality != ITEM_QUALITY_POOR)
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

            WorldPacket p;
            p << vendorGuid << item->GetObjectGuid() << uint32(item->GetCount());
            bot->GetSession()->HandleSellItemOpcode(p);
            ++sold;
            return true;
        }

        uint32 GetSoldCount() const { return sold; }

    private:
        Player* bot;
        ObjectGuid vendorGuid;
        uint32 sold;
    };
}

bool VendorAction::Execute(Event event)
{
    if (!bot || !bot->IsAlive())
    {
        return false;
    }

    ObjectGuid guid = event.getObject();
    Creature* vendor = guid ? ai->GetCreature(guid) : NULL;
    if (!vendor && GetMaster())
    {
        vendor = ai->GetCreature(GetMaster()->GetSelectionGuid());
    }
    if (!vendor)
    {
        return false;
    }

    bool isVendor = vendor->HasFlag(UNIT_NPC_FLAGS, UNIT_NPC_FLAG_VENDOR);
    bool isRepairer = vendor->HasFlag(UNIT_NPC_FLAGS, UNIT_NPC_FLAG_REPAIR);
    if (!isVendor && !isRepairer)
    {
        return false;
    }

    // Basic interaction sanity check (range, alive, taxi, etc.).
    if (!bot->GetNPCIfCanInteractWith(vendor->GetObjectGuid(), 0))
    {
        return false;
    }

    uint32 sold = 0, repairCost = 0, bought = 0;
    if (isVendor)
    {
        sold = SellJunk(vendor);
    }

    repairCost = Repair(vendor);

    if (isVendor)
    {
        bought = RestockAmmo(vendor);
    }

    if (!sold && !repairCost && !bought)
    {
        return false;
    }

    ostringstream out;
    out << "Vendor run:";
    if (sold)
    {
        out << " sold " << sold << " junk item(s)";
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

uint32 VendorAction::SellJunk(Creature* vendor)
{
    SellJunkVisitor visitor(bot, vendor->GetObjectGuid());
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
    static const uint32 AMMO_TARGET = 200;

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

    uint32 have = ammoId ? bot->GetItemCount(ammoId) : 0;
    if (have >= AMMO_TARGET)
    {
        return 0;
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

    uint32 needed = AMMO_TARGET - have;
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
