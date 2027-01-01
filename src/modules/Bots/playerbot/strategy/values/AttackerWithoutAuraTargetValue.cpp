#include "botpch.h"
#include "../../playerbot.h"
#include "AttackerWithoutAuraTargetValue.h"
#include "../../PlayerbotAIConfig.h"
#include "../CCCheck.h"

using namespace ai;

Unit* AttackerWithoutAuraTargetValue::Calculate()
{
    list<ObjectGuid> attackers = ai->GetAiObjectContext()->GetValue<list<ObjectGuid> >("attackers")->Get();
    Unit* target = ai->GetAiObjectContext()->GetValue<Unit*>("current target")->Get();
    for (list<ObjectGuid>::iterator i = attackers.begin(); i != attackers.end(); ++i)
    {
        Unit* unit = ai->GetUnit(*i);
        if (!unit || unit == target || IsCrowdControlledUnit(unit))
        {
            continue;
        }

        // Multi-DoT (on-attacker) spells follow the global DoT whitelist too.
        uint32 spellId = ai->GetAiObjectContext()->GetValue<uint32>("spell id", qualifier)->Get();
        SpellEntry const* spellInfo = spellId ? sSpellStore.LookupEntry(spellId) : NULL;
        if (IsRestrictedDotSpell(spellInfo) && !IsAllowedDotTarget(ai, unit))
        {
            continue;
        }

        if (bot->GetDistance(unit) > sPlayerbotAIConfig.spellDistance)
        {
            continue;
        }

        if (!ai->HasAura(qualifier, unit))
        {
            return unit;
        }
    }

    return NULL;
}
