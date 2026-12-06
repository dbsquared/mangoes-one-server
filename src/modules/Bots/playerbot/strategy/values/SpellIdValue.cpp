#include "botpch.h"
#include "../../playerbot.h"
#include "SpellIdValue.h"
#include "../../PlayerbotAIConfig.h"

using namespace ai;

// The default check interval of 1 second is too aggressive for this value.
// CalculatedValue::Get() treats any interval below 2 as "recalculate on every
// second boundary", and one instance exists per distinct spell name a bot's
// strategies reference. Each recalculation walks the bot's entire spell map,
// so the cost scales with (bot count x spell name count x spell book size).
// Five seconds keeps the result responsive to spell book changes while
// removing most of the repeated work.
SpellIdValue::SpellIdValue(PlayerbotAI* ai) :
        CalculatedValue<uint32>(ai, "spell id", 5)
{
    // CalculatedValue seeds lastCheckTime with (now - rand() % checkInterval),
    // which for any interval >= 2 is less than the interval itself. On the
    // first Get() the cache check would fail and the default-constructed 0
    // would be returned, making the bot believe the spell does not exist.
    // Force that first read to perform the real calculation.
    lastCheckTime = 0;
}

uint32 SpellIdValue::Calculate()
{
    string namepart = qualifier;
    ItemIds itemIds = ChatHelper::parseItems(namepart);

    PlayerbotChatHandler handler(bot);
    uint32 extractedSpellId = handler.extractSpellId(namepart);
    if (extractedSpellId)
    {
        const SpellEntry* pSpellInfo = sSpellStore.LookupEntry(extractedSpellId);
        if (pSpellInfo) namepart = pSpellInfo->Name_lang[0];
    }

    wstring wnamepart;

    if (!Utf8toWStr(namepart, wnamepart))
    {
        return 0;
    }

    wstrToLower(wnamepart);
    char firstSymbol = tolower(namepart[0]);
    int spellLength = wnamepart.length();

    int loc = bot->GetSession()->GetSessionDbcLocale();

    uint32 foundSpellId = 0;
    bool foundMatchUsesNoReagents = false;

    for (PlayerSpellMap::iterator itr = bot->GetSpellMap().begin(); itr != bot->GetSpellMap().end(); ++itr)
    {
        uint32 spellId = itr->first;

        if (itr->second.state == PLAYERSPELL_REMOVED || itr->second.disabled || IsPassiveSpell(spellId))
        {
            continue;
        }

        const SpellEntry* pSpellInfo = sSpellStore.LookupEntry(spellId);
        if (!pSpellInfo)
        {
            continue;
        }

        if (pSpellInfo->Effect[0] == SPELL_EFFECT_LEARN_SPELL)
        {
            continue;
        }

        bool useByItem = false;
        for (int i = 0; i < 3; ++i)
        {
            if (pSpellInfo->Effect[i] == SPELL_EFFECT_CREATE_ITEM && itemIds.find(pSpellInfo->EffectItemType[i]) != itemIds.end())
            {
                useByItem = true;
                break;
            }
        }

        char* spellName = pSpellInfo->Name_lang[loc];
        if (!useByItem && (tolower(spellName[0]) != firstSymbol || strlen(spellName) != spellLength || !Utf8FitTo(spellName, wnamepart)))
        {
            continue;
        }

        bool usesNoReagents = (pSpellInfo->Reagent[0] <= 0);

        // if we already found a spell
        bool useThisSpell = true;
        if (foundSpellId > 0) {
        if (usesNoReagents && !foundMatchUsesNoReagents)
        {

        }
        else if (spellId > foundSpellId)
        {

        }
            else
            {
                useThisSpell = false;
            }
        }
        if (useThisSpell) {
        {
            foundSpellId = spellId;
        }
            foundMatchUsesNoReagents = usesNoReagents;
        }
    }

    Pet* pet = bot->GetPet();
    if (!foundSpellId && pet)
    {
        for (PetSpellMap::const_iterator itr = pet->m_spells.begin(); itr != pet->m_spells.end(); ++itr)
        {
            if (itr->second.state == PETSPELL_REMOVED)
            {
                continue;
            }

            uint32 spellId = itr->first;
            const SpellEntry* pSpellInfo = sSpellStore.LookupEntry(spellId);
            if (!pSpellInfo)
            {
                continue;
            }

            if (pSpellInfo->Effect[0] == SPELL_EFFECT_LEARN_SPELL)
            {
                continue;
            }

            char* spellName = pSpellInfo->Name_lang[loc];
            if (tolower(spellName[0]) != firstSymbol || strlen(spellName) != spellLength || !Utf8FitTo(spellName, wnamepart))
            {
                continue;
            }

            foundSpellId = spellId;
        }
    }

    return foundSpellId;
}
