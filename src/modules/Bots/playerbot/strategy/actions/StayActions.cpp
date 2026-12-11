#include "botpch.h"
#include "../../playerbot.h"
#include "StayActions.h"
#include "../values/LastMovementValue.h"

using namespace ai;

void StayActionBase::Stay()
{
    AI_VALUE(LastMovement&, "last movement").Set(NULL);

    MotionMaster &mm = *bot->GetMotionMaster();
    if (mm.GetCurrentMovementGeneratorType() == FLIGHT_MOTION_TYPE || bot->IsFlying())
    {
        return;
    }

    mm.Clear();
    bot->InterruptMoving();
    bot->clearUnitState(UNIT_STAT_CHASE);
    bot->clearUnitState(UNIT_STAT_FOLLOW);

    if (!bot->IsStandState())
    {
        bot->SetStandState(UNIT_STAND_STATE_STAND);
    }
}

bool StayAction::Execute(Event event)
{
    Stay();

    return true;
}

bool StayAction::isUseful()
{
    // Deliberately true while moving. "Stay" is an order to hold position, so a bot that
    // has already been sent somewhere has to be able to stop -- gating this on "not
    // moving" meant the bot could never stop once anything had set it in motion: stay
    // went useless, follow kept pulling, and it paced back and forth indefinitely.
    // Stay() itself is a no-op when there is nothing to stop.
    return true;
}
