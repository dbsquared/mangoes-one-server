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
    float dist = AI_VALUE2(float, "distance", GetTargetName());
    if (dist > range)
    {
        return false;
    }

    // Ranged auto-repeat spells must also respect a minimum distance.
    // The server does not enforce one: Auto Shot's SpellRange (114) has
    // RangeMin 0, so casting point-blank succeeds and the bot effectively
    // cheats the classic dead zone. Refuse the cast while inside it; the
    // hunter strategy then backs off or sheds aggro instead.
    if (sPlayerbotAIConfig.minShootDistance > 0.0f && dist < sPlayerbotAIConfig.minShootDistance)
    {
        uint32 minSpellId = AI_VALUE2(uint32, "spell id", spell);
        const SpellEntry* minInfo = minSpellId ? sSpellStore.LookupEntry(minSpellId) : NULL;
        if (minInfo && IsAutoRepeatRangedSpell(minInfo))
        {
            return false;
        }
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
