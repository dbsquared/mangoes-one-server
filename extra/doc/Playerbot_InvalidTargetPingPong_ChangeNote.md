# Playerbot: stop the combat/non-combat ping-pong that interrupts every cast

## Summary

`InvalidTargetValue` no longer treats "target is beyond casting range" as an
invalid target. The distance guard now uses `AiPlayerbot.ReactDistance` (the
distance the bot is willing to travel) instead of `AiPlayerbot.SightDistance`
(the perception / casting range).

## Problem

While a bot is in combat against a mob it cannot reach in one step, it could be
seen repeatedly starting a cast and aborting it before the cast finished. The
combat log showed the AI switching between the combat and non-combat engines
dozens of times per second.

The cause was a feedback loop between three pieces that each behave reasonably
on their own:

1. `InvalidTargetValue::Calculate()` marks the current target invalid when the
   bot is farther from it than `SightDistance` (default 50). A bot that has been
   knocked back, rooted, slowed, or simply left behind by a moving fight easily
   ends up 50-70 yards away, so the target is declared invalid.

2. `CombatStrategy` reacts to the "invalid target" trigger with `drop target`
   (relevance 59). `DropTargetAction::Execute()` clears the current target and
   calls `ChangeEngine(BOT_STATE_NON_COMBAT)`, which goes through
   `ReInitCurrentEngine()` and `InterruptSpell()` — this is what cuts the cast.

3. The non-combat engine then runs `dps assist` (relevance 60) from the "not dps
   target active" trigger. `DpsTargetValue` picks the lowest-health attacker
   from the threat list with **no distance cap**, so it re-acquires the very same
   mob and calls `ChangeEngine(BOT_STATE_COMBAT)` again.

The result: `drop target` → non-combat → `dps assist` → combat → `drop target`
… every tick, and every engine switch interrupts the spell that was in flight.
The bot never finishes a cast and never actually walks towards the target,
because `reach spell` (relevance 19) is always outranked by `drop target` (59).

## Fix

`InvalidTargetValue` is the wrong place to enforce casting range. A target that
is merely far away is still a valid combat target — closing the gap is the job
of the `reach spell` / `reach melee` actions. The only distance that should make
`invalid target` true is the distance the bot cannot travel to at all, which is
`ReactDistance` (default 150), the same value `MovementAction::IsMovingAllowed()`
already uses as its hard limit.

So the distance term changes from:

```cpp
!bot->IsWithinDistInMap(target, sPlayerbotAIConfig.sightDistance) ||
```

to:

```cpp
!bot->IsWithinDistInMap(target, sPlayerbotAIConfig.reactDistance) ||
```

`drop target` keeps its relevance and still fires for the cases it was meant to
handle: the target is dead, friendly, charmed, feared, isolated, on another map,
or has no line of sight. Only the "too far but otherwise fine" case is removed,
which is exactly the case that produced the ping-pong.

## Second fix: casting range did not match the reach-spell stop threshold

After the first fix the engine stopped flapping, but a bot could still be seen
creeping back and forth instead of casting. The values trace showed it parked at
a distance of 25.0-25.5 yards from its target while `frostbolt` reported
IMPOSSIBLE on every attempt.

Two thresholds disagreed:

- `ReachTargetAction::isUseful()` stops walking when the target is within
  `spellDistance + contactDistance` (25 + 0.5 = 25.5 by default).
- `CastSpellAction::isPossible()` required `distance <= range`, where `range`
  is `spellDistance` (25).

The band between 25.0 and 25.5 was therefore dead: `reach spell` considered the
bot close enough and stopped, while the cast still found the target out of range.
The bot hovered on that boundary and drifted with the target.

`CastSpellAction::isPossible()` now applies the same `contactDistance` tolerance,
so both thresholds coincide at `spellDistance + contactDistance`:

```cpp
if (AI_VALUE2(float, "distance", GetTargetName()) > range + sPlayerbotAIConfig.contactDistance)
{
    return false;
}
```

`CastMeleeSpellAction` sets `range = ATTACK_DISTANCE`; the added tolerance there
is 0.5 yards and does not change melee behaviour in any meaningful way.

## Behaviour changes

- A bot that is 50-150 yards from a live, valid target now keeps the target and
  uses `reach spell` / `reach melee` to close the distance instead of dropping
  the target and flipping engine state every tick.
- Targets beyond `ReactDistance` are still dropped as before.
- No config keys are added or changed. The defaults (`SightDistance` 50,
  `ReactDistance` 150) are used by existing installations without any edit.

## Not in scope

- `DpsTargetValue`'s lack of a distance cap is left as is. With the engine
  thrash removed this is no longer harmful, and tightening target selection
  would change which mobs bots pick, which is a separate decision.
- Whether `drop target` should also avoid interrupting a cast outright was not
  pursued; fixing the false-invalid condition removes the interruptions without
  touching the engine-switch path.
