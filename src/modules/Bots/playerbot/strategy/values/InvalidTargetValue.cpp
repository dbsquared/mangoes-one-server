#include "botpch.h"
#include "../../playerbot.h"
#include "InvalidTargetValue.h"
#include "../../PlayerbotAIConfig.h"

using namespace ai;

bool InvalidTargetValue::Calculate()
{
    Unit* target = AI_VALUE(Unit*, qualifier);
    if (qualifier != "current target")
    {
        return !target;
    }

    // Distance check: a target that is merely out of spell range is NOT an
    // invalid target. Dropping the target for being far flips the bot back to
    // NON_COMBAT (ChangeEngine -> InterruptSpell), while "dps assist" in the
    // non-combat engine immediately re-acquires the same target from the
    // threat list (target selection has no distance cap). The two states then
    // ping-pong every tick, each switch interrupting any cast in progress.
    // The distance here only has to drop targets the bot cannot travel to at
    // all, so use the movement limit (reactDistance) instead of the
    // perception/casting range (sightDistance). Approaching a distant but
    // otherwise valid target is the job of the "reach spell"/"reach melee"
    // actions, not of "drop target".
    bool invalid = !target ||
            target->GetMapId() != bot->GetMapId() ||
            target->IsDead() ||
            target->IsPolymorphed() ||
            target->IsCharmed() ||
            target->IsFeared() ||
            target->hasUnitState(UNIT_STAT_ISOLATED) ||
            target->IsFriendlyTo(bot) ||
            !bot->IsWithinDistInMap(target, sPlayerbotAIConfig.reactDistance) ||
            !bot->IsWithinLOSInMap(target);

    // Hysteresis: a single tick of invalid is almost always transient. The
    // "invalid target" trigger calls drop target, which (together with
    // ChangeEngine -> ReInitCurrentEngine) calls InterruptSpell(). A cast that
    // just started is therefore cancelled before SMSG_SPELL_GO; for a hunter
    // this means every Auto Shot is started but never lands. Require the
    // condition to survive two consecutive checks (default interval is 1s)
    // before acting on it.
    if (!invalid)
    {
        invalidSince = 0;
        return false;
    }

    time_t now = time(0);
    if (!invalidSince)
    {
        invalidSince = now;
        return false;
    }

    return now - invalidSince >= 1;
}
