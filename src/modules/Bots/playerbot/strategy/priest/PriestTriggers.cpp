#include "botpch.h"
#include "../../playerbot.h"
#include "PriestTriggers.h"
#include "PriestActions.h"
#include "../CCCheck.h"

using namespace ai;

bool PowerWordPainOnAttackerTrigger::IsActive()
{
    if (!DebuffOnAttackerTrigger::IsActive())
    {
        return false;
    }
    Unit* target = GetTarget();
    return target && IsAllowedDotTarget(ai, target);
}

bool PowerWordPainTrigger::IsActive()
{
    Unit* target = GetTarget();
    return DebuffTrigger::IsActive() && IsAllowedDotTarget(ai, target);
}

bool CrowdControlledCurrentTargetTrigger::IsActive()
{
    Unit* target = AI_VALUE(Unit*, "current target");
    return target && IsCrowdControlledUnit(target);
}

