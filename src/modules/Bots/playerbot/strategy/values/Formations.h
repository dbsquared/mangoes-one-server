#pragma once
#include "../Value.h"
#include "../../PlayerbotAIConfig.h"

namespace ai
{
    class Formation : public AiNamedObject
    {
    public:
        Formation(PlayerbotAI* ai, string name) : AiNamedObject (ai, name) {}

    public:
        virtual string GetTargetName() { return ""; }
        virtual WorldLocation GetLocation() { return NullLocation; }
        virtual float GetMaxDistance() { return sPlayerbotAIConfig.followDistance; }
        static WorldLocation NullLocation;
        static bool IsNullLocation(WorldLocation const& loc);

    protected:
        float GetFollowAngle();
    };

    class FollowFormation : public Formation
    {
    public:
        FollowFormation(PlayerbotAI* ai, string name) : Formation(ai, name) {}
    };

    class MoveFormation : public Formation
    {
    public:
        MoveFormation(PlayerbotAI* ai, string name) : Formation(ai, name) {}

    protected:
        WorldLocation MoveLine(vector<Player*> line, float diff, float cx, float cy, float cz, float orientation, float range);
        WorldLocation MoveSingleLine(vector<Player*> line, float diff, float cx, float cy, float cz, float orientation, float range);
    };

    class MoveAheadFormation : public MoveFormation
    {
    public:
        MoveAheadFormation(PlayerbotAI* ai, string name) : MoveFormation(ai, name) {}
        virtual WorldLocation GetLocation();
        virtual WorldLocation GetLocationInternal() { return NullLocation; }

    protected:
        /// True while the master is genuinely travelling, as opposed to merely holding a
        /// movement flag. Player::isMoving() reports the client's movement flags, which a
        /// standing player re-sends on heartbeats and camera turns; latching on those makes
        /// the formation point jump ahead and back every time the flag flickers.
        bool IsMasterTravelling(Player* master);

        float m_lastMasterX = 0.0f;   ///< Master position when travel was last evaluated.
        float m_lastMasterY = 0.0f;
        bool m_masterTravelling = false;
        uint32 m_masterTravelStreak = 0;   ///< Consecutive evaluations that saw a real stride.
    };

    class FormationValue : public ManualSetValue<Formation*>
    {
    public:
        FormationValue(PlayerbotAI* ai);
        ~FormationValue() { if (value) { delete value; value = NULL; } }
    };

    class SetFormationAction : public Action
    {
    public:
        SetFormationAction(PlayerbotAI* ai) : Action(ai, "set formation") {}
        virtual bool Execute(Event event);
    };
};

