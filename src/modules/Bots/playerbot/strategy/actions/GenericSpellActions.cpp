#include "botpch.h"
#include "../../playerbot.h"
#include "GenericActions.h"

using namespace ai;

bool CastSpellAction::Execute(Event event)
{
    return ai->CastSpell(spell, GetTarget());
}

bool CastSpellAction::isPossible()
{
    // Allow the same contactDistance tolerance that reach spell uses as its
    // "close enough, stop walking" threshold. Without it the two thresholds
    // differ by contactDistance: reach spell stops moving at
    // spellDistance + contactDistance while casting still requires
    // spellDistance, leaving a band where the bot neither walks closer nor
    // casts, and it oscillates in place as the target drifts.
    if (AI_VALUE2(float, "distance", GetTargetName()) > range + sPlayerbotAIConfig.contactDistance)
    {
        return false;
    }
    uint32 spellId = AI_VALUE2(uint32, "spell id", spell);
    if (spellId)
    {
        const SpellEntry* spellInfo = sSpellStore.LookupEntry(spellId);
        if (spellInfo && IsAutoRepeatRangedSpell(spellInfo))
        {
            Spell* currentAutoRepeat = bot->GetCurrentSpell(CURRENT_AUTOREPEAT_SPELL);
            if (currentAutoRepeat && currentAutoRepeat->m_spellInfo->ID == spellId)
            {
                return false; // Already casting this autorepeat spell
            }
        }
    }
    return ai->CanCastSpell(spell, GetTarget());
}

bool CastSpellAction::isUseful()
{
    return GetTarget() && AI_VALUE2(bool, "spell cast useful", spell);
}

bool CastAuraSpellAction::isUseful()
{
    return CastSpellAction::isUseful() && !ai->HasAura(spell, GetTarget());
}

bool CastEnchantItemAction::isPossible()
{
    if (!CastSpellAction::isPossible())
    {
        return false;
    }

    uint32 spellId = AI_VALUE2(uint32, "spell id", spell);
    return spellId && AI_VALUE2(Item*, "item for spell", spellId);
}

bool CastHealingSpellAction::isUseful()
{
    return CastAuraSpellAction::isUseful() && AI_VALUE2(uint8, "health", GetTargetName()) < (100 - estAmount);
}

bool CastAoeHealSpellAction::isUseful()
{
    return CastSpellAction::isUseful() && AI_VALUE2(uint8, "aoe heal", "medium") > 0;
}


Value<Unit*>* CurePartyMemberAction::GetTargetValue()
{
    return context->GetValue<Unit*>("party member to dispel", dispelType);
}

Value<Unit*>* BuffOnPartyAction::GetTargetValue()
{
    return context->GetValue<Unit*>("party member without aura", spell);
}
