#pragma once

#include "../Action.h"
#include "QuestAction.h"

namespace ai
{
    class TalkToQuestGiverAction : public QuestAction {
    public:
        TalkToQuestGiverAction(PlayerbotAI* ai) : QuestAction(ai, "talk to quest giver") {}

    protected:
        virtual void ProcessQuest(Quest const* quest, WorldObject* questGiver);
        // Called by QuestAction::ProcessQuests at the end of a conversation.
        // Accept any quest the giver offers that is ready to take, regardless
        // of whether something was handed in this pass. The master-driven path
        // reaches here too, so opening a giver accepts the quest in its dialog.
        virtual void ProcessQuestsDone(WorldObject* questGiver);
        void AcceptAvailableQuests(WorldObject* questGiver);

    private:
        void TurnInQuest(Quest const* quest, WorldObject* questGiver, ostringstream& out);
        void RewardNoItem(Quest const* quest, WorldObject* questGiver, ostringstream& out);
        void RewardSingleItem(Quest const* quest, WorldObject* questGiver, ostringstream& out);
        void AskToSelectReward(Quest const* quest, WorldObject* questGiver, ostringstream& out);
    };

    // Proactively looks for a nearby quest giver (NPC or game object) that has
    // at least one finished quest ready to hand in and turns it in. Unlike the
    // "talk to quest giver" action this does not need the master to interact
    // first, so bots standing next to a completed quest objective finish it on
    // their own. Reuses TalkToQuestGiverAction's reward handling unchanged.
    class TurnInNearbyQuestsAction : public TalkToQuestGiverAction {
    public:
        TurnInNearbyQuestsAction(PlayerbotAI* ai) : TalkToQuestGiverAction(ai) { name = "turn in nearby quests"; }
        virtual bool Execute(Event event);

    private:
        bool ProcessQuestsIfReady(WorldObject* questGiver);
    };

    // Handles a master whisper containing only a reward number (1, 2, ...)
    // after the bot asked which reward to take. Returns true if the message
    // was consumed as a reward choice.
    bool HandleRewardChoiceReply(Player* bot, uint32 choice, Player* master);

}