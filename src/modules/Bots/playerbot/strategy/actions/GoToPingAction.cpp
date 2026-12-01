#include "botpch.h"
#include "../../playerbot.h"
#include "GoToPingAction.h"
#include "../../PlayerbotAIConfig.h"

using namespace ai;

bool GoToPingAction::Execute(Event event)
{
    // MSG_MINIMAP_PING carries two floats: world X and world Y (no map id,
    // no Z). It is produced by shift+clicking the minimap and is forwarded
    // to the bot by PlayerbotMgr::HandleMasterIncomingPacket.
    WorldPacket p(event.getPacket());
    p.rpos(0);

    if (p.size() < 8)
    {
        return false;
    }

    float x, y;
    p >> x;
    p >> y;

    Map* map = bot->GetMap();
    if (!map)
    {
        return false;
    }

    // Resolve a walkable Z at the pinged location.
    float z = bot->GetPositionZ();
    if (!bot->IsUnderWater())
    {
        bot->UpdateGroundPositionZ(x, y, z);
    }

    const TerrainInfo* terrain = map->GetTerrain();
    if (terrain && (terrain->IsUnderWater(x, y, z) || terrain->IsInWater(x, y, z)))
    {
        ai->TellMaster("I can't reach the ping - it is under water");
        return false;
    }

    float ground = map->GetHeight(x, y, z + 0.5f);
    if (ground <= INVALID_HEIGHT)
    {
        ai->TellMaster("I can't reach the ping");
        return false;
    }

    // Drop any active combat/follow AI so the walk-to-point is not
    // immediately overridden by the follow strategy on the next tick.
    ai->Reset();
    ai->ChangeStrategy("-follow,-passive,+stay", BOT_STATE_NON_COMBAT);

    ostringstream out;
    out << "Moving to ping " << x << "," << y;
    ai->TellMasterNoFacing(out.str());

    // MoveTo performs the react-distance, map and crowd-control checks and
    // schedules the next AI tick so the movement is not cut short.
    bool moved = MoveTo(bot->GetMapId(), x, y, z + 0.5f);

    // Track this point movement so any later master chat command can cancel
    // it immediately instead of waiting for the old MovePoint to finish.
    ai->SetWalkingToPing(moved);
    return moved;
}
