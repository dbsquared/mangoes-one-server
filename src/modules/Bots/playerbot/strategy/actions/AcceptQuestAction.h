#pragma once

#include <utility>
#include <vector>

#include "../Action.h"
#include "QuestAction.h"

namespace ai
{
    class AcceptAllQuestsAction : public QuestAction {
    public:
        AcceptAllQuestsAction(PlayerbotAI* ai, string name = "accept all quests") : QuestAction(ai, name) {}

    protected:
        virtual void ProcessQuest(Quest const* quest, WorldObject* questGiver);
    };

    class AcceptQuestAction : public AcceptAllQuestsAction {
    public:
        AcceptQuestAction(PlayerbotAI* ai) : AcceptAllQuestsAction(ai, "accept quest") {}
        virtual bool Execute(Event event);
    };

    /**
     * @brief Takes every quest a quest giver offers that the bot can actually take.
     *
     * Runs by default when the master opens a quest giver: the bot greets the same NPC,
     * accepts all quests that are not grey (i.e. not trivial for its level) and reports
     * the quests it could not take, with the reason, back to the master.
     */
    class AcceptQuestsAction : public QuestAction {
    public:
        AcceptQuestsAction(PlayerbotAI* ai) : QuestAction(ai, "accept quests"), skipped(0) {}
        virtual bool Execute(Event event);

    protected:
        virtual void ProcessQuest(Quest const* quest, WorldObject* questGiver);
        virtual void ProcessQuestsDone(WorldObject* questGiver);

    private:
        vector<string> accepted;
        vector<pair<string, string> > refused;
        uint32 skipped;
    };

    class AcceptQuestShareAction : public Action {
    public:
        AcceptQuestShareAction(PlayerbotAI* ai) : Action(ai, "accept quest share") {}
        virtual bool Execute(Event event);
    };
}
