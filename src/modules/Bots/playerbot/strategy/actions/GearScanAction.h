#pragma once

#include "../Action.h"
#include "InventoryAction.h"

namespace ai
{
    struct GearSwap;
    class GearEvaluator;

    /**
     * Gear re-evaluation: scans equipped items and bags and picks the best set for the spec.
     * Blue and below are swapped automatically; epics, set items and trinkets are only reported.
     */
    class GearScanAction : public InventoryAction
    {
    public:
        GearScanAction(PlayerbotAI* ai, string name = "gear scan") : InventoryAction(ai, name), replyTo(NULL) {}
        virtual bool Execute(Event event);

    private:
        void RunScan(bool manual);
        bool ApplySwap(GearSwap& swap);
        void TellSwap(GearSwap const& swap, GearEvaluator& evaluator, bool applied);
        uint32 Fingerprint();
        void Say(string const& text);

        Player* replyTo;    // who receives this report; on a manual command, the player who asked
    };
}
