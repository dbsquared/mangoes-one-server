#include "botpch.h"
#include "../../playerbot.h"
#include "RevealGatheringItemAction.h"

#include "../../LootObjectStack.h"
#include "../../PlayerbotAIConfig.h"
#include "Map.h"

#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "CellImpl.h"

#include <algorithm>
#include <map>
#include <set>

using namespace ai;
using namespace MaNGOS;

uint64 extractGuid(WorldPacket& packet);

/**
 * @brief Checks for any game object within a specified range of a given object
 */
class AnyGameObjectInObjectRangeCheck
{
public:
    AnyGameObjectInObjectRangeCheck(WorldObject const* obj, float range) : i_obj(obj), i_range(range) {}
    WorldObject const& GetFocusObject() const { return *i_obj; }
    bool operator()(GameObject* u)
    {
        if (u && i_obj->IsWithinDistInMap(u, i_range) && u->isSpawned() && u->GetGOInfo())
        {
            return true;
        }

        return false;
    }

private:
    WorldObject const* i_obj; /**< The object to check around */
    float i_range; /**< The range to check within */
};

/**
 * @brief Executes the action to reveal gathering items
 *
 * @param event The event that triggered the action
 * @return true if the action was executed successfully, false otherwise
 */
bool RevealGatheringItemAction::Execute(Event event)
{
    if (!bot->GetGroup())
    {
        return false;
    }

    list<GameObject*> targets;
    AnyGameObjectInObjectRangeCheck u_check(bot, sPlayerbotAIConfig.grindDistance);
    GameObjectListSearcher<AnyGameObjectInObjectRangeCheck> searcher(targets, u_check);
    Cell::VisitAllObjects((const WorldObject*)bot, searcher, sPlayerbotAIConfig.reactDistance);

    vector<GameObject*> result;
    for(list<GameObject*>::iterator tIter = targets.begin(); tIter != targets.end(); ++tIter)
    {
        GameObject* go = *tIter;
        if (!go || !go->isSpawned() || bot->GetDistance2d(go) <= sPlayerbotAIConfig.lootDistance)
        {
            continue;
        }

        if (LockEntry const *lockInfo = sLockStore.LookupEntry(go->GetGOInfo()->GetLockId()))
        {
            for (int i = 0; i < 8; ++i)
            {
                if (lockInfo->Type[i] == LOCK_KEY_SKILL)
                {
                    uint32 skillId = SkillByLockType(LockType(lockInfo->Index[i]));
                    uint32 reqSkillValue = lockInfo->Skill[i];
                    if ((skillId == SKILL_MINING || skillId == SKILL_HERBALISM) &&
                            ai->HasSkill((SkillType)skillId) && uint32(bot->GetPureSkillValue(skillId)) >= reqSkillValue)
                    {
                        result.push_back(go);
                        break;
                    }
                }
            }
        }

        if (go->GetGoType() == GAMEOBJECT_TYPE_FISHINGNODE && ai->HasSkill(SKILL_FISHING))
        {
            result.push_back(go);
        }
    }

    if (result.empty())
    {
        return false;
    }

    GameObject *go = result[urand(0, result.size() - 1)];
    if (!go) return false;

    ostringstream msg;
    msg << "I see a " << ChatHelper::formatGameobject(go) << ". ";
    switch (go->GetGoType())
    {
      case GAMEOBJECT_TYPE_CHEST:
          msg << "Let's look at it.";
          break;
      case GAMEOBJECT_TYPE_FISHINGNODE:
          msg << "Let's fish a bit.";
          break;
      default:
          msg << "Should we go nearer?";
    }

    // everything is fine, do it
    WorldPacket data(MSG_MINIMAP_PING, (8 + 4 + 4));
    data << bot->GetObjectGuid();
    data << go->GetPositionX();
    data << go->GetPositionY();
    bot->GetGroup()->BroadcastPacket(&data, true, -1, bot->GetObjectGuid());
    bot->Say(msg.str(), LANG_UNIVERSAL);

    return true; // Ensure that the method returns a value in all control paths
}

namespace
{
    // Resource node GUIDs already reported to the master for each bot.
    std::map<uint64, std::set<uint64> > reportedResourceNodes;

    // Player::UpdateGatherSkill() turns a node grey once the bot's skill reaches
    // the required (red) skill + 100.
    const uint32 RESOURCE_GRAY_SKILL_MARGIN = 100;

    // Find Herbs / Find Minerals reveal resource nodes within roughly 100 yards.
    // The server only sends game objects within the map visibility distance, so
    // the effective tracking radius is capped by that too.
    const float RESOURCE_TRACKING_RANGE = 100.0f;

    // Automatic scans are throttled to once every 5 seconds; the timer trigger
    // still ticks every second, so the scan cost is not paid on every tick.
    const time_t RESOURCE_SCAN_INTERVAL = 5;

    // Last automatic scan time per bot (raw bot GUID).
    std::map<uint64, time_t> lastResourceScan;

    struct ResourceCandidate
    {
        GameObject* go;
        float distance;
    };

    bool IsWantedGatheringNode(PlayerbotAI* ai, Player* bot, GameObject* go)
    {
        if (!go || !go->isSpawned() || !go->GetGOInfo())
        {
            return false;
        }

        LootObject loot(bot, go->GetObjectGuid());
        if (loot.IsEmpty() || !loot.GetWorldObject(bot))
        {
            return false;
        }

        if (loot.skillId != SKILL_HERBALISM && loot.skillId != SKILL_MINING)
        {
            return false;
        }

        if (!ai->HasSkill((SkillType)loot.skillId))
        {
            return false;
        }

        uint32 skillValue = uint32(bot->GetPureSkillValue(loot.skillId));
        if (skillValue < loot.reqSkillValue || skillValue >= loot.reqSkillValue + RESOURCE_GRAY_SKILL_MARGIN)
        {
            return false;
        }

        if (loot.reqItem && !bot->HasItemCount(loot.reqItem, 1))
        {
            return false;
        }

        if (loot.skillId == SKILL_MINING && !bot->HasItemCount(2901, 1))
        {
            return false;
        }

        return true;
    }

    const char* CardinalDirection(WorldObject const* from, WorldObject const* to)
    {
        // WoW world axes: +X is north, +Y is west, so east is -Y.
        float dx = to->GetPositionX() - from->GetPositionX();
        float dy = to->GetPositionY() - from->GetPositionY();
        float angle = atan2(-dy, dx); // 0 = north, +pi/2 = east
        const float sector = M_PI / 4.0f;
        if (angle >= -sector && angle < sector)
        {
            return "north";
        }
        if (angle >= sector && angle < 3 * sector)
        {
            return "east";
        }
        if (angle >= -3 * sector && angle < -sector)
        {
            return "west";
        }
        return "south";
    }

    void ReportResourceNode(PlayerbotAI* ai, GameObject* go, Player* listener)
    {
        Player* bot = ai->GetBot();
        if (!bot || !go || !listener)
        {
            return;
        }

        uint32 distance = uint32(listener->GetDistance2d(go) + 0.5f);
        ostringstream out;
        out << "Resource nearby: " << ChatHelper::formatGameobject(go)
            << " - " << distance << " yd " << CardinalDirection(listener, go) << " of you.";
        bot->Whisper(out.str(), LANG_UNIVERSAL, listener->GetObjectGuid());

        if (listener->GetSession())
        {
            WorldPacket data(MSG_MINIMAP_PING, (8 + 4 + 4));
            data << bot->GetObjectGuid();
            data << float(go->GetPositionX());
            data << float(go->GetPositionY());
            listener->GetSession()->SendPacket(&data);
        }
    }

    bool ResourceCandidateNearer(ResourceCandidate const& a, ResourceCandidate const& b)
    {
        return a.distance < b.distance;
    }
}

bool ResourceReportAction::Execute(Event event)
{
    if (!bot || !bot->IsAlive())
    {
        return false;
    }

    bool manual = (event.getSource() == "resources");
    Player* master = manual && event.getOwner() ? event.getOwner() : ai->GetMaster();
    if (!master || master->IsBeingTeleported() || bot->GetMapId() != master->GetMapId())
    {
        return false;
    }

    uint64 botGuid = bot->GetObjectGuid().GetRawValue();
    time_t now = time(0);
    if (!manual)
    {
        std::map<uint64, time_t>::iterator last = lastResourceScan.find(botGuid);
        if (last != lastResourceScan.end() && now - last->second < RESOURCE_SCAN_INTERVAL)
        {
            return false;
        }
    }
    lastResourceScan[botGuid] = now;

    float range = RESOURCE_TRACKING_RANGE;
    if (Map* map = bot->GetMap())
    {
        range = std::min(range, map->GetVisibilityDistance());
    }
    if (range <= 0.0f)
    {
        return false;
    }

    vector<ResourceCandidate> candidates;
    list<GameObject*> targets;
    AnyGameObjectInObjectRangeCheck u_check(bot, range);
    GameObjectListSearcher<AnyGameObjectInObjectRangeCheck> searcher(targets, u_check);
    Cell::VisitAllObjects((const WorldObject*)bot, searcher, range);
    for (list<GameObject*>::iterator i = targets.begin(); i != targets.end(); ++i)
    {
        GameObject* go = *i;
        if (!go || bot->GetDistance2d(go) > range || !IsWantedGatheringNode(ai, bot, go))
        {
            continue;
        }

        ResourceCandidate candidate;
        candidate.go = go;
        candidate.distance = bot->GetDistance2d(go);
        candidates.push_back(candidate);
    }
    std::sort(candidates.begin(), candidates.end(), ResourceCandidateNearer);

    std::set<uint64>& reported = reportedResourceNodes[botGuid];
    bool sent = false;
    for (vector<ResourceCandidate>::iterator i = candidates.begin(); i != candidates.end(); ++i)
    {
        uint64 goGuid = i->go->GetObjectGuid().GetRawValue();
        if (!manual && reported.count(goGuid))
        {
            continue;
        }

        ReportResourceNode(ai, i->go, master);
        reported.insert(goGuid);
        sent = true;

        // Automatic discovery reports the nearest new node once per tick.
        if (!manual)
        {
            break;
        }
    }

    if (!sent && manual)
    {
        bot->Whisper("No gatherable resource nodes nearby.", LANG_UNIVERSAL, master->GetObjectGuid());
    }

    return sent;
}
