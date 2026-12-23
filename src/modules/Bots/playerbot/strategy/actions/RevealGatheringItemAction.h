#pragma once

#include "../Action.h"
#include "MovementActions.h"
#include "../values/LastMovementValue.h"

namespace ai
{
    class RevealGatheringItemAction : public Action {
    public:
        RevealGatheringItemAction(PlayerbotAI* ai) : Action(ai, "reveal gathering item") {}

        virtual bool Execute(Event event);
    };

    class ResourceReportAction : public Action {
    public:
        ResourceReportAction(PlayerbotAI* ai) : Action(ai, "resources") {}

        virtual bool Execute(Event event);
    };

}
