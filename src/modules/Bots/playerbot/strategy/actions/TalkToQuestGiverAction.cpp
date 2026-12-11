#include <sstream>
#include <ctime>
#include "botpch.h"
#include "../../playerbot.h"
#include "../../AiFactory.h"
#include "TalkToQuestGiverAction.h"


using namespace ai;

namespace
{
    // Reward-selection roles. A talent tab is mapped to one of these; the
    // class default is used when the bot has no clear main tab or when the
    // current-tab scoring cannot separate the candidates.
    enum RewardRole
    {
        REWARD_ROLE_TANK = 0,
        REWARD_ROLE_HEAL,
        REWARD_ROLE_MELEE_DPS,
        REWARD_ROLE_CASTER_DPS
    };

    struct RewardCandidate
    {
        uint8 index;
        ItemPrototype const* proto;
        bool usable;
        int score;
        int defaultScore;
    };

    // Same class-weapon table as PlayerbotFactory::CanEquipWeapon. Weapon
    // skill is deliberately ignored here: a bot may simply not have trained
    // that weapon yet, so only the class weapon list is authoritative.
    bool ClassSupportsWeapon(uint8 cls, uint32 subClass)
    {
        switch (cls)
        {
        case CLASS_PRIEST:
            return subClass == ITEM_SUBCLASS_WEAPON_STAFF ||
                   subClass == ITEM_SUBCLASS_WEAPON_WAND ||
                   subClass == ITEM_SUBCLASS_WEAPON_MACE;
        case CLASS_MAGE:
        case CLASS_WARLOCK:
            return subClass == ITEM_SUBCLASS_WEAPON_STAFF ||
                   subClass == ITEM_SUBCLASS_WEAPON_WAND ||
                   subClass == ITEM_SUBCLASS_WEAPON_DAGGER ||
                   subClass == ITEM_SUBCLASS_WEAPON_SWORD;
        case CLASS_WARRIOR:
            return subClass == ITEM_SUBCLASS_WEAPON_MACE2 ||
                   subClass == ITEM_SUBCLASS_WEAPON_AXE ||
                   subClass == ITEM_SUBCLASS_WEAPON_POLEARM ||
                   subClass == ITEM_SUBCLASS_WEAPON_SWORD2 ||
                   subClass == ITEM_SUBCLASS_WEAPON_MACE ||
                   subClass == ITEM_SUBCLASS_WEAPON_SWORD ||
                   subClass == ITEM_SUBCLASS_WEAPON_GUN ||
                   subClass == ITEM_SUBCLASS_WEAPON_CROSSBOW ||
                   subClass == ITEM_SUBCLASS_WEAPON_BOW ||
                   subClass == ITEM_SUBCLASS_WEAPON_THROWN;
        case CLASS_PALADIN:
            return subClass == ITEM_SUBCLASS_WEAPON_MACE2 ||
                   subClass == ITEM_SUBCLASS_WEAPON_SWORD2 ||
                   subClass == ITEM_SUBCLASS_WEAPON_MACE ||
                   subClass == ITEM_SUBCLASS_WEAPON_AXE2 ||
                   subClass == ITEM_SUBCLASS_WEAPON_SWORD;
        case CLASS_SHAMAN:
            return subClass == ITEM_SUBCLASS_WEAPON_MACE ||
                   subClass == ITEM_SUBCLASS_WEAPON_AXE ||
                   subClass == ITEM_SUBCLASS_WEAPON_FIST ||
                   subClass == ITEM_SUBCLASS_WEAPON_MACE2 ||
                   subClass == ITEM_SUBCLASS_WEAPON_AXE2 ||
                   subClass == ITEM_SUBCLASS_WEAPON_DAGGER ||
                   subClass == ITEM_SUBCLASS_WEAPON_STAFF;
        case CLASS_DRUID:
            return subClass == ITEM_SUBCLASS_WEAPON_MACE ||
                   subClass == ITEM_SUBCLASS_WEAPON_MACE2 ||
                   subClass == ITEM_SUBCLASS_WEAPON_DAGGER ||
                   subClass == ITEM_SUBCLASS_WEAPON_STAFF;
        case CLASS_HUNTER:
            return subClass == ITEM_SUBCLASS_WEAPON_AXE2 ||
                   subClass == ITEM_SUBCLASS_WEAPON_AXE ||
                   subClass == ITEM_SUBCLASS_WEAPON_SWORD2 ||
                   subClass == ITEM_SUBCLASS_WEAPON_POLEARM ||
                   subClass == ITEM_SUBCLASS_WEAPON_FIST ||
                   subClass == ITEM_SUBCLASS_WEAPON_GUN ||
                   subClass == ITEM_SUBCLASS_WEAPON_CROSSBOW ||
                   subClass == ITEM_SUBCLASS_WEAPON_STAFF ||
                   subClass == ITEM_SUBCLASS_WEAPON_BOW;
        case CLASS_ROGUE:
            return subClass == ITEM_SUBCLASS_WEAPON_DAGGER ||
                   subClass == ITEM_SUBCLASS_WEAPON_SWORD ||
                   subClass == ITEM_SUBCLASS_WEAPON_FIST ||
                   subClass == ITEM_SUBCLASS_WEAPON_MACE ||
                   subClass == ITEM_SUBCLASS_WEAPON_GUN ||
                   subClass == ITEM_SUBCLASS_WEAPON_CROSSBOW ||
                   subClass == ITEM_SUBCLASS_WEAPON_BOW ||
                   subClass == ITEM_SUBCLASS_WEAPON_THROWN;
        default:
            return true;
        }
    }

    bool ClassCanWearArmor(uint8 cls, uint32 subClass);

    bool RewardIsUsable(Player* bot, ItemPrototype const* proto)
    {
        if (!proto)
        {
            return false;
        }

        if (proto->Class == ITEM_CLASS_WEAPON)
        {
            // Class/race/level still matter, but weapon skill does not.
            if ((proto->AllowableClass & bot->getClassMask()) == 0 ||
                (proto->AllowableRace & bot->getRaceMask()) == 0)
            {
                return false;
            }
            if (bot->getLevel() < proto->RequiredLevel)
            {
                return false;
            }
            return ClassSupportsWeapon(bot->getClass(), proto->SubClass);
        }

        // Consumables, bags and similar non-equipment rewards cannot be
        // "worn", but they are still usable. Keep them as zero-score
        // candidates so a quest offering only such items does not force a
        // master query every time.
        if (proto->InventoryType == INVTYPE_NON_EQUIP)
        {
            return true;
        }

        if (proto->Class == ITEM_CLASS_ARMOR &&
            !ClassCanWearArmor(bot->getClass(), proto->SubClass))
        {
            return false;
        }

        return bot->CanUseItem(proto) == EQUIP_ERR_OK;
    }

    // Armor type is a strong class signal even when two rewards have no
    // stat modifiers at all (e.g. low-level leather vs cloth bracers).
    int ArmorSubClassScore(uint8 cls, uint32 subClass)
    {
        int preferred = 0;
        switch (cls)
        {
        case CLASS_WARRIOR:
        case CLASS_PALADIN:
            preferred = ITEM_SUBCLASS_ARMOR_PLATE;
            break;
        case CLASS_HUNTER:
        case CLASS_SHAMAN:
            preferred = ITEM_SUBCLASS_ARMOR_MAIL;
            break;
        case CLASS_ROGUE:
        case CLASS_DRUID:
            preferred = ITEM_SUBCLASS_ARMOR_LEATHER;
            break;
        case CLASS_PRIEST:
        case CLASS_MAGE:
        case CLASS_WARLOCK:
            preferred = ITEM_SUBCLASS_ARMOR_CLOTH;
            break;
        default:
            return 0;
        }

        if ((int)subClass == preferred)
        {
            return 10;
        }
        if ((int)subClass == preferred - 1)
        {
            return 3;
        }
        return 0;
    }

    // Player::CanUseItem() does not check armor proficiency, so a caster
    // would otherwise be offered leather/mail rewards it cannot really wear.
    bool ClassCanWearArmor(uint8 cls, uint32 subClass)
    {
        if (subClass == ITEM_SUBCLASS_ARMOR_SHIELD)
        {
            return cls == CLASS_WARRIOR || cls == CLASS_PALADIN || cls == CLASS_SHAMAN;
        }
        if (subClass < ITEM_SUBCLASS_ARMOR_CLOTH || subClass > ITEM_SUBCLASS_ARMOR_PLATE)
        {
            return true;
        }

        int maxType = 0;
        switch (cls)
        {
        case CLASS_WARRIOR:
        case CLASS_PALADIN:
            maxType = ITEM_SUBCLASS_ARMOR_PLATE;
            break;
        case CLASS_HUNTER:
        case CLASS_SHAMAN:
            maxType = ITEM_SUBCLASS_ARMOR_MAIL;
            break;
        case CLASS_ROGUE:
        case CLASS_DRUID:
            maxType = ITEM_SUBCLASS_ARMOR_LEATHER;
            break;
        case CLASS_PRIEST:
        case CLASS_MAGE:
        case CLASS_WARLOCK:
            maxType = ITEM_SUBCLASS_ARMOR_CLOTH;
            break;
        default:
            return true;
        }
        return (int)subClass <= maxType;
    }

    int StatWeight(uint32 mod, RewardRole role)
    {
        switch (role)
        {
        case REWARD_ROLE_TANK:
            switch (mod)
            {
            case ITEM_MOD_STAMINA:
            case ITEM_MOD_HEALTH:
            case ITEM_MOD_DEFENSE_SKILL_RATING:
                return 10;
            case ITEM_MOD_DODGE_RATING:
            case ITEM_MOD_PARRY_RATING:
                return 8;
            case ITEM_MOD_BLOCK_RATING:
                return 6;
            case ITEM_MOD_STRENGTH:
                return 5;
            case ITEM_MOD_AGILITY:
            case ITEM_MOD_EXPERTISE_RATING:
                return 4;
            case ITEM_MOD_HIT_RATING:
            case ITEM_MOD_HIT_MELEE_RATING:
            case ITEM_MOD_HIT_RANGED_RATING:
                return 3;
            case ITEM_MOD_INTELLECT:
            case ITEM_MOD_SPIRIT:
            case ITEM_MOD_MANA:
            case ITEM_MOD_RESILIENCE_RATING:
            case ITEM_MOD_CRIT_RATING:
            case ITEM_MOD_CRIT_MELEE_RATING:
            case ITEM_MOD_CRIT_RANGED_RATING:
            case ITEM_MOD_HASTE_RATING:
            case ITEM_MOD_HASTE_MELEE_RATING:
            case ITEM_MOD_HASTE_RANGED_RATING:
                return 2;
            default:
                return 0;
            }
        case REWARD_ROLE_HEAL:
            switch (mod)
            {
            case ITEM_MOD_INTELLECT:
                return 10;
            case ITEM_MOD_SPIRIT:
                return 8;
            case ITEM_MOD_HASTE_SPELL_RATING:
            case ITEM_MOD_HASTE_RATING:
                return 7;
            case ITEM_MOD_MANA:
            case ITEM_MOD_HIT_SPELL_RATING:
            case ITEM_MOD_HIT_RATING:
            case ITEM_MOD_CRIT_SPELL_RATING:
            case ITEM_MOD_CRIT_RATING:
                return 6;
            case ITEM_MOD_STAMINA:
            case ITEM_MOD_HEALTH:
                return 2;
            default:
                return 0;
            }
        case REWARD_ROLE_MELEE_DPS:
            switch (mod)
            {
            case ITEM_MOD_AGILITY:
                return 10;
            case ITEM_MOD_STRENGTH:
                return 8;
            case ITEM_MOD_HIT_RATING:
            case ITEM_MOD_HIT_MELEE_RATING:
            case ITEM_MOD_HIT_RANGED_RATING:
            case ITEM_MOD_CRIT_RATING:
            case ITEM_MOD_CRIT_MELEE_RATING:
            case ITEM_MOD_CRIT_RANGED_RATING:
                return 7;
            case ITEM_MOD_HASTE_RATING:
            case ITEM_MOD_HASTE_MELEE_RATING:
            case ITEM_MOD_HASTE_RANGED_RATING:
            case ITEM_MOD_EXPERTISE_RATING:
                return 6;
            case ITEM_MOD_STAMINA:
            case ITEM_MOD_HEALTH:
                return 2;
            case ITEM_MOD_INTELLECT:
                return 1;
            default:
                return 0;
            }
        case REWARD_ROLE_CASTER_DPS:
            switch (mod)
            {
            case ITEM_MOD_INTELLECT:
                return 10;
            case ITEM_MOD_HIT_SPELL_RATING:
            case ITEM_MOD_HIT_RATING:
            case ITEM_MOD_CRIT_SPELL_RATING:
            case ITEM_MOD_CRIT_RATING:
            case ITEM_MOD_HASTE_SPELL_RATING:
            case ITEM_MOD_HASTE_RATING:
                return 8;
            case ITEM_MOD_SPIRIT:
                return 6;
            case ITEM_MOD_MANA:
                return 5;
            case ITEM_MOD_STAMINA:
            case ITEM_MOD_HEALTH:
                return 2;
            default:
                return 0;
            }
        }
        return 0;
    }

    int ScoreReward(ItemPrototype const* proto, uint8 cls, RewardRole role)
    {
        if (!proto)
        {
            return 0;
        }

        int score = 0;
        for (uint32 i = 0; i < MAX_ITEM_PROTO_STATS; ++i)
        {
            if (proto->ItemStat[i].ItemStatValue > 0)
            {
                score += StatWeight(proto->ItemStat[i].ItemStatType, role) *
                         proto->ItemStat[i].ItemStatValue;
            }
        }

        // Armor value is the primary signal for otherwise-statless armor
        // rewards: when the bot can wear both, the higher-armor one wins.
        // The class armor-type bonus is only a small tie-breaker.
        if (proto->Class == ITEM_CLASS_ARMOR)
        {
            score += ArmorSubClassScore(cls, proto->SubClass);
            if (role == REWARD_ROLE_TANK || role == REWARD_ROLE_MELEE_DPS)
            {
                score += (int)proto->Armor * 2;
            }
            else
            {
                score += (int)proto->Armor;
            }
        }

        // Weapon damage only matters for physical roles.
        if (proto->Class == ITEM_CLASS_WEAPON && proto->Delay > 0)
        {
            float dps = (proto->Damage[0].DamageMin + proto->Damage[0].DamageMax) *
                        500.0f / proto->Delay;
            if (role == REWARD_ROLE_MELEE_DPS)
            {
                score += (int)(dps * 3.0f);
            }
            else if (role == REWARD_ROLE_TANK)
            {
                score += (int)(dps * 1.0f);
            }
        }

        return score;
    }

    bool RoleForTab(uint8 cls, int tab, RewardRole& role)
    {
        switch (cls)
        {
        case CLASS_WARRIOR:
            role = (tab == 2) ? REWARD_ROLE_TANK : REWARD_ROLE_MELEE_DPS;
            return true;
        case CLASS_PALADIN:
            role = (tab == 1) ? REWARD_ROLE_TANK : REWARD_ROLE_MELEE_DPS;
            return true;
        case CLASS_PRIEST:
            role = (tab == 2) ? REWARD_ROLE_CASTER_DPS : REWARD_ROLE_HEAL;
            return true;
        case CLASS_SHAMAN:
            role = (tab == 0) ? REWARD_ROLE_CASTER_DPS :
                   (tab == 2) ? REWARD_ROLE_HEAL : REWARD_ROLE_MELEE_DPS;
            return true;
        case CLASS_DRUID:
            role = (tab == 0) ? REWARD_ROLE_CASTER_DPS :
                   (tab == 2) ? REWARD_ROLE_HEAL : REWARD_ROLE_TANK;
            return true;
        case CLASS_MAGE:
        case CLASS_WARLOCK:
            role = REWARD_ROLE_CASTER_DPS;
            return true;
        case CLASS_HUNTER:
        case CLASS_ROGUE:
            role = REWARD_ROLE_MELEE_DPS;
            return true;
        default:
            return false;
        }
    }

    RewardRole DefaultRoleForClass(uint8 cls)
    {
        switch (cls)
        {
        case CLASS_WARRIOR:
        case CLASS_PALADIN:
            return REWARD_ROLE_TANK;
        case CLASS_PRIEST:
            return REWARD_ROLE_HEAL;
        case CLASS_MAGE:
        case CLASS_WARLOCK:
        case CLASS_DRUID:
            return REWARD_ROLE_CASTER_DPS;
        case CLASS_HUNTER:
        case CLASS_ROGUE:
        case CLASS_SHAMAN:
        default:
            return REWARD_ROLE_MELEE_DPS;
        }
    }

    const char* RoleName(RewardRole role)
    {
        switch (role)
        {
        case REWARD_ROLE_TANK:       return "Tank";
        case REWARD_ROLE_HEAL:       return "Healer";
        case REWARD_ROLE_CASTER_DPS: return "Caster DPS";
        default:                     return "Melee DPS";
        }
    }

    const char* TabName(uint8 cls, int tab)
    {
        static const char* const names[][3] =
        {
            { "Arms",          "Fury",         "Protection"   }, // WARRIOR
            { "Discipline",    "Holy",         "Shadow"       }, // PRIEST
            { "Arcane",        "Fire",         "Frost"        }, // MAGE
            { "Affliction",    "Demonology",   "Destruction"  }, // WARLOCK
            { "Holy",          "Protection",   "Retribution"  }, // PALADIN
            { "Elemental",     "Enhancement",  "Restoration"  }, // SHAMAN
            { "Balance",       "Feral",        "Restoration"  }, // DRUID
            { "Beast Mastery", "Marksmanship", "Survival"     }, // HUNTER
            { "Assassination", "Combat",       "Subtlety"     }  // ROGUE
        };

        int row = -1;
        switch (cls)
        {
        case CLASS_WARRIOR: row = 0; break;
        case CLASS_PRIEST:  row = 1; break;
        case CLASS_MAGE:    row = 2; break;
        case CLASS_WARLOCK: row = 3; break;
        case CLASS_PALADIN: row = 4; break;
        case CLASS_SHAMAN:  row = 5; break;
        case CLASS_DRUID:   row = 6; break;
        case CLASS_HUNTER:  row = 7; break;
        case CLASS_ROGUE:   row = 8; break;
        }
        if (row < 0 || tab < 0 || tab > 2)
        {
            return "unknown";
        }
        return names[row][tab];
    }

    // Avoid flooding the master with the same proposal if the turn-in
    // trigger fires repeatedly while the quest stays unclaimed (test build).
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

    bool hasCurrentSpec = (bestScore > 0 && bestScore > secondScore);
    RewardRole currentRole = REWARD_ROLE_MELEE_DPS;
    if (hasCurrentSpec && !RoleForTab(cls, bestTab, currentRole))
    {
        hasCurrentSpec = false;
    }
    RewardRole defaultRole = DefaultRoleForClass(cls);

    vector<RewardCandidate> candidates;
    for (uint8 i = 0; i < count; ++i)
    {
        ItemPrototype const* proto = sObjectMgr.GetItemPrototype(quest->RewChoiceItemId[i]);
        if (!proto)
        {
            continue;
        }

        RewardCandidate candidate;
        candidate.index = i;
        candidate.proto = proto;
        candidate.usable = RewardIsUsable(bot, proto);
        candidate.score = candidate.usable ? ScoreReward(proto, cls, hasCurrentSpec ? currentRole : defaultRole) : 0;
        candidate.defaultScore = candidate.usable ? ScoreReward(proto, cls, defaultRole) : 0;
        candidates.push_back(candidate);
    }

    // Winner by current spec, then by the class default branch. A winner
    // must be strictly ahead of every other usable candidate.
    int currentWinner = -1;
    int defaultWinner = -1;
    int currentBest = 0;
    int defaultBest = 0;
    bool currentTie = false;
    bool defaultTie = false;

    for (size_t i = 0; i < candidates.size(); ++i)
    {
        if (!candidates[i].usable)
        {
            continue;
        }

        int score = ScoreReward(candidates[i].proto, cls, hasCurrentSpec ? currentRole : defaultRole);
        candidates[i].score = score;
        if (score > currentBest)
        {
            currentBest = score;
            currentWinner = (int)i;
            currentTie = false;
        }
        else if (score == currentBest)
        {
            currentTie = true;
        }

        int defScore = ScoreReward(candidates[i].proto, cls, defaultRole);
        candidates[i].defaultScore = defScore;
        if (defScore > defaultBest)
        {
            defaultBest = defScore;
            defaultWinner = (int)i;
            defaultTie = false;
        }
        else if (defScore == defaultBest)
        {
            defaultTie = true;
        }
    }

    uint64 guid = bot->GetObjectGuid().GetRawValue();
    if (RecentlyReported(guid, quest->GetQuestId()))
    {
        out << "Reward pending";
        return;
    }

    ostringstream detail;
    detail << "[RewardAuto] Candidates:";
    for (size_t i = 0; i < candidates.size(); ++i)
    {
        detail << " " << (int)candidates[i].index + 1 << ":" << chat->formatItem(candidates[i].proto)
               << "(" << candidates[i].score << (candidates[i].usable ? "" : ",excluded") << ")";
    }
    ai->TellMaster(detail);

    int chosen = -1;
    const char* chosenBy = NULL;
    bool chosenByDefault = false;
    if (!currentTie && currentWinner >= 0 && currentBest > 0)
    {
        chosen = currentWinner;
        chosenBy = hasCurrentSpec ? "current talent branch" : "class default branch";
        chosenByDefault = !hasCurrentSpec;
    }
    else if (!defaultTie && defaultWinner >= 0 && defaultBest > 0)
    {
        chosen = defaultWinner;
        chosenBy = "class default branch (current branch tied)";
        chosenByDefault = true;
    }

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

        uint32 index = candidates[chosen].index;
        ItemPrototype const* item = candidates[chosen].proto;
        int shownScore = chosenByDefault ? candidates[chosen].defaultScore : candidates[chosen].score;

        if (bot->CanRewardQuest(quest, index, false))
        {
            bot->RewardQuest(quest, index, questGiver, false);

            ostringstream pick;
            pick << "[RewardAuto] " << chat->formatQuest(quest)
                 << " picked " << chat->formatItem(item)
                 << " [score " << shownScore << ", by " << chosenBy
                 << "; spec " << TabName(cls, hasCurrentSpec ? bestTab : -1)
                 << "/" << RoleName(hasCurrentSpec ? currentRole : defaultRole)
                 << "] -> rewarded and completed";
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
