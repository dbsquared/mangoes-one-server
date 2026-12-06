#pragma once

#include "../Action.h"
#include "MovementActions.h"

namespace ai
{
    // Moves the bot to the world coordinates carried by a MSG_MINIMAP_PING
    // packet sent by its master (shift+click on the minimap).
    class GoToPingAction : public MovementAction {
    public:
        GoToPingAction(PlayerbotAI* ai) : MovementAction(ai, "go to ping") {}
        virtual bool Execute(Event event);
    };
}
