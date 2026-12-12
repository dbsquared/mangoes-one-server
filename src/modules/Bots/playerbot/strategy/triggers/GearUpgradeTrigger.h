#pragma once

#include "../Trigger.h"

namespace ai
{
    /**
     * Periodic gear re-check, every 10 seconds; the action drops it unless the bags changed.
     */
    class GearUpgradeTrigger : public Trigger
    {
    public:
        GearUpgradeTrigger(PlayerbotAI* ai) : Trigger(ai, "gear upgrade", 10) {}
        virtual bool IsActive() { return true; }
    };
}
