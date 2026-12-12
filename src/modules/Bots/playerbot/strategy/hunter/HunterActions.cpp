#include "botpch.h"
#include "../../playerbot.h"
#include "../actions/GenericActions.h"
#include "HunterActions.h"

using namespace ai;

bool CastSerpentStingAction::isUseful()
{
    return AI_VALUE2(uint8, "health", "current target") > 50;
}

bool CastViperStingAction::isUseful()
{
    return AI_VALUE2(uint8, "mana", "self target") < 50 && AI_VALUE2(uint8, "mana", "current target") >= 30;
}

bool CastAspectOfTheCheetahAction::isUseful()
{
    return !ai->HasAnyAuraOf(GetTarget(), "aspect of the cheetah", "aspect of the pack", NULL);
}

Value<Unit*>* CastFreezingTrap::GetTargetValue()
{
    return context->GetValue<Unit*>("cc target", "freezing trap");
}

namespace
{
    /// First living tank in the bot's group, or NULL.
    Player* FindGroupTank(Player* bot, PlayerbotAI* ai)
    {
        Group* group = bot->GetGroup();
        if (!group)
        {
            return NULL;
        }

        Group::MemberSlotList const& slots = group->GetMemberSlots();
        for (Group::member_citerator itr = slots.begin(); itr != slots.end(); ++itr)
        {
            Player* member = sObjectMgr.GetPlayer(itr->guid);
            if (!member || member == bot || !member->IsAlive())
            {
                continue;
            }

            if (ai->IsTank(member))
            {
                return member;
            }
        }

        return NULL;
    }
}

bool HunterBreakAwayAction::isUseful()
{
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target || !target->IsAlive())
    {
        return false;
    }

    return AI_VALUE2(float, "distance", "current target") < sPlayerbotAIConfig.minShootDistance;
}

bool HunterBreakAwayAction::Execute(Event event)
{
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target || !target->IsAlive())
    {
        return false;
    }

    Player* tank = FindGroupTank(bot, ai);
    bool chasingMe = (target->getVictim() == bot);

    if (chasingMe)
    {
        // Running away here would kite the mob through the group, so shed
        // threat instead. Order: misdirection -> feign death -> go to tank.
        if (tank && bot->HasSpell(34477) && !bot->HasSpellCooldown(34477))
        {
            if (ai->CastSpell(34477, tank))
            {
                ai->TellMaster("Misdirecting to the tank.");
                return true;
            }
        }

        if (bot->HasSpell(5384) && !bot->HasSpellCooldown(5384))
        {
            if (ai->CastSpell(5384, bot))
            {
                ai->TellMaster("Feigning death to drop aggro.");
                return true;
            }
        }

        // No misdirection and no feign death yet: walk to the tank so it can
        // pick the mob up, and let the master know once.
        if (tank)
        {
            ai->TellMaster("No way to shed aggro - falling back to the tank.");
            return MoveNear(tank, sPlayerbotAIConfig.followDistance);
        }

        // No tank in the group: the pet is the only taunt available.
        Pet* pet = bot->GetPet();
        if (pet && pet->IsAlive() && pet->HasSpell(2649) && !pet->HasSpellCooldown(2649))
        {
            pet->CastSpell(target, 2649, false);
            return true;
        }

        // Nothing else: step back to the minimum distance rather than stand
        // in melee. The min-distance gate in CastSpellAction stops the shot
        // until it is far enough away.
    }

    // Either the tank holds the target, or there is nothing to shed: back off
    // along the target->bot line to just outside the minimum distance.
    float angle = target->GetAngle(bot);
    float keep = sPlayerbotAIConfig.minShootDistance + 3.0f;
    float x = target->GetPositionX() + cos(angle) * keep;
    float y = target->GetPositionY() + sin(angle) * keep;
    float z = bot->GetPositionZ();

    return MoveTo(bot->GetMapId(), x, y, z);
}

bool FeedPetAction::Execute(Event event)
{
    Pet* pet = bot->GetPet();
    if (pet && pet->getPetType() == HUNTER_PET && pet->GetHappinessState() != HAPPY)
    {
        pet->SetPower(POWER_HAPPINESS, HAPPINESS_LEVEL_SIZE * 2);
    }

    return true;
}
