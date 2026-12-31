#include "botpch.h"
#include "../../playerbot.h"
#include "PriestActions.h"
#include "../CCCheck.h"

using namespace ai;

bool CastHolyNovaAction::isUseful()
{
    // Holy Nova is centered on the priest; do not cast it into nearby CC.
    return PriestOffensiveSpellAction<CastSpellAction>::isUseful() &&
        !ai->HasAura("shadowform", AI_VALUE(Unit*, "self target")) &&
        !HasCrowdControlledUnitNearby(ai, 10.0f);
}

bool CastHolyFireAction::isUseful()
{
    return PriestOffensiveSpellAction<CastSpellAction>::isUseful() &&
        !ai->HasAura("shadowform", AI_VALUE(Unit*, "self target"));
}

bool CastSmiteAction::isUseful()
{
    return PriestOffensiveSpellAction<CastSpellAction>::isUseful() &&
        !ai->HasAura("shadowform", AI_VALUE(Unit*, "self target"));
}

bool CastPowerWordPainAction::IsValidPriestTarget(Unit* target)
{
    // Pain on the active target only, and never on a CC'd enemy.
    return PriestOffensiveSpellAction<CastDebuffSpellAction>::IsValidPriestTarget(target) &&
        IsActiveEngagedTarget(ai, target);
}

bool CastPowerWordPainOnAttackerAction::IsValidPriestTarget(Unit* target)
{
    // Multi-DoT (AOE) Pain on engaged attackers, never on CC'd enemies.
    return PriestOffensiveSpellAction<CastDebuffSpellOnAttackerAction>::IsValidPriestTarget(target) &&
        IsActiveEngagedTarget(ai, target);
}

bool DropCrowdControlledTargetAction::Execute(Event event)
{
    Unit* target = AI_VALUE(Unit*, "current target");
    if (target && IsCrowdControlledUnit(target))
    {
        // Stop melee swings and the wand auto-repeat immediately:
        // PlayerbotAI::InterruptSpell() skips CURRENT_AUTOREPEAT_SPELL and channeled spells.
        bot->AttackStop();
        bot->InterruptSpell(CURRENT_AUTOREPEAT_SPELL);
        bot->InterruptSpell(CURRENT_CHANNELED_SPELL);
        ai->InterruptSpell();
        context->GetValue<Unit*>("current target")->Set(NULL);
        bot->SetSelectionGuid(ObjectGuid());
    }
    return true;
}


NextAction** CastAbolishDiseaseAction::getAlternatives()
{
    return NextAction::merge(NextAction::array(0, new NextAction("cure disease"), NULL), CastSpellAction::getAlternatives());
}

NextAction** CastAbolishDiseaseOnPartyAction::getAlternatives()
{
    return NextAction::merge(NextAction::array(0, new NextAction("cure disease on party"), NULL), CastSpellAction::getAlternatives());
}

