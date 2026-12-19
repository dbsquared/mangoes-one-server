#pragma once

#include "InventoryAction.h"

namespace ai
{
    /**
     * Runs the master's vendor visit for the bot: sell junk, repair gear and
     * restock projectiles. Triggered by the master's gossip packet (also
     * callable manually with ~vendor).
     */
    class VendorAction : public InventoryAction
    {
    public:
        VendorAction(PlayerbotAI* ai) : InventoryAction(ai, "vendor") {}
        virtual bool Execute(Event event);

    private:
        uint32 SellJunk(Creature* vendor, uint32& whiteSold, uint32& equipped);
        uint32 Repair(Creature* vendor);
        uint32 RestockAmmo(Creature* vendor);
    };
}
