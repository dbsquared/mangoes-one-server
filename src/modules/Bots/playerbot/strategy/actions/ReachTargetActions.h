#pragma once

#include "../Action.h"
#include "MovementActions.h"
#include "../../PlayerbotAIConfig.h"

namespace ai
{
    class ReachTargetAction : public MovementAction
    {
    public:
        ReachTargetAction(PlayerbotAI* ai, string name, float distance, string target = "current target") : MovementAction(ai, name)
        {
            this->distance = distance;
            this->target = target;
        }
        virtual bool Execute(Event event)
        {
            return MoveTo(AI_VALUE(Unit*, target), distance);
        }
        virtual bool isUseful()
        {
            return AI_VALUE2(float, "distance", target) > (distance + sPlayerbotAIConfig.contactDistance);
        }
        virtual string GetTargetName() { return target; }

    protected:
        float distance;
        string target;
    };

    class CastReachTargetSpellAction : public CastSpellAction
    {
    public:
        CastReachTargetSpellAction(PlayerbotAI* ai, string spell, float distance) : CastSpellAction(ai, spell)
        {
            this->distance = distance;
        }
        virtual bool isUseful()
        {
            return AI_VALUE2(float, "distance", "current target") > (distance + sPlayerbotAIConfig.contactDistance);
        }

    protected:
        float distance;
    };

    class ReachMeleeAction : public ReachTargetAction
    {
    public:
        ReachMeleeAction(PlayerbotAI* ai) : ReachTargetAction(ai, "reach melee", sPlayerbotAIConfig.meleeDistance, "current target") {}
    };

    class ReachSpellAction : public ReachTargetAction
    {
    public:
        ReachSpellAction(PlayerbotAI* ai, float distance = sPlayerbotAIConfig.spellDistance) : ReachTargetAction(ai, "reach spell", distance, "current target") {}
    };

    /**
     * @brief Walks to the party member that needs healing.
     *
     * Healing spells are cast on a party member, but the reach prerequisite of a
     * cast action used to be "reach spell", which walks to the current target -
     * the enemy being fought. A healer would therefore walk towards the enemy to
     * get in range of its ally, break the heal range, fail the heal and repeat.
     * This action closes the distance to the actual heal target instead.
     */
    class ReachPartyMemberToHealAction : public ReachTargetAction
    {
    public:
        ReachPartyMemberToHealAction(PlayerbotAI* ai, float distance = sPlayerbotAIConfig.spellDistance) :
            ReachTargetAction(ai, "reach party member to heal", distance, "party member to heal") {}
    };
}
