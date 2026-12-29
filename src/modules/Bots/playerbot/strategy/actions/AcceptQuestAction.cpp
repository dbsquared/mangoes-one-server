#include "botpch.h"
#include "../../playerbot.h"
#include "AcceptQuestAction.h"
#include "PlayerRegistry.h"

using namespace ai;

void AcceptAllQuestsAction::ProcessQuest(Quest const* quest, WorldObject* questGiver)
{
    AcceptQuest(quest, questGiver->GetObjectGuid());
}

bool AcceptQuestAction::Execute(Event event)
{
    Player* master = GetMaster();

    if (!master)
    {
        return false;
    }

    Player *bot = ai->GetBot();
    uint64 guid = 0;
    uint32 quest = 0;

    string text = event.getParam();
    PlayerbotChatHandler ch(master);
    quest = ch.extractQuestId(text);

    if (event.getPacket().empty())
    {
        list<ObjectGuid> npcs = AI_VALUE(list<ObjectGuid>, "nearest npcs");
        for (list<ObjectGuid>::iterator i = npcs.begin(); i != npcs.end(); i++)
        {
            Unit* unit = ai->GetUnit(*i);
            if (unit && quest && unit->HasQuest(quest))
            {
                guid = unit->GetObjectGuid().GetRawValue();
                break;
            }
            if (unit && text == "*" && bot->GetDistance(unit) <= INTERACTION_DISTANCE)
            {
                QuestAction::ProcessQuests(unit);
            }
        }
        list<ObjectGuid> gos = AI_VALUE(list<ObjectGuid>, "nearest game objects");
        for (list<ObjectGuid>::iterator i = gos.begin(); i != gos.end(); i++)
        {
            GameObject* go = ai->GetGameObject(*i);
            if (go && quest && go->HasQuest(quest))
            {
                guid = go->GetObjectGuid().GetRawValue();
                break;
            }
            if (go && text == "*" && bot->GetDistance(go) <= INTERACTION_DISTANCE)
            {
                QuestAction::ProcessQuests(go);
            }
        }
    }
    else
    {
        WorldPacket& p = event.getPacket();
        p.rpos(0);
        p >> guid >> quest;
    }

    if (!quest || !guid)
    {
        return false;
    }

    Quest const* qInfo = sObjectMgr.GetQuestTemplate(quest);
    if (!qInfo)
    {
        return false;
    }

    return AcceptQuest(qInfo, guid);
}

bool AcceptQuestsAction::Execute(Event event)
{
    accepted.clear();
    refused.clear();
    skipped = 0;

    ObjectGuid guid = event.getObject();
    if (!guid)
    {
        Player* master = GetMaster();
        if (master)
        {
            guid = master->GetSelectionGuid();
        }
    }

    if (!guid)
    {
        return false;
    }

    Creature* creature = ai->GetCreature(guid);
    GameObject* go = creature ? NULL : ai->GetGameObject(guid);
    WorldObject* questGiver = creature ? (WorldObject*)creature : (WorldObject*)go;
    if (!questGiver)
    {
        return false;
    }

    if (creature)
    {
        if (!creature->isQuestGiver())
        {
            return false;
        }
    }
    else if (!go || go->GetGoType() != GAMEOBJECT_TYPE_QUESTGIVER)
    {
        return false;
    }

    // Stay quiet when the bot is too far away to talk; nagging the master about it is noise.
    if (bot->GetDistance(questGiver) > INTERACTION_DISTANCE)
    {
        return false;
    }

    if (creature && bot->GetNPCIfCanInteractWith(guid, UNIT_NPC_FLAG_QUESTGIVER))
    {
        // Greet the same NPC the master just greeted, so the bot really talks to it.
        WorldPacket hello(CMSG_QUESTGIVER_HELLO);
        hello << guid;
        bot->GetSession()->HandleQuestgiverHelloOpcode(hello);
        bot->SetFacingToObject(creature);
        bot->TalkedToCreature(creature->GetEntry(), guid);
    }

    return ProcessQuests(questGiver);
}

void AcceptQuestsAction::ProcessQuest(Quest const* quest, WorldObject* questGiver)
{
    QuestStatus status = bot->GetQuestStatus(quest->GetQuestId());

    // Handing in a finished quest is the job of "talk to quest giver"; only pick up new ones.
    if (status != QUEST_STATUS_NONE && status != QUEST_STATUS_AVAILABLE)
    {
        return;
    }

    if (IsTrivialQuest(quest))
    {
        ++skipped;
        return;
    }

    string reason;
    if (AcceptQuest(quest, questGiver->GetObjectGuid().GetRawValue(), reason))
    {
        accepted.push_back(chat->formatQuest(quest));
        return;
    }

    refused.push_back(make_pair(chat->formatQuest(quest), reason));
}

void AcceptQuestsAction::ProcessQuestsDone(WorldObject* questGiver)
{
    if (accepted.empty() && refused.empty() && !skipped)
    {
        return;
    }

    string name = questGiver->GetName();

    if (!accepted.empty())
    {
        ostringstream out;
        out << "Took " << accepted.size() << " quest(s) from " << name << ": ";
        for (size_t i = 0; i < accepted.size(); ++i)
        {
            if (i)
            {
                out << ", ";
            }
            out << accepted[i];
        }

        if (skipped)
        {
            out << " (" << skipped << " grey quest(s) left alone)";
        }

        ai->TellMaster(out);
    }
    else if (skipped)
    {
        ostringstream out;
        out << "Only grey quests left at " << name << ", nothing taken (" << skipped << ")";
        ai->TellMaster(out);
    }

    if (refused.empty())
    {
        return;
    }

    ostringstream header;
    header << "Cannot take " << refused.size() << " quest(s) from " << name << ":";
    ai->TellMaster(header);

    uint32 listed = 0;
    for (size_t i = 0; i < refused.size() && listed < 6; ++i, ++listed)
    {
        ostringstream out;
        out << " - " << refused[i].first << ": " << refused[i].second;
        ai->TellMaster(out);
    }

    if (refused.size() > listed)
    {
        ostringstream out;
        out << " ... and " << (refused.size() - listed) << " more";
        ai->TellMaster(out);
    }
}

bool AcceptQuestShareAction::Execute(Event event)
{
    WorldPacket& p = event.getPacket();
    p.rpos(0);

    // Quests with QUEST_FLAGS_PARTY_ACCEPT (typical for escort quests) are
    // auto-shared by the server via SMSG_QUEST_CONFIRM_ACCEPT. Bots have no
    // client to send CMSG_QUEST_CONFIRM_ACCEPT, so replay the confirmation
    // through the normal server handler.
    if (p.GetOpcode() == SMSG_QUEST_CONFIRM_ACCEPT)
    {
        uint32 confirmQuest;
        p >> confirmQuest;
        Quest const* confirmInfo = sObjectMgr.GetQuestTemplate(confirmQuest);
        Player* bot = ai->GetBot();
        if (!confirmInfo || !confirmInfo->HasQuestFlag(QUEST_FLAGS_PARTY_ACCEPT) || !bot->GetDividerGuid())
        {
            return false;
        }

        ObjectGuid dividerGuid = bot->GetDividerGuid();
        WorldPacket confirm(CMSG_QUEST_CONFIRM_ACCEPT, 4);
        confirm << confirmQuest;
        bot->GetSession()->HandleQuestConfirmAccept(confirm);

        bool accepted = bot->GetQuestStatus(confirmQuest) != QUEST_STATUS_NONE &&
            bot->GetQuestStatus(confirmQuest) != QUEST_STATUS_AVAILABLE;
        if (accepted)
        {
            if (Player* divider = sPlayerRegistry.Find(dividerGuid))
            {
                divider->SendPushToPartyResponse(bot, QUEST_PARTY_MSG_ACCEPT_QUEST);
            }
            ai->TellMaster("Quest accepted");
        }
        return accepted;
    }

    Player* master = GetMaster();
    Player *bot = ai->GetBot();

    uint32 quest;
    p >> quest;
    Quest const* qInfo = sObjectMgr.GetQuestTemplate(quest);

    if (!qInfo || !bot->GetDividerGuid())
    {
        return false;
    }

    quest = qInfo->GetQuestId();
    if ( !bot->CanTakeQuest( qInfo, false ) )
    {
        // can't take quest
        bot->SetDividerGuid( ObjectGuid() );
        ai->TellMaster("I can't take this quest");

        return false;
    }

    if ( !bot->GetDividerGuid().IsEmpty() )
    {
        // send msg to quest giving player
        master->SendPushToPartyResponse( bot, QUEST_PARTY_MSG_ACCEPT_QUEST );
        bot->SetDividerGuid( ObjectGuid() );
    }

    if ( bot->CanAddQuest( qInfo, false ) )
    {
        bot->AddQuest( qInfo, master );

        if ( bot->CanCompleteQuest( quest ) )
        {
            bot->CompleteQuest( quest );
        }

        // Runsttren: did not add typeid switch from WorldSession::HandleQuestgiverAcceptQuestOpcode!
        // I think it's not needed, cause typeid should be TYPEID_PLAYER - and this one is not handled
        // there and there is no default case also.

        if ( qInfo->GetSrcSpell() > 0 )
        {
            bot->CastSpell( bot, qInfo->GetSrcSpell(), true );
        }

        ai->TellMaster("Quest accepted");
        return true;
    }

    return false;
}
