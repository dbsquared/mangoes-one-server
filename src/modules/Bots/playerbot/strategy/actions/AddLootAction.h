#pragma once

#include "../Action.h"

namespace ai
{
    /// How far from the master a node may be for a following bot to gather it. The old code
    /// only bounded the bot-to-master distance, so a bot at the master's side accepted nodes
    /// up to reactDistance/2 (75 yd) away and then ran off across the zone to reach them.
    const float GATHERING_MASTER_RANGE = 15.0f;

    /// Same idea for plain looting (corpses, chests): a following bot should not wander
    /// further than this from the master to pick something up.
    const float LOOTING_MASTER_RANGE = 20.0f;

    class AddLootAction : public Action {
    public:
        AddLootAction(PlayerbotAI* ai) : Action(ai, "add loot") {}
        virtual bool Execute(Event event);
        virtual bool isUseful();
    };

    class AddAllLootAction : public Action {
    public:
        AddAllLootAction(PlayerbotAI* ai, string name = "add all loot") : Action(ai, name) {}
        virtual bool Execute(Event event);
        virtual bool isUseful();

    protected:
        virtual bool AddLoot(ObjectGuid guid);
    };

    class AddGatheringLootAction : public AddAllLootAction {
    public:
        AddGatheringLootAction(PlayerbotAI* ai) : AddAllLootAction(ai, "add gathering loot") {}

    protected:
        virtual bool AddLoot(ObjectGuid guid);
    };

}
