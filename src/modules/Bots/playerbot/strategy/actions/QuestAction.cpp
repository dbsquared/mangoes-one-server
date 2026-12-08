#include <sstream>
#include "botpch.h"
#include "../../playerbot.h"
#include "QuestAction.h"
#include "../../PlayerbotAIConfig.h"
#include "DisableMgr.h"

using namespace ai;

bool QuestAction::Execute(Event event)
{
    ObjectGuid guid = event.getObject();

    Player* master = GetMaster();
    if (!master)
    {
        return false;
    }

    if (!guid)
    {
        guid = master->GetSelectionGuid();
    }

    if (!guid)
    {
        return false;
    }

    return ProcessQuests(guid);
}

bool QuestAction::ProcessQuests(ObjectGuid questGiver)
{
    GameObject *gameObject = ai->GetGameObject(questGiver);
    if (gameObject && gameObject->GetGoType() == GAMEOBJECT_TYPE_QUESTGIVER)
    {
        return ProcessQuests(gameObject);
    }

    Creature* creature = ai->GetCreature(questGiver);
    if (creature)
    {
        return ProcessQuests(creature);
    }

    return false;
}

bool QuestAction::ProcessQuests(WorldObject* questGiver)
{
    ObjectGuid guid = questGiver->GetObjectGuid();

    if (bot->GetDistance(questGiver) > INTERACTION_DISTANCE)
    {
        ai->TellMaster("Cannot talk to quest giver");
        return false;
    }

    if (!bot->IsInFront(questGiver, sPlayerbotAIConfig.sightDistance, CAST_ANGLE_IN_FRONT))
    {
        bot->SetFacingTo(bot->GetAngle(questGiver));
    }

    bot->SetSelectionGuid(guid);
    bot->PrepareQuestMenu(guid);
    QuestMenu& questMenu = bot->PlayerTalkClass->GetQuestMenu();
    for (uint32 i = 0; i < questMenu.MenuItemCount(); ++i)
    {
        QuestMenuItem const& menuItem = questMenu.GetItem(i);
        uint32 questID = menuItem.m_qId;
        Quest const* quest = sObjectMgr.GetQuestTemplate(questID);
        if (!quest)
        {
            continue;
        }

        ProcessQuest(quest, questGiver);
    }

    ProcessQuestsDone(questGiver);

    return true;
}

bool QuestAction::AcceptQuest(Quest const* quest, uint64 questGiver)
{
    std::ostringstream out;
    string reason;

    if (AcceptQuest(quest, questGiver, reason))
    {
        out << "Accepted " << chat->formatQuest(quest);
        ai->TellMaster(out);
        return true;
    }

    out << "Cannot accept " << chat->formatQuest(quest) << ": " << reason;
    ai->TellMaster(out);
    return false;
}

bool QuestAction::AcceptQuest(Quest const* quest, uint64 questGiver, string& reason)
{
    uint32 questId = quest->GetQuestId();

    reason = GetAcceptQuestReason(quest);
    if (!reason.empty())
    {
        return false;
    }

    WorldPacket p(CMSG_QUESTGIVER_ACCEPT_QUEST);
    uint32 unk1 = 0;
    p << questGiver << questId << unk1;
    p.rpos(0);
    bot->GetSession()->HandleQuestgiverAcceptQuestOpcode(p);

    if (bot->GetQuestStatus(questId) != QUEST_STATUS_NONE && bot->GetQuestStatus(questId) != QUEST_STATUS_AVAILABLE)
    {
        return true;
    }

    reason = "the quest giver refused it";
    return false;
}

string QuestAction::GetAcceptQuestReason(Quest const* quest)
{
    uint32 questId = quest->GetQuestId();
    QuestStatus status = bot->GetQuestStatus(questId);

    if (status == QUEST_STATUS_COMPLETE)
    {
        return "already completed, only the reward is missing";
    }

    if (status == QUEST_STATUS_INCOMPLETE)
    {
        return "already in the quest log";
    }

    if (status == QUEST_STATUS_FAILED)
    {
        return "an earlier attempt failed, it has to be dropped first";
    }

    if (DisableMgr::IsDisabledFor(DISABLE_TYPE_QUEST, questId, bot))
    {
        return "disabled on this server";
    }

    if (!quest->IsActive())
    {
        return "the quest is not active";
    }

    if (!bot->SatisfyQuestLevel(quest, false))
    {
        ostringstream out;
        out << "level " << quest->GetMinLevel() << " required, bot is " << bot->getLevel();
        return out.str();
    }

    if (!bot->SatisfyQuestClass(quest, false))
    {
        return "wrong class";
    }

    if (!bot->SatisfyQuestRace(quest, false))
    {
        return "wrong race";
    }

    if (!bot->SatisfyQuestSkill(quest, false))
    {
        return "missing the required skill";
    }

    if (!bot->SatisfyQuestReputation(quest, false))
    {
        return "reputation too low";
    }

    if (!bot->SatisfyQuestExclusiveGroup(quest, false))
    {
        return "conflicts with a quest from the same group";
    }

    if (!bot->SatisfyQuestPreviousQuest(quest, false))
    {
        return "a prerequisite quest is not finished";
    }

    if (!bot->SatisfyQuestTimed(quest, false))
    {
        return "another timed quest is still running";
    }

    if (!bot->SatisfyQuestNextChain(quest, false))
    {
        return "a later quest of this chain is already taken";
    }

    if (!bot->SatisfyQuestPrevChain(quest, false))
    {
        return "an earlier quest of this chain is still running";
    }

    if (!bot->SatisfyQuestDay(quest, false))
    {
        return "not available today";
    }

    if (!bot->SatisfyQuestLog(false))
    {
        return "quest log is full";
    }

    if (!bot->CanGiveQuestSourceItemIfNeed(quest))
    {
        return "no bag space for the quest item";
    }

    return "";
}

bool QuestAction::IsTrivialQuest(Quest const* quest)
{
    // Same rule the core uses for the grey quest marker (Quests.LowLevelHideDiff):
    // a quest this far below the bot is grey, so it is not worth the quest log slot.
    int32 lowLevelDiff = sWorld.getConfig(CONFIG_INT32_QUEST_LOW_LEVEL_HIDE_DIFF);
    if (lowLevelDiff < 0)
    {
        return false;
    }

    return int32(bot->getLevel()) > int32(bot->GetQuestLevelForPlayer(quest)) + lowLevelDiff;
}

bool QuestObjectiveCompletedAction::Execute(Event event)
{
    WorldPacket p(event.getPacket());
    p.rpos(0);

    uint32 entry, questId, available, required;
    ObjectGuid guid;
    p >> questId >> entry >> available >> required >> guid;

    if (entry & 0x80000000)
    {
        entry &= 0x7FFFFFFF;
        GameObjectInfo const* info = sObjectMgr.GetGameObjectInfo(entry);
        if (info)
        {
            ai->TellMaster(chat->formatQuestObjective(info->name, available, required));
        }
    }
    else
    {
        CreatureInfo const* info = sObjectMgr.GetCreatureTemplate(entry);
        if (info)
        {
            ai->TellMaster(chat->formatQuestObjective(info->Name, available, required));
        }
    }

    return true;
}
