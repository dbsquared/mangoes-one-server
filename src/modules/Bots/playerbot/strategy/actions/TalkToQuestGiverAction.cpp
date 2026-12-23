#include <sstream>
#include <ctime>
#include "botpch.h"
#include "../../playerbot.h"
#include "../../AiFactory.h"
#include "QuestRewardSelector.h"
#include "TalkToQuestGiverAction.h"


using namespace ai;

namespace
{
    // Avoid flooding the master with the same proposal if the turn-in
    // trigger fires repeatedly while the quest stays unclaimed.
    bool RecentlyReported(uint64 guid, uint32 questId)
    {
        static map<uint64, map<uint32, time_t> > reports;
        time_t now = time(NULL);
        map<uint32, time_t>& byQuest = reports[guid];

        for (map<uint32, time_t>::iterator i = byQuest.begin(); i != byQuest.end();)
        {
            if (now - i->second > 60)
            {
                byQuest.erase(i++);
            }
            else
            {
                ++i;
            }
        }

        map<uint32, time_t>::iterator found = byQuest.find(questId);
        if (found != byQuest.end() && now - found->second < 30)
        {
            return true;
        }

        byQuest[questId] = now;
        return false;
    }

    struct PendingChoice
    {
        uint32 questId;
        uint8 count;
        ObjectGuid giver;
        time_t at;
    };

    map<uint64, PendingChoice>& PendingChoices()
    {
        static map<uint64, PendingChoice> pending;
        return pending;
    }
}

namespace ai
{
    bool HandleRewardChoiceReply(Player* bot, uint32 choice, Player* master)
    {
        if (!bot || !master)
        {
            return false;
        }

        PlayerbotAI* ai = bot->GetPlayerbotAI();
        if (!ai || master != ai->GetMaster())
        {
            return false;
        }

        uint64 key = bot->GetObjectGuid().GetRawValue();
        map<uint64, PendingChoice>& pending = PendingChoices();
        map<uint64, PendingChoice>::iterator found = pending.find(key);
        if (found == pending.end())
        {
            return false;
        }

        PendingChoice state = found->second;
        pending.erase(found);

        if (time(NULL) - state.at > 180)
        {
            ai->TellMaster("Reward choice expired; talk to the quest giver again.");
            return true;
        }

        Quest const* quest = sObjectMgr.GetQuestTemplate(state.questId);
        if (!quest || choice < 1 || choice > state.count ||
            bot->GetQuestStatus(state.questId) != QUEST_STATUS_COMPLETE)
        {
            ai->TellMaster("Invalid reward choice; talk to the quest giver again.");
            return true;
        }

        Object* giver = ai->GetUnit(state.giver);
        if (!giver)
        {
            giver = ai->GetGameObject(state.giver);
        }
        if (!giver)
        {
            ai->TellMaster("Cannot reach the quest giver; move closer and try again.");
            return true;
        }

        uint32 index = choice - 1;
        if (!bot->CanRewardQuest(quest, index, false))
        {
            ai->TellMaster("Unable to turn in that reward.");
            return true;
        }

        bot->RewardQuest(quest, index, giver, false);

        ostringstream out;
        ItemPrototype const* item = sObjectMgr.GetItemPrototype(quest->RewChoiceItemId[index]);
        out << "[RewardAuto] Pick #" << choice << " "
            << (item ? ai->GetChatHelper()->formatItem(item) : "reward")
            << " -> completed " << ai->GetChatHelper()->formatQuest(quest);
        ai->TellMaster(out);
        return true;
    }
}

void TalkToQuestGiverAction::ProcessQuest(Quest const* quest, WorldObject* questGiver)
{
    std::ostringstream out; out << "Quest ";

    QuestStatus status = bot->GetQuestStatus(quest->GetQuestId());
    switch (status)
    {
    case QUEST_STATUS_COMPLETE:
        TurnInQuest(quest, questGiver, out);
        break;
    case QUEST_STATUS_INCOMPLETE:
        out << "|cffff0000Incompleted|r";
        break;
    case QUEST_STATUS_AVAILABLE:
    case QUEST_STATUS_NONE:
        out << "|cff00ff00Available|r";
        break;
    case QUEST_STATUS_FAILED:
        out << "|cffff0000Failed|r";
        break;
    }

    out << ": " << chat->formatQuest(quest);
    ai->TellMaster(out);
}

void TalkToQuestGiverAction::TurnInQuest(Quest const* quest, WorldObject* questGiver, ostringstream& out)
{
    uint32 questID = quest->GetQuestId();

    if (bot->GetQuestRewardStatus(questID))
    {
        return;
    }

    if (quest->GetRewChoiceItemsCount() == 0)
    {
        RewardNoItem(quest, questGiver, out);
    }
    else if (quest->GetRewChoiceItemsCount() == 1)
    {
        RewardSingleItem(quest, questGiver, out);
    }
    else {
    {
        AskToSelectReward(quest, questGiver, out);
    }
    }
}

void TalkToQuestGiverAction::RewardNoItem(Quest const* quest, WorldObject* questGiver, ostringstream& out)
{
    if (bot->CanRewardQuest(quest, false))
    {
        bot->RewardQuest(quest, 0, questGiver, false);
        out << "Completed";
    }
    else
    {
        out << "|cffff0000Unable to turn in|r";
    }
}

void TalkToQuestGiverAction::RewardSingleItem(Quest const* quest, WorldObject* questGiver, ostringstream& out)
{
    int index = 0;
    ItemPrototype const *item = sObjectMgr.GetItemPrototype(quest->RewChoiceItemId[index]);
    if (bot->CanRewardQuest(quest, index, false))
    {
        bot->RewardQuest(quest, index, questGiver, true);

        out << "Rewarded " << chat->formatItem(item);
    }
    else
    {
        out << "|cffff0000Unable to turn in:|r, reward: " << chat->formatItem(item);
    }
}

void TalkToQuestGiverAction::AskToSelectReward(Quest const* quest, WorldObject* questGiver, ostringstream& out)
{
    uint8 count = quest->GetRewChoiceItemsCount();
    uint8 cls = bot->getClass();

    // Detect a clear main talent tab. Equal top tabs mean "no clear spec".
    map<uint32, int32> tabs = AiFactory::GetPlayerSpecTabs(bot);
    int bestScore = -1;
    int secondScore = -1;
    int bestTab = -1;
    for (uint32 tab = 0; tab < 3; ++tab)
    {
        int value = tabs[tab];
        if (value > bestScore)
        {
            secondScore = bestScore;
            bestScore = value;
            bestTab = (int)tab;
        }
        else if (value > secondScore)
        {
            secondScore = value;
        }
    }

    int specTab = -1;
    if (bestScore > 0 && bestScore > secondScore)
    {
        questreward::Role role;
        if (questreward::RoleForTab(cls, bestTab, role))
        {
            specTab = bestTab;
        }
    }

    questreward::Context ctx;
    ctx.cls = cls;
    ctx.race = bot->getRace();
    ctx.level = bot->getLevel();
    ctx.specTab = specTab;

    vector<questreward::Item> items;
    vector<uint8> rewardIndex;
    vector<ItemPrototype const*> protos;
    for (uint8 i = 0; i < count; ++i)
    {
        ItemPrototype const* proto = sObjectMgr.GetItemPrototype(quest->RewChoiceItemId[i]);
        if (!proto)
        {
            continue;
        }

        questreward::Item item;
        item.itemId = proto->ItemId;
        item.itemClass = proto->Class;
        item.subClass = proto->SubClass;
        item.inventoryType = proto->InventoryType;
        item.foodType = proto->FoodType;
        item.itemLevel = proto->ItemLevel;
        item.sellPrice = proto->SellPrice;
        item.name = proto->Name1 ? proto->Name1 : "";
        item.armor = proto->Armor;
        item.allowableClass = proto->AllowableClass;
        item.allowableRace = proto->AllowableRace;
        item.requiredLevel = proto->RequiredLevel;
        item.damageMin = proto->Damage[0].DamageMin;
        item.damageMax = proto->Damage[0].DamageMax;
        item.delay = proto->Delay;
        for (uint32 s = 0; s < 10; ++s)
        {
            item.statType[s] = proto->ItemStat[s].ItemStatType;
            item.statValue[s] = proto->ItemStat[s].ItemStatValue;
        }
        item.canUseItem = (bot->CanUseItem(proto) == EQUIP_ERR_OK);

        items.push_back(item);
        rewardIndex.push_back(i);
        protos.push_back(proto);
    }

    questreward::Decision decision = questreward::Decide(items, ctx);

    uint64 guid = bot->GetObjectGuid().GetRawValue();
    if (RecentlyReported(guid, quest->GetQuestId()))
    {
        out << "Reward pending";
        return;
    }

    ostringstream detail;
    detail << "[RewardAuto] Candidates:";
    for (size_t i = 0; i < items.size(); ++i)
    {
        detail << " " << (int)rewardIndex[i] + 1 << ":" << chat->formatItem(protos[i])
               << "(" << decision.choices[i].score
               << (decision.choices[i].usable ? "" : ",excluded") << ")";
    }
    ai->TellMaster(detail);

    int chosen = decision.chosen;
    if (chosen < 0)
    {
        // Remember the pending choice: a bare master whisper containing the
        // number will complete the turn-in via HandleRewardChoiceReply().
        PendingChoice state;
        state.questId = quest->GetQuestId();
        state.count = count;
        state.giver = questGiver ? questGiver->GetObjectGuid() : ObjectGuid();
        state.at = time(NULL);
        PendingChoices()[guid] = state;

        ostringstream ask;
        ask << "[RewardAuto] " << chat->formatQuest(quest)
            << " cannot decide. Reply with a number (1-" << (int)count
            << ") within 3 minutes to claim the reward:";
        ai->TellMaster(ask);

        ostringstream list;
        for (uint8 i = 0; i < count; ++i)
        {
            ItemPrototype const* proto = sObjectMgr.GetItemPrototype(quest->RewChoiceItemId[i]);
            if (!proto)
            {
                continue;
            }
            if (i)
            {
                list << ", ";
            }
            list << (int)i + 1 << ":" << chat->formatItem(proto);
        }
        ai->TellMaster(list);
        out << "Reward pending";
    }
    else
    {
        PendingChoices().erase(guid);

        uint32 index = rewardIndex[chosen];
        ItemPrototype const* item = protos[chosen];
        int shownScore = (decision.reason == questreward::REASON_DEFAULT)
                ? decision.choices[chosen].defaultScore
                : decision.choices[chosen].score;

        if (bot->CanRewardQuest(quest, index, false))
        {
            bot->RewardQuest(quest, index, questGiver, false);

            ostringstream pick;
            if (decision.reason == questreward::REASON_VALUE)
            {
                pick << "[RewardAuto] " << chat->formatQuest(quest)
                     << " picked " << chat->formatItem(item)
                     << " [no usable reward: item level " << item->ItemLevel
                     << ", sell price " << item->SellPrice
                     << ", name " << (item->Name1 ? item->Name1 : "")
                     << "] -> rewarded and completed";
            }
            else
            {
                pick << "[RewardAuto] " << chat->formatQuest(quest)
                     << " picked " << chat->formatItem(item)
                     << " [score " << shownScore << ", by "
                     << (decision.reason == questreward::REASON_DEFAULT
                            ? "class default branch" : "current talent branch")
                     << "; spec " << questreward::TabName(cls, decision.specTab)
                     << "/" << questreward::RoleName(decision.role)
                     << "] -> rewarded and completed";
            }
            ai->TellMaster(pick);
            out << "Completed";
        }
        else
        {
            ostringstream fail;
            fail << "[RewardAuto] " << chat->formatQuest(quest)
                 << " picked " << chat->formatItem(item)
                 << " but cannot turn in (check quest/inventory state)";
            ai->TellMaster(fail);
            out << "|cffff0000Unable to turn in|r";
        }
    }
}

bool TurnInNearbyQuestsAction::Execute(Event event)
{
    // Find a nearby quest giver that has at least one finished quest ready to
    // turn in. Only quest givers already within interaction range are handled:
    // the bot does not walk over on its own, so this never fights the follow
    // or combat movement logic. The master-driven "talk to quest giver" path
    // is unchanged.
    list<ObjectGuid> gameObjects = AI_VALUE(list<ObjectGuid>, "nearest game objects");
    for (list<ObjectGuid>::iterator i = gameObjects.begin(); i != gameObjects.end(); ++i)
    {
        GameObject* go = ai->GetGameObject(*i);
        if (!go || go->GetGoType() != GAMEOBJECT_TYPE_QUESTGIVER)
        {
            continue;
        }
        if (bot->GetDistance(go) > INTERACTION_DISTANCE)
        {
            continue;
        }
        if (ProcessQuestsIfReady(go))
        {
            return true;
        }
    }

    list<ObjectGuid> npcs = AI_VALUE(list<ObjectGuid>, "nearest npcs");
    for (list<ObjectGuid>::iterator i = npcs.begin(); i != npcs.end(); ++i)
    {
        Creature* creature = ai->GetCreature(*i);
        if (!creature || !creature->isQuestGiver())
        {
            continue;
        }
        if (bot->GetDistance(creature) > INTERACTION_DISTANCE)
        {
            continue;
        }
        if (ProcessQuestsIfReady(creature))
        {
            return true;
        }
    }

    return false;
}

bool TurnInNearbyQuestsAction::ProcessQuestsIfReady(WorldObject* questGiver)
{
    ObjectGuid guid = questGiver->GetObjectGuid();
    bot->SetSelectionGuid(guid);
    bot->PrepareQuestMenu(guid);

    QuestMenu& questMenu = bot->PlayerTalkClass->GetQuestMenu();
    bool turnedIn = false;
    for (uint32 i = 0; i < questMenu.MenuItemCount(); ++i)
    {
        QuestMenuItem const& menuItem = questMenu.GetItem(i);
        Quest const* quest = sObjectMgr.GetQuestTemplate(menuItem.m_qId);
        if (!quest)
        {
            continue;
        }
        if (bot->GetQuestStatus(quest->GetQuestId()) != QUEST_STATUS_COMPLETE ||
            bot->GetQuestRewardStatus(quest->GetQuestId()))
        {
            continue;
        }

        // Reuse the exact same reward handling the master-driven path uses:
        // single-reward quests are completed automatically, multi-reward ones
        // go through the selector / pending-number reply, with flood control.
        ProcessQuest(quest, questGiver);
        turnedIn = true;
    }

    // A giver can also offer a quest that is ready to take but not yet
    // accepted (e.g. the Mysterious Red Crystal offering 4813 once 4812 was
    // handed in). Accept whatever is on offer now, independent of whether a
    // turn-in happened above: the bot only needs to open the giver's dialog
    // and take the quest shown there.
    AcceptAvailableQuests(questGiver);

    return turnedIn;
}

void TalkToQuestGiverAction::ProcessQuestsDone(WorldObject* questGiver)
{
    // Called by QuestAction::ProcessQuests at the end of every master-driven
    // conversation. Accept whatever the giver offers that is ready to take,
    // so the "talk to quest giver" path behaves just like the proactive one.
    AcceptAvailableQuests(questGiver);
}

void TalkToQuestGiverAction::AcceptAvailableQuests(WorldObject* questGiver)
{
    ObjectGuid guid = questGiver->GetObjectGuid();
    bot->PrepareQuestMenu(guid);
    QuestMenu& afterMenu = bot->PlayerTalkClass->GetQuestMenu();
    for (uint32 i = 0; i < afterMenu.MenuItemCount(); ++i)
    {
        Quest const* quest = sObjectMgr.GetQuestTemplate(afterMenu.GetItem(i).m_qId);
        if (!quest)
        {
            continue;
        }
        // PrepareQuestMenu lists a takeable quest as QUEST_STATUS_NONE
        // (see Player::PrepareQuestMenu); accept both that and AVAILABLE.
        QuestStatus status = bot->GetQuestStatus(quest->GetQuestId());
        if (status != QUEST_STATUS_NONE && status != QUEST_STATUS_AVAILABLE)
        {
            continue;
        }
        if (IsTrivialQuest(quest))
        {
            continue;
        }

        string reason;
        if (AcceptQuest(quest, guid.GetRawValue(), reason))
        {
            ostringstream out;
            out << "Accepted " << chat->formatQuest(quest);
            ai->TellMaster(out);
        }
        else if (!reason.empty() && !RecentlyReported(guid.GetRawValue(), quest->GetQuestId()))
        {
            ostringstream out;
            out << "Cannot take " << chat->formatQuest(quest) << ": " << reason;
            ai->TellMaster(out);
        }
    }
}
