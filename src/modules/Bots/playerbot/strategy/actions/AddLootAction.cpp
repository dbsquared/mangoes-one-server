#include "botpch.h"
#include "../../playerbot.h"
#include "AddLootAction.h"

#include "../../LootObjectStack.h"
#include "../../PlayerbotAIConfig.h"

#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "CellImpl.h"

using namespace ai;
using namespace MaNGOS;

using namespace ai;

bool AddLootAction::Execute(Event event)
{
    ObjectGuid guid = event.getObject();
    if (!guid)
    {
        return false;
    }

    return AI_VALUE(LootObjectStack*, "available loot")->Add(guid);
}

bool AddAllLootAction::Execute(Event event)
{
    bool added = false;

    list<ObjectGuid> gos = context->GetValue<list<ObjectGuid> >("nearest game objects")->Get();
    for (list<ObjectGuid>::iterator i = gos.begin(); i != gos.end(); i++)
    {
        added |= AddLoot(*i);
    }

    list<ObjectGuid> corpses = context->GetValue<list<ObjectGuid> >("nearest corpses")->Get();
    for (list<ObjectGuid>::iterator i = corpses.begin(); i != corpses.end(); i++)
    {
        added |= AddLoot(*i);
    }

    return added;
}

bool AddLootAction::isUseful()
{
    return AI_VALUE(uint8, "bag space") < 80;
}

bool AddAllLootAction::isUseful()
{
    return AI_VALUE(uint8, "bag space") < 80;
}

bool AddAllLootAction::AddLoot(ObjectGuid guid)
{
    // Same guard as gathering, applied to whatever the bot is about to walk off to.
    // Without it a following bot queued corpses anywhere within its scan range and left
    // the master behind to reach them.
    Player* master = ai->GetMaster();
    if (master && ai->HasStrategy("follow master", BOT_STATE_NON_COMBAT))
    {
        WorldObject* wo = LootObject(bot, guid).GetWorldObject(bot);
        if (wo && master->GetDistance2d(wo) > LOOTING_MASTER_RANGE)
        {
            return false;
        }

        // Master is busy looting: do not queue more, and drop what is already queued so an
        // in-flight "move to loot" does not carry the bot away mid-loot.
        if (master->GetLootGuid())
        {
            AI_VALUE(LootObjectStack*, "available loot")->Clear();
            return false;
        }
    }

    return AI_VALUE(LootObjectStack*, "available loot")->Add(guid);
}

bool AddGatheringLootAction::AddLoot(ObjectGuid guid)
{
    LootObject loot(bot, guid);

    WorldObject *wo = loot.GetWorldObject(bot);
    if (loot.IsEmpty() || !wo)
    {
        return false;
    }

    if (!bot->IsWithinLOSInMap(wo))
    {
        return false;
    }

    if (loot.skillId == SKILL_NONE)
    {
        return false;
    }

    if (!loot.IsLootPossible(bot))
    {
        return false;
    }

    if (bot->GetDistance2d(wo) > sPlayerbotAIConfig.tooCloseDistance)
    {
        list<Unit*> targets;
        MaNGOS::AnyUnfriendlyUnitInObjectRangeCheck u_check(bot, sPlayerbotAIConfig.lootDistance);
        MaNGOS::UnitListSearcher<MaNGOS::AnyUnfriendlyUnitInObjectRangeCheck> searcher(targets, u_check);
        Cell::VisitAllObjects(wo, searcher, sPlayerbotAIConfig.spellDistance);
        if (!targets.empty())
        {
            ostringstream out;
            out << "Kill that " << targets.front()->GetName() << " so I can loot freely";
            ai->TellMaster(out.str());
            return false;
        }
    }

    // NC gathering is a problem if you are supposed to be following
    Player* master = ai->GetMaster();
    if (master && ai->HasStrategy("follow master", BOT_STATE_NON_COMBAT))
    {
        // The old check measured how far the BOT is from the master, which says nothing
        // about the thing being gathered: a bot standing at the master's side passed it
        // for every node within 75 yd, then ran off to the far one. What matters is how far
        // the NODE is from the master, because that is how far the bot is about to go.
        float masterDist = bot->GetDistance(master);
        if (masterDist > sPlayerbotAIConfig.reactDistance / 2)
        {
            return false;
        }

        if (master->GetDistance2d(wo) > GATHERING_MASTER_RANGE)
        {
            return false;
        }

        // While the master is looting, do not start gathering: the bot would wander off
        // mid-loot and the master would lose it. Leave the node alone until the master is
        // done.
        if (master->GetLootGuid())
        {
            return false;
        }
    }

    return AddAllLootAction::AddLoot(guid);
}
