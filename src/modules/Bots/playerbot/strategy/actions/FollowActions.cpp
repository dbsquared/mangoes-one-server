#include "botpch.h"
#include "../../playerbot.h"
#include "FollowActions.h"
#include "../../PlayerbotAIConfig.h"
#include "../values/Formations.h"

using namespace ai;


bool FollowAction::Execute(Event event)
{
    Formation* formation = AI_VALUE(Formation*, "formation");
    string target = formation->GetTargetName();
    bool moved = false;
    if (!target.empty())
    {
        moved = Follow(AI_VALUE(Unit*, target));
        if (moved)
        {
            ai->SetNextCheckDelay(sPlayerbotAIConfig.reactDelay);
        }
    }
    else
    {
        WorldLocation loc = formation->GetLocation();
        if (Formation::IsNullLocation(loc) || loc.mapid == -1)
        {
            return false;
        }

        // MoveTo() already scheduled the next check through WaitForReach(), scaled to how
        // far the point is. Overriding that with reactDelay re-runs follow every 100ms,
        // which is what kept re-issuing the same MovePoint and restarting the leg.
        moved = MoveTo(loc.mapid, loc.coord_x, loc.coord_y, loc.coord_z);
    }

    return moved;
}

bool FollowAction::isUseful()
{
    Formation* formation = AI_VALUE(Formation*, "formation");
    float distance = 0;
    string target = formation->GetTargetName();

    if (!target.empty())
    {
        distance = AI_VALUE2(float, "distance", target);
    }
    else
    {
        WorldLocation loc = formation->GetLocation();
        if (Formation::IsNullLocation(loc) || bot->GetMapId() != loc.mapid)
        {
            return false;
        }

        distance = bot->GetDistance2d(loc.coord_x, loc.coord_y);
    }

    // The formation's own max distance, plus the same contact slack MoveTo() uses to
    // decide it has arrived. Without the slack a bot that settles at 1.49996 against a
    // 1.5 threshold flips between "close enough" and "too far" on every tiny nudge.
    bool useful = distance > formation->GetMaxDistance() + sPlayerbotAIConfig.contactDistance &&
            !AI_VALUE(bool, "can loot");


    return useful;
}

