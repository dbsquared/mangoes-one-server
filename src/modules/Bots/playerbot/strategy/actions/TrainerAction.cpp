#include <cmath>
#include <algorithm>
#include <vector>
#include "botpch.h"
#include "../../playerbot.h"
#include "TrainerAction.h"

using namespace ai;

void TrainerAction::Learn(uint32 cost, TrainerSpell const* tSpell, ostringstream& msg)
{
    if (bot->GetMoney() < cost)
    {
        return;
    }

    bot->ModifyMoney(-int32(cost));
    bot->learnSpell(tSpell->spell, false);

    msg << " - learned";
}

void TrainerAction::List(Creature* creature, TrainerSpellAction action, SpellIds& spells)
{
    TellHeader(creature);

    TrainerSpellData const* cSpells = creature->GetTrainerSpells();
    TrainerSpellData const* tSpells = creature->GetTrainerTemplateSpells();
    float fDiscountMod =  bot->GetReputationPriceDiscount(creature);
    uint32 totalCost = 0;

    TrainerSpellData const* trainer_spells = cSpells;
    if (!trainer_spells)
    {
        trainer_spells = tSpells;
    }

    for (TrainerSpellMap::const_iterator itr =  trainer_spells->spellList.begin(); itr !=  trainer_spells->spellList.end(); ++itr)
    {
        TrainerSpell const* tSpell = &itr->second;

        if (!tSpell)
        {
            continue;
        }

        uint32 reqLevel = 0;

        reqLevel = tSpell->isProvidedReqLevel ? tSpell->reqLevel : std::max(reqLevel, tSpell->reqLevel);
        TrainerSpellState state = bot->GetTrainerSpellState(tSpell, reqLevel);
        if (state != TRAINER_SPELL_GREEN)
        {
            continue;
        }

        uint32 spellId = tSpell->spell;
        const SpellEntry *const pSpellInfo =  sSpellStore.LookupEntry(spellId);
        if (!pSpellInfo)
        {
            continue;
        }

        uint32 cost = uint32(floor(tSpell->spellCost *  fDiscountMod));
        totalCost += cost;

        ostringstream out;
        out << chat->formatSpell(pSpellInfo) << chat->formatMoney(cost);

        if (action && (spells.empty() || spells.find(tSpell->spell) != spells.end()))
        {
            (this->*action)(cost, tSpell, out);
        }

        ai->TellMaster(out);
    }

    TellFooter(totalCost);
}


void TrainerAction::LearnAll(Creature* creature, Event& event)
{
    TrainerSpellData const* cSpells = creature->GetTrainerSpells();
    TrainerSpellData const* tSpells = creature->GetTrainerTemplateSpells();

    SpellIds seen;
    vector<TrainerSpell const*> candidates;
    TrainerSpellData const* spellLists[] = { cSpells, tSpells };
    for (TrainerSpellData const* spellList : spellLists)
    {
        if (!spellList)
        {
            continue;
        }

        for (TrainerSpellMap::const_iterator itr = spellList->spellList.begin(); itr != spellList->spellList.end(); ++itr)
        {
            TrainerSpell const* tSpell = &itr->second;
            if (tSpell && tSpell->spell && seen.insert(tSpell->spell).second)
            {
                candidates.push_back(tSpell);
            }
        }
    }

    if (candidates.empty())
    {
        ai->TellMaster("No spells can be learned from this trainer");
        return;
    }

    // Greet the same trainer the master just talked to, if the bot is close enough.
    WorldPacket& packet = event.getPacket();
    ObjectGuid guid = event.getObject();
    if (!packet.empty() && guid == creature->GetObjectGuid() &&
        bot->GetNPCIfCanInteractWith(guid, UNIT_NPC_FLAG_NONE))
    {
        WorldPacket hello(packet);
        hello.rpos(0);
        bot->GetSession()->HandleGossipHelloOpcode(hello);
        bot->SetFacingToObject(creature);
        bot->TalkedToCreature(creature->GetEntry(), creature->GetObjectGuid());
    }

    float discount = bot->GetReputationPriceDiscount(creature);
    SpellIds attempted;
    vector<string> learned;
    vector<string> unaffordable;
    uint32 paid = 0;
    uint32 needed = 0;

    // A trainer can offer higher ranks that only turn green after a lower rank is learned.
    for (uint32 pass = 0; pass < 8; ++pass)
    {
        bool learnedThisPass = false;
        for (TrainerSpell const* tSpell : candidates)
        {
            if (attempted.find(tSpell->spell) != attempted.end())
            {
                continue;
            }

            if (bot->GetTrainerSpellState(tSpell, tSpell->reqLevel) != TRAINER_SPELL_GREEN)
            {
                continue;
            }

            SpellEntry const* spellInfo = sSpellStore.LookupEntry(tSpell->spell);
            if (!spellInfo)
            {
                continue;
            }

            attempted.insert(tSpell->spell);
            uint32 cost = uint32(floor(tSpell->spellCost * discount));
            if (bot->GetMoney() < cost)
            {
                needed += cost;
                ostringstream out;
                out << chat->formatSpell(spellInfo) << " (" << chat->formatMoney(cost) << ")";
                unaffordable.push_back(out.str());
                continue;
            }

            bot->ModifyMoney(-int32(cost));
            bot->learnSpell(tSpell->spell, false);
            paid += cost;
            learned.push_back(chat->formatSpell(spellInfo));
            learnedThisPass = true;
        }

        if (!learnedThisPass)
        {
            break;
        }
    }

    if (!learned.empty())
    {
        ostringstream out;
        out << "Learned from " << creature->GetName() << ": ";
        for (size_t i = 0; i < learned.size(); ++i)
        {
            if (i)
            {
                out << ", ";
            }
            out << learned[i];
        }
        if (paid)
        {
            out << " for " << chat->formatMoney(paid);
        }
        ai->TellMaster(out);
    }
    else if (unaffordable.empty())
    {
        ostringstream out;
        out << "No new spells to learn from " << creature->GetName();
        ai->TellMaster(out);
    }

    if (!unaffordable.empty())
    {
        ostringstream out;
        out << "Error: Not enough money to learn " << unaffordable.size()
            << " spell(s) from " << creature->GetName() << ": ";
        for (size_t i = 0; i < unaffordable.size(); ++i)
        {
            if (i)
            {
                out << ", ";
            }
            out << unaffordable[i];
        }
        out << " (need " << chat->formatMoney(needed)
            << ", have " << chat->formatMoney(bot->GetMoney()) << ")";
        ai->TellMaster(out);
    }
}

bool TrainerAction::Execute(Event event)
{
    string text = event.getParam();

    Player* master = GetMaster();
    if (!master)
    {
        return false;
    }

    ObjectGuid guid = event.getObject();
    Creature* creature = guid ? ai->GetCreature(guid) : NULL;
    if (!creature)
    {
        creature = ai->GetCreature(master->GetSelectionGuid());
    }
    if (!creature)
    {
        return false;
    }

    if (!creature->IsTrainerOf(bot, false))
    {
        return false;
    }

    if (event.getSource() == "gossip hello" && text.empty())
    {
        LearnAll(creature, event);
        return true;
    }

    // check present spell in trainer spell list
    TrainerSpellData const* cSpells = creature->GetTrainerSpells();
    TrainerSpellData const* tSpells = creature->GetTrainerTemplateSpells();
    if (!cSpells && !tSpells)
    {
        ai->TellMaster("No spells can be learned from this trainer");
        return false;
    }

    uint32 spell = chat->parseSpell(text);
    SpellIds spells;
    if (spell)
    {
        spells.insert(spell);
    }

    if (text == "learn")
    {
        List(creature, &TrainerAction::Learn, spells);
    }
    else
    {
        List(creature, NULL, spells);
    }

    return true;
}

void TrainerAction::TellHeader(Creature* creature)
{
    ostringstream out; out << "--- can learn from " << creature->GetName() << " ---";
    ai->TellMaster(out);
}

void TrainerAction::TellFooter(uint32 totalCost)
{
    if (totalCost)
    {
        ostringstream out; out << "Total cost: " << chat->formatMoney(totalCost);
        ai->TellMaster(out);
    }
}
