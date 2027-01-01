#include "botpch.h"
#include "../../playerbot.h"
#include "AttackAction.h"
#include "MovementGenerator.h"
#include "CreatureAI.h"
#include "../../LootObjectStack.h"
#include "../CCCheck.h"

using namespace ai;

bool AttackAction::Execute(Event event)
{
    Unit* target = GetTarget();

    if (!target)
    {
        return false;
    }

    return Attack(target);
}

bool AttackMyTargetAction::Execute(Event event)
{
    Player* master = GetMaster();
    if (!master)
    {
        return false;
    }

    ObjectGuid guid = master->GetSelectionGuid();
    if (!guid)
    {
        if (verbose) ai->TellMaster("You have no target");
        {
            return false;
        }
    }

    Unit* target = ai->GetUnit(guid);

    if (target)
    {
        // Remember the master's ~attack target: DoT skills are only allowed on
        // this target, Hunter's Mark targets and skull-marked targets.
        SetAttackCommandTarget(bot, target->GetObjectGuid());
    }

    // Player typed ~attack on the star-marked polymorph target: release the
    // star so the whole party is free to attack it.
    Group* group = bot->GetGroup();
    if (target && group && group->GetTargetIcon(0) == target->GetObjectGuid())
    {
        group->SetTargetIcon(0, ObjectGuid());
    }

    return Attack(target);
}

bool AttackAction::Attack(Unit* target)
{
    // Priests must never start melee/auto attacks on CC'd targets (mage sheep,
    // sap, fear, banish, roots, etc.), including via dps/tank assist.
    if (target && bot->getClass() == CLASS_PRIEST && IsCrowdControlledUnit(target))
    {
        return false;
    }

    MotionMaster &mm = *bot->GetMotionMaster();
    if (mm.GetCurrentMovementGeneratorType() == FLIGHT_MOTION_TYPE || bot->IsTaxiFlying())
    {
        if (verbose) ai->TellMaster("I cannot attack in flight");
        {
            return false;
        }
    }

    if (!target)
    {
        if (verbose) ai->TellMaster("I have no target");
        {
            return false;
        }
    }

    ostringstream msg;
    msg << target->GetName();
    if (bot->IsFriendlyTo(target))
    {
        msg << " is friendly to me";
        if (verbose) ai->TellMaster(msg.str());
        {
            return false;
        }
    }
    if (!bot->IsWithinLOSInMap(target))
    {
        msg << " is not on my sight";
        if (verbose) ai->TellMaster(msg.str());
        {
            return false;
        }
    }
    if (target->IsDead())
    {
        msg << " is dead";
        if (verbose) ai->TellMaster(msg.str());
        {
            return false;
        }
    }

    if (bot->IsMounted())
    {
        WorldPacket emptyPacket;
        bot->GetSession()->HandleCancelMountAuraOpcode(emptyPacket);
    }

    ObjectGuid guid = target->GetObjectGuid();
    bot->SetSelectionGuid(target->GetObjectGuid());

    Unit* oldTarget = context->GetValue<Unit*>("current target")->Get();
    context->GetValue<Unit*>("old target")->Set(oldTarget);

    context->GetValue<Unit*>("current target")->Set(target);
    context->GetValue<LootObjectStack*>("available loot")->Get()->Add(guid);

    Pet* pet = bot->GetPet();
    if (pet)
    {
        CreatureAI* creatureAI = ((Creature*)pet)->AI();
        if (creatureAI)
        {
            creatureAI->AttackStart(target);
        }
    }

    // Only a bot that can actually swing should start a melee autoattack.
    // A hunter (or any other ranged bot) used to open one from 20+ yards away:
    // that sends SMSG_ATTACKSTART, sets UNIT_STAT_MELEE_ATTACKING and makes the
    // client flip to the melee weapon model while the bot is really shooting --
    // the "it just keeps swapping weapons" symptom. Melee bots are unaffected
    // (IsRanged() is false for them), and a ranged bot that really is within
    // melee reach still gets its melee attack.
    bool melee = !ai->IsRanged(bot) || bot->GetDistance(target) <= ATTACK_DISTANCE;
    bot->Attack(target, melee);
    ai->ChangeEngine(BOT_STATE_COMBAT);
    return true;
}

bool AttackDuelOpponentAction::isUseful()
{
    return AI_VALUE(Unit*, "duel target");
}

bool AttackDuelOpponentAction::Execute(Event event)
{
    return Attack(AI_VALUE(Unit*, "duel target"));
}
