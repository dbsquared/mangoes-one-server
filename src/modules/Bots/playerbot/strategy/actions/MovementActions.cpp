#include "Utilities/MathDefines.h"
#include <cmath>
#include <algorithm>
#include <vector>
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
#include "MotionGenerators/PointMovementGenerator.h"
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
            bot->CastStop();
            ai->InterruptSpell();
        }

        bool generatePath = !bot->IsFlying() && !bot->IsUnderWater();
        MotionMaster &mm = *bot->GetMotionMaster();

        // Already walking to (essentially) this very point? Then leave the leg alone.
        // MovePoint() Mutate()s a fresh generator, and PointMovementGenerator::Initialize()
        // starts with owner.StopMoving() -- so re-issuing the same destination every AI
        // tick stops the bot before it ever takes a step, and it jitters in place instead
        // of travelling. Only re-issue when the destination actually moved.
        //
        // This cannot be answered from the motion stack: PointMovementGenerator is
        // one-shot and pops itself, so while the bot is still short of the point the stack
        // already reads IDLE and the guard lets the re-issue through. Diagnostics caught
        // exactly that -- ISSUE and SKIP alternating on the same destination, with the bot
        // pinned at one coordinate and moving=1 the whole time. Our own record of the last
        // destination survives the generator popping, so ask that instead.
        MovementGeneratorType genType = mm.GetCurrentMovementGeneratorType();
        if (m_hasLastMoveDest)
        {
            // Drop a stale record: if the bot is already standing on the point we last
            // issued, that leg is finished, and a slightly different destination now is a
            // genuinely new request rather than a re-issue to suppress.
            float toLastX = m_lastMoveDestX - bot->GetPositionX();
            float toLastY = m_lastMoveDestY - bot->GetPositionY();
            if (toLastX * toLastX + toLastY * toLastY <=
                    sPlayerbotAIConfig.contactDistance * sPlayerbotAIConfig.contactDistance)
            {
                m_hasLastMoveDest = false;
            }
        }

        if (m_hasLastMoveDest)
        {
            float dx = m_lastMoveDestX - x;
            float dy = m_lastMoveDestY - y;
            float dz = m_lastMoveDestZ - z;
            if (dx * dx + dy * dy + dz * dz <=
                    sPlayerbotAIConfig.contactDistance * sPlayerbotAIConfig.contactDistance)
            {
                // Same leg as before. If the bot has not moved at all since we
                // issued it, that leg is stuck: the PointMovementGenerator will
                // never reach its point and never pop, so the spline keeps the
                // movement flag set and the bot is treated as moving although it
                // is standing in place. Drop the dead generator and stop, so the
                // bot's real state (standing) matches what the core sees.
                if (m_legIssuedAt && time(0) - m_legIssuedAt >= 2)
                {
                    float pdx = bot->GetPositionX() - m_legFromX;
                    float pdy = bot->GetPositionY() - m_legFromY;
                    if (pdx * pdx + pdy * pdy <=
                            sPlayerbotAIConfig.contactDistance * sPlayerbotAIConfig.contactDistance)
                    {
                        // Clear(all=true) empties the generator stack and
                        // MotionMaster::UpdateMotion() asserts !empty(); push the
                        // static idle generator back, exactly as Initialize() does.
                        mm.Clear(false, true);
                        mm.MoveIdle();
                        bot->StopMoving(true);
                        m_legIssuedAt = time(0);
                        return false;
                    }
                }
                return true;
            }
        }


        // MotionMaster::Mutate() PUSHes a generator; it does not replace the one on top.
        // Every MovePoint() therefore leaves its predecessor on the stack, interrupted but
        // alive. When the new one-shot PointMovementGenerator reaches its target and pops,
        // the previous destination is revealed and the bot runs back to it -- which looks
        // like "returning to a cached point" and never settles while following a mover.
        // Clear the whole stack first so exactly one destination is ever pending.
        mm.Clear(false, true);
        mm.MoveIdle();

        mm.MovePoint(mapId, x, y, z, generatePath);

        m_hasLastMoveDest = true;
        m_lastMoveDestX = x;
        m_lastMoveDestY = y;
        m_lastMoveDestZ = z;
        m_legFromX = bot->GetPositionX();
        m_legFromY = bot->GetPositionY();
        m_legIssuedAt = time(0);

        AI_VALUE(LastMovement&, "last movement").Set(x, y, z, bot->GetOrientation());
        return true;
    }

    // Close enough to count as arrived: forget the pending destination, otherwise a later
    // MoveTo to a nearby-but-different point would be suppressed by the stale record.
    m_hasLastMoveDest = false;
    m_legIssuedAt = 0;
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
    // Each bot takes a bearing derived from its OWN guid, never from the group roster.
    //
    // Anything that reads the roster is unstable here, in two separate ways:
    //  - list order flips (nearest friendly players alternated between {911,10,} and
    //    {912,10,} thousands of times in one session), and
    //  - the roster itself flickers (Tall kept dropping out, leaving {10,} alone 541
    //    times), so both "which index am I" and "how many of us are there" changed
    //    underneath a bot that had not moved.
    //
    // Dividing by the member count was the subtler half of that: with Tall present Round
    // sat at 180 deg, with Tall gone Round sat at 0 deg, so Round paced between two
    // bearings while Tall -- whose slot happened to land on the same angle either way --
    // looked perfectly calm. That is exactly the "only one bot runs around" symptom.
    //
    // A fixed fan of slots keyed on the bot's own guid cannot move unless the bot does.
    // Bots added in sequence get consecutive guids, hence consecutive slots.
    const uint32 FOLLOW_SLOT_COUNT = 8;
    uint32 slot = bot->GetObjectGuid().GetCounter() % FOLLOW_SLOT_COUNT;

    return 2 * M_PI / FOLLOW_SLOT_COUNT * slot;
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

    return MoveTo(target->GetMapId(), rx, ry, rz);
}

bool FleeAction::Execute(Event event)
{
    return Flee(AI_VALUE(Unit*, "current target"));
}

bool FleeAction::isUseful()
{
    // Only run away when actually hurt. The old check fired purely on distance,
    // so any strategy that attaches "flee" to "enemy too close for spell" made
    // the bot flee from a mob that had merely stepped close - at full health,
    // over and over, each flight interrupting whatever it was casting.
    return AI_VALUE2(uint8, "health", "self target") <= sPlayerbotAIConfig.lowHealth &&
            AI_VALUE(uint8, "attacker count") > 0 &&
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
