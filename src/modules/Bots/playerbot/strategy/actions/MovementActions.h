#pragma once

#include "../Action.h"
#include "../../PlayerbotAIConfig.h"

namespace ai
{
    class MovementAction : public Action {
    public:
        MovementAction(PlayerbotAI* ai, string name) : Action(ai, name)
        {
            bot = ai->GetBot();
        }

    protected:
        bool MoveNear(uint32 mapId, float x, float y, float z, float distance = sPlayerbotAIConfig.followDistance);
        bool MoveTo(uint32 mapId, float x, float y, float z);
        bool MoveTo(Unit* target, float distance = 0.0f);
        bool MoveNear(WorldObject* target, float distance = sPlayerbotAIConfig.followDistance);
        float GetFollowAngle();
        bool Follow(Unit* target, float distance = sPlayerbotAIConfig.followDistance);
        bool Follow(Unit* target, float distance, float angle);
        void WaitForReach(float distance);
        bool IsMovingAllowed(Unit* target);
        bool IsMovingAllowed(uint32 mapId, float x, float y, float z);
        bool IsMovingAllowed();
        bool Flee(Unit *target);

        /**
         * @brief Whether a movement that would break the bot's current cast is acceptable.
         *
         * While the bot is casting a spell with a cast time, movement normally cancels
         * the cast. Movement should only be allowed to cancel it when the cast is
         * already pointless (the target is out of the spell's real range, so the cast
         * would fail on completion anyway) or when the move is an emergency (fleeing).
         * Otherwise the bot keeps casting and skips the move for this tick.
         *
         * @param urgent True if the moving action is an emergency (e.g. flee/runaway).
         * @return True if the cast may be cancelled, false if the cast must be kept.
         */
        bool CanBreakCast(bool urgent = false);

    protected:
        Player* bot;
        /// Set while executing an emergency move (flee/runaway) so that
        /// CanBreakCast() lets it cancel an in-progress cast.
        bool urgentMove = false;

        /// Destination of the last MovePoint() this action issued, and whether one was
        /// ever issued. PointMovementGenerator is one-shot -- it pops itself on arrival --
        /// so "what is on the motion stack right now" cannot answer "am I already heading
        /// there": the stack reads IDLE while the bot is still short of the point, and the
        /// next tick re-issues MovePoint, whose Initialize() calls StopMoving() and kills
        /// the leg before it gets anywhere. Remembering our own last destination does.
        bool m_hasLastMoveDest = false;
        float m_lastMoveDestX = 0.0f;
        float m_lastMoveDestY = 0.0f;
        float m_lastMoveDestZ = 0.0f;
    };

    class FleeAction : public MovementAction
    {
    public:
        FleeAction(PlayerbotAI* ai, float distance = sPlayerbotAIConfig.spellDistance) : MovementAction(ai, "flee")
        {
            this->distance = distance;
        }

        virtual bool Execute(Event event);
        virtual bool isUseful();

    private:
        float distance;
    };


    class RunAwayAction : public MovementAction
    {
    public:
        RunAwayAction(PlayerbotAI* ai) : MovementAction(ai, "runaway") {}
        virtual bool Execute(Event event);
    };

    class MoveRandomAction : public MovementAction
    {
    public:
        MoveRandomAction(PlayerbotAI* ai) : MovementAction(ai, "move random") {}
        virtual bool Execute(Event event);
        virtual bool isPossible()
        {
            return MovementAction::isPossible() &&
                    AI_VALUE2(uint8, "health", "self target") > sPlayerbotAIConfig.mediumHealth &&
                    (!AI_VALUE2(uint8, "mana", "self target") || AI_VALUE2(uint8, "mana", "self target") > sPlayerbotAIConfig.mediumMana);
        }
    };

    class MoveToLootAction : public MovementAction
    {
    public:
        MoveToLootAction(PlayerbotAI* ai) : MovementAction(ai, "move to loot") {}
        virtual bool Execute(Event event);
    };

    class MoveOutOfEnemyContactAction : public MovementAction
    {
    public:
        MoveOutOfEnemyContactAction(PlayerbotAI* ai) : MovementAction(ai, "move out of enemy contact") {}
        virtual bool Execute(Event event);
        virtual bool isUseful();
    };

    class SetFacingTargetAction : public MovementAction
    {
    public:
        SetFacingTargetAction(PlayerbotAI* ai) : MovementAction(ai, "set facing") {}
        virtual bool Execute(Event event);
        virtual bool isUseful();
    };

}
