#include "Utilities/MathDefines.h"
#include <cmath>
#include "botpch.h"
#include "../../playerbot.h"
#include "../values/LastMovementValue.h"
#include "MovementActions.h"
#include "MotionMaster.h"
#include "MovementGenerator.h"
#include "../../FleeManager.h"
#include "../../LootObjectStack.h"
#include "AddLootAction.h"
#include "../../PlayerbotAIConfig.h"
#include "MotionGenerators/TargetedMovementGenerator.h"
#include "DBCStores.h"

using namespace ai;

bool MovementAction::MoveNear(uint32 mapId, float x, float y, float z, float distance)
{
    float angle = GetFollowAngle();
    return MoveTo(mapId, x + cos(angle) * distance, y + sin(angle) * distance, z);
}

bool MovementAction::MoveNear(WorldObject* target, float distance)
{
    if (!target)
    {
        return false;
    }

    distance += target->GetObjectBoundingRadius();

    float followAngle = GetFollowAngle();
    for (float angle = followAngle; angle <= followAngle + 2 * M_PI; angle += M_PI / 4)
    {
        float x = target->GetPositionX() + cos(angle) * distance,
             y = target->GetPositionY()+ sin(angle) * distance,
             z = target->GetPositionZ();
        if (!bot->IsWithinLOS(x, y, z))
        {
            continue;
        }
        bool moved = MoveTo(target->GetMapId(), x, y, z);
        if (moved)
        {
            return true;
        }
    }
    return false;
}

bool MovementAction::CanBreakCast(bool urgent)
{
    if (!bot->IsNonMeleeSpellCasted(true))
    {
        return true;
    }

    if (urgent)
    {
        return true;
    }

    Spell* cast = bot->GetCurrentSpell(CURRENT_GENERIC_SPELL);
    if (!cast)
    {
        cast = bot->GetCurrentSpell(CURRENT_CHANNELED_SPELL);
    }

    if (!cast || !cast->m_spellInfo)
    {
        // Something is being cast but we cannot inspect it; treat it as breakable.
        return true;
    }

    Unit* castTarget = cast->m_targets.getUnitTarget();
    if (!castTarget)
    {
        // Self or ground-targeted cast; distance to a unit does not apply.
        return true;
    }

    float maxRange = GetSpellMaxRange(sSpellRangeStore.LookupEntry(cast->m_spellInfo->RangeIndex));
    if (maxRange <= 0)
    {
        // No range data (melee-range or exotic spell): do not guess, keep the cast.
        return false;
    }

    // The cast is only pointless once the target is out of the spell's real range.
    return bot->GetDistance(castTarget) > maxRange;
}

bool MovementAction::MoveTo(uint32 mapId, float x, float y, float z)
{
    if (!bot->IsUnderWater())
    {
        bot->UpdateGroundPositionZ(x, y, z);
    }

    if (!IsMovingAllowed(mapId, x, y, z))
    {
        return false;
    }

    float distance = bot->GetDistance2d(x, y);
    if (distance > sPlayerbotAIConfig.contactDistance)
    {
        WaitForReach(distance);

        if (bot->IsSitState())
        {
            bot->SetStandState(UNIT_STAND_STATE_STAND);
        }

        if (bot->GetLootGuid())
        {
            bot->SetLootGuid(ObjectGuid());
            bot->RemoveFlag(UNIT_FIELD_FLAGS, UNIT_FLAG_LOOTING);
        }

        if (bot->IsNonMeleeSpellCasted(true))
        {
            if (!CanBreakCast(urgentMove))
            {
                // Keep casting; do not move this tick.
                return false;
            }

            bot->CastStop();
            ai->InterruptSpell();
        }

        bool generatePath = !bot->IsFlying() && !bot->IsUnderWater();
        MotionMaster &mm = *bot->GetMotionMaster();
        mm.MovePoint(mapId, x, y, z, generatePath);

        AI_VALUE(LastMovement&, "last movement").Set(x, y, z, bot->GetOrientation());
        return true;
    }

    return false;
}

bool MovementAction::MoveTo(Unit* target, float distance)
{
    if (!IsMovingAllowed(target))
    {
        return false;
    }

    float bx = bot->GetPositionX();
    float by = bot->GetPositionY();
    float bz = bot->GetPositionZ();

    float tx = target->GetPositionX();
    float ty = target->GetPositionY();
    float tz = target->GetPositionZ();

    float distanceToTarget = bot->GetDistance2d(target);
    float angle = bot->GetAngle(target);
    float needToGo = distanceToTarget - distance;

    float maxDistance = sPlayerbotAIConfig.spellDistance;
    if (needToGo > 0 && needToGo > maxDistance)
    {
        needToGo = maxDistance;
    }
    else if (needToGo < 0 && needToGo < -maxDistance)
    {
        needToGo = -maxDistance;
    }

    float dx = cos(angle) * needToGo + bx;
    float dy = sin(angle) * needToGo + by;

    return MoveTo(target->GetMapId(), dx, dy, tz);
}

float MovementAction::GetFollowAngle()
{
    Player* master = GetMaster();
    Group* group = master ? master->GetGroup() : bot->GetGroup();
    if (!group)
    {
        return 0.0f;
    }

    int index = 1;
    for (GroupReference *ref = group->GetFirstMember(); ref; ref = ref->next())
    {
        if ( ref->getSource() == master)
        {
            continue;
        }

        if ( ref->getSource() == bot)
        {
            return 2 * M_PI / (group->GetMembersCount() -1) * index;
        }

        index++;
    }
    return 0;
}

bool MovementAction::IsMovingAllowed(Unit* target)
{
    if (!target)
    {
        return false;
    }

    if (bot->GetMapId() != target->GetMapId())
    {
        return false;
    }

    float distance = bot->GetDistance(target);
    if (distance > sPlayerbotAIConfig.reactDistance)
    {
        return false;
    }

    return IsMovingAllowed();
}

bool MovementAction::IsMovingAllowed(uint32 mapId, float x, float y, float z)
{
    float distance = bot->GetDistance(x, y, z);
    if (distance > sPlayerbotAIConfig.reactDistance)
    {
        return false;
    }

    return IsMovingAllowed();
}

bool MovementAction::IsMovingAllowed()
{
    if (bot->IsFrozen() || bot->IsPolymorphed() ||
            (bot->IsDead() && !bot->HasFlag(PLAYER_FLAGS, PLAYER_FLAGS_GHOST)) ||
            bot->IsBeingTeleported() ||
            bot->IsInRoots() ||
            bot->HasAuraType(SPELL_AURA_MOD_CONFUSE) || bot->IsCharmed() ||
            bot->HasAuraType(SPELL_AURA_MOD_STUN) || bot->IsFlying())
        return false;

    MotionMaster &mm = *bot->GetMotionMaster();
    return mm.GetCurrentMovementGeneratorType() != FLIGHT_MOTION_TYPE;
}

bool MovementAction::Follow(Unit* target, float distance)
{
    return Follow(target, distance, GetFollowAngle());
}

bool MovementAction::Follow(Unit* target, float distance, float angle)
{
    MotionMaster &mm = *bot->GetMotionMaster();

    if (!target)
    {
        return false;
    }

    if (bot->GetDistance2d(target->GetPositionX(), target->GetPositionY()) <= sPlayerbotAIConfig.sightDistance &&
            abs(bot->GetPositionZ() - target->GetPositionZ()) >= sPlayerbotAIConfig.spellDistance)
    {
        mm.Clear();
        float x = bot->GetPositionX(), y = bot->GetPositionY(), z = target->GetPositionZ();
        if (target->GetMapId() && bot->GetMapId() != target->GetMapId())
        {
            bot->TeleportTo(target->GetMapId(), x, y, z, bot->GetOrientation());
        }
        else
        {
            bot->Relocate(x, y, z, bot->GetOrientation());
        }
        AI_VALUE(LastMovement&, "last movement").Set(target);
        return true;
    }

    if (!IsMovingAllowed(target))
    {
        return false;
    }

    if (target->IsFriendlyTo(bot) && bot->IsMounted() && AI_VALUE(list<ObjectGuid>, "possible targets").empty())
    {
        distance += angle;
    }

    if (bot->GetDistance2d(target) <= sPlayerbotAIConfig.followDistance)
    {
        return false;
    }

    if (bot->IsSitState())
    {
        bot->SetStandState(UNIT_STAND_STATE_STAND);
    }

    if (bot->IsNonMeleeSpellCasted(true))
    {
        if (!CanBreakCast())
        {
            // Keep casting; do not follow this tick.
            return false;
        }

        bot->CastStop();
        ai->InterruptSpell();
    }

    AI_VALUE(LastMovement&, "last movement").Set(target);

    if (bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == FOLLOW_MOTION_TYPE)
    {
        Unit *currentTarget = static_cast<ChaseMovementGenerator const*>(bot->GetMotionMaster()->GetCurrent())->GetTarget();
        if (currentTarget && currentTarget->GetObjectGuid() == target->GetObjectGuid()) return false;
    }

    mm.MoveFollow(target, distance, angle);
    return true;
}

void MovementAction::WaitForReach(float distance)
{
    float delay = 1000.0f * distance / bot->GetSpeed(MOVE_RUN) + sPlayerbotAIConfig.reactDelay;

    if (delay > sPlayerbotAIConfig.maxWaitForMove)
    {
        delay = sPlayerbotAIConfig.maxWaitForMove;
    }

    Unit* target = *ai->GetAiObjectContext()->GetValue<Unit*>("current target");
    Unit* player = *ai->GetAiObjectContext()->GetValue<Unit*>("enemy player target");
    if ((player || target) && delay > sPlayerbotAIConfig.globalCoolDown)
    {
        delay = sPlayerbotAIConfig.globalCoolDown;
    }

    ai->SetNextCheckDelay((uint32)delay);
}

bool MovementAction::Flee(Unit *target)
{
    Player* master = GetMaster();
    if (!target)
    {
        target = master;
    }

    if (!target)
    {
        return false;
    }

    if (!sPlayerbotAIConfig.fleeingEnabled)
    {
        return false;
    }

    if (!IsMovingAllowed())
    {
        return false;
    }

    FleeManager manager(bot, sPlayerbotAIConfig.fleeDistance, bot->GetAngle(target) + M_PI);

    float rx, ry, rz;
    if (!manager.CalculateDestination(&rx, &ry, &rz))
    {
        return false;
    }

    // Fleeing is an emergency: it may cancel an in-progress cast.
    urgentMove = true;
    bool moved = MoveTo(target->GetMapId(), rx, ry, rz);
    urgentMove = false;
    return moved;
}

bool FleeAction::Execute(Event event)
{
    return Flee(AI_VALUE(Unit*, "current target"));
}

bool FleeAction::isUseful()
{
    return AI_VALUE(uint8, "attacker count") > 0 &&
            AI_VALUE2(float, "distance", "current target") <= sPlayerbotAIConfig.shootDistance;
}

bool RunAwayAction::Execute(Event event)
{
    return Flee(AI_VALUE(Unit*, "master target"));
}

bool MoveRandomAction::Execute(Event event)
{
    vector<WorldLocation> locs;
    list<ObjectGuid> npcs = AI_VALUE(list<ObjectGuid>, "nearest npcs");
    for (list<ObjectGuid>::iterator i = npcs.begin(); i != npcs.end(); i++)
    {
        WorldObject* target = ai->GetUnit(*i);
        if (target && bot->GetDistance(target) > sPlayerbotAIConfig.tooCloseDistance)
        {
            locs.push_back(WorldLocation(target->GetMapId(),
                                         target->Where().X(),
                                         target->Where().Y(),
                                         target->Where().Z(),
                                         target->Where().Facing()));
        }
    }

    list<ObjectGuid> players = AI_VALUE(list<ObjectGuid>, "nearest friendly players");
    for (list<ObjectGuid>::iterator i = players.begin(); i != players.end(); i++)
    {
        WorldObject* target = ai->GetUnit(*i);
        if (target && bot->GetDistance(target) > sPlayerbotAIConfig.tooCloseDistance)
        {
            locs.push_back(WorldLocation(target->GetMapId(),
                                         target->Where().X(),
                                         target->Where().Y(),
                                         target->Where().Z(),
                                         target->Where().Facing()));
        }
    }

    list<ObjectGuid> gos = AI_VALUE(list<ObjectGuid>, "nearest game objects");
    for (list<ObjectGuid>::iterator i = gos.begin(); i != gos.end(); i++)
    {
        WorldObject* target = ai->GetGameObject(*i);

        if (target && bot->GetDistance(target) > sPlayerbotAIConfig.tooCloseDistance)
        {
            locs.push_back(WorldLocation(target->GetMapId(),
                                         target->Where().X(),
                                         target->Where().Y(),
                                         target->Where().Z(),
                                         target->Where().Facing()));
        }
    }

    float distance = sPlayerbotAIConfig.grindDistance;
    Map* map = bot->GetMap();
    for (int i = 0; i < 10; ++i)
    {
        float x = bot->GetPositionX();
        float y = bot->GetPositionY();
        float z = bot->GetPositionZ();
        x += urand(0, distance) - distance / 2;
        y += urand(0, distance) - distance / 2;
        bot->UpdateGroundPositionZ(x, y, z);

        const TerrainInfo* terrain = map->GetTerrain();
        if (terrain->IsUnderWater(x, y, z) ||
            terrain->IsInWater(x, y, z))
            continue;

        float ground = map->GetHeight(x, y, z + 0.5f);
        if (ground <= INVALID_HEIGHT)
        {
            continue;
        }

        z = 0.05f + ground;
        if (abs(z - bot->GetPositionZ()) > sPlayerbotAIConfig.tooCloseDistance)
        {
            continue;
        }

        WorldLocation loc(bot->GetMapId(), x, y, z);
        locs.push_back(loc);
    }

    if (locs.empty())
    {
        return false;
    }

    WorldLocation target = locs[urand(0, locs.size() - 1)];
    return MoveNear(target.mapid, target.coord_x, target.coord_y, target.coord_z);
}

bool MoveToLootAction::Execute(Event event)
{
    LootObject loot = AI_VALUE(LootObject, "loot target");
    if (!loot.IsLootPossible(bot))
    {
        return false;
    }

    WorldObject *wo = loot.GetWorldObject(bot);
    if (!wo)
    {
        return false;
    }

    Player* master = ai->GetMaster();
    if (master && ai->HasStrategy("follow master", BOT_STATE_NON_COMBAT))
    {
        // Master started looting while this bot was already on its way: abandon the trip and
        // go back to the master rather than arriving after the loot is gone. AddLootAction
        // refuses to queue new targets while the master loots, but a target queued earlier
        // would still carry the bot away, so cancel here too.
        if (master->GetLootGuid())
        {
            AI_VALUE(LootObjectStack*, "available loot")->Clear();
            return false;
        }

        // Same range rule the queueing side applies, re-checked at the moment of moving:
        // the master may have walked off since the target was queued.
        if (master->GetDistance2d(wo) > LOOTING_MASTER_RANGE)
        {
            return false;
        }
    }

    return MoveNear(wo);
}

bool MoveOutOfEnemyContactAction::Execute(Event event)
{
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target)
    {
        return false;
    }

    return MoveNear(target, sPlayerbotAIConfig.meleeDistance);
}

bool MoveOutOfEnemyContactAction::isUseful()
{
    return AI_VALUE2(float, "distance", "current target") < (sPlayerbotAIConfig.meleeDistance + sPlayerbotAIConfig.contactDistance);
}

bool SetFacingTargetAction::Execute(Event event)
{
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target)
    {
        return false;
    }

    if (bot->IsTaxiFlying())
    {
        return true;
    }

    bot->SetFacingTo(bot->GetAngle(target));
    ai->SetNextCheckDelay(sPlayerbotAIConfig.globalCoolDown);
    return true;
}

bool SetFacingTargetAction::isUseful()
{
    return !AI_VALUE2(bool, "facing", "current target");
}
