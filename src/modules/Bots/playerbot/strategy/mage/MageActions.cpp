#include "botpch.h"
#include "../../playerbot.h"
#include "MageActions.h"
#include "../CCCheck.h"

using namespace ai;

Value<Unit*>* CastPolymorphAction::GetTargetValue()
{
    return context->GetValue<Unit*>("cc target", getName());
}

bool CastPolymorphAction::IsValidPolymorphTarget(Unit* target)
{
    return target && !target->IsDead() &&
        !IsCrowdControlledUnit(target) &&
        !HasDamageOverTimeAura(target) &&
        !IsSkullMarked(bot, target) &&
        !HasAuraBySpellName(target, "hunter's mark");
}

bool CastPolymorphAction::isPossible()
{
    Unit* target = GetTarget();
    if (!IsValidPolymorphTarget(target))
    {
        return false;
    }

    // CastBuffSpellAction::GetTargetName() is "self target", so check the real
    // cc target's distance here instead of a zero self-distance.
    if (bot->GetDistance(target) > range)
    {
        return false;
    }

    return ai->CanCastSpell(spell, target);
}

bool CastPolymorphAction::isUseful()
{
    Unit* target = GetTarget();
    if (!IsValidPolymorphTarget(target))
    {
        return false;
    }

    return CastAuraSpellAction::isUseful();
}

bool CastPolymorphAction::Execute(Event event)
{
    Unit* target = GetTarget();
    if (!IsValidPolymorphTarget(target))
    {
        return false;
    }

    // Mark the chosen sheep target with Star (raid target icon slot 0).
    Group* group = bot->GetGroup();
    if (group && group->GetTargetIcon(0) != target->GetObjectGuid())
    {
        group->SetTargetIcon(0, target->GetObjectGuid());
    }

    return ai->CastSpell(spell, target);
}

bool ai::ShouldClearPolymorphMarker(PlayerbotAI* ai)
{
    Player* bot = ai->GetBot();
    Group* group = bot->GetGroup();
    if (!group)
    {
        return false;
    }

    ObjectGuid starGuid = group->GetTargetIcon(0);
    if (starGuid.IsEmpty())
    {
        return false;
    }

    // A polymorph cast is in flight: the star was just placed for it.
    uint32 polymorphId = ai->GetAiObjectContext()->GetValue<uint32>("spell id", "polymorph")->Get();
    Spell* current = bot->GetCurrentSpell(CURRENT_GENERIC_SPELL);
    if (polymorphId && current && current->m_spellInfo && current->m_spellInfo->ID == polymorphId)
    {
        return false;
    }

    Unit* target = ai->GetUnit(starGuid);
    if (!target || target->IsDead())
    {
        return true;
    }

    // Marked as the kill target (skull), marked by Hunter's Mark, or already
    // carrying a DoT: control is pointless, release star so everyone can attack.
    if (IsSkullMarked(bot, target) ||
        HasAuraBySpellName(target, "hunter's mark") ||
        HasDamageOverTimeAura(target))
    {
        return true;
    }

    // Sheep (or other CC) has ended: release the marker so others can attack.
    if (!IsCrowdControlledUnit(target))
    {
        return true;
    }

    // Still controlled, but if nothing else is engaged the control is no longer
    // needed; clear the star so the party is free to attack the remaining mob.
    uint8 attackers = ai->GetAiObjectContext()->GetValue<uint8>("attacker count")->Get();
    return attackers == 0;
}

bool ClearPolymorphMarkerAction::Execute(Event event)
{
    if (!ShouldClearPolymorphMarker(ai))
    {
        return true;
    }

    Group* group = bot->GetGroup();
    if (group && !group->GetTargetIcon(0).IsEmpty())
    {
        group->SetTargetIcon(0, ObjectGuid());
    }
    return true;
}
