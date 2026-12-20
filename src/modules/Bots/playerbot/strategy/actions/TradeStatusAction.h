#pragma once

#include "../Action.h"
#include "InventoryAction.h"
#include "QueryItemUsageAction.h"

#include <set>

namespace ai
{
    class TradeStatusAction : public QueryItemUsageAction
    {
    public:
        TradeStatusAction(PlayerbotAI* ai) : QueryItemUsageAction(ai, "accept trade") {}
        virtual bool Execute(Event event);

        // True when the master has more use for the item than this bot:
        // profession materials / recipes the bot cannot use (it never learned
        // the profession, or already knows the recipe) and potions/scrolls its
        // class has no use for. 'reagents' is the set of item ids used as
        // reagents by spells the bot knows.
        bool ShouldGiveToMaster(Item* item, std::set<uint32> const& reagents) const;

    private:
        void BeginTrade();
        void OfferUnneededItems(Player* master);
        bool CheckTrade();
        int32 CalculateCost(TradeData* data, bool sell);
    };
}
