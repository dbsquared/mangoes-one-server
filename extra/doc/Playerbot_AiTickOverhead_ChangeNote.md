# Playerbot AI tick overhead reduction

## Summary

Two changes that reduce the per-tick cost of the bot AI engine:

1. `SpellIdValue` now caches its result for 5 seconds instead of recalculating
   on every second boundary.
2. The AI action trace is no longer written to the server log unless
   `AiPlayerbot.LogActions` is explicitly enabled.

Neither change alters bot behaviour in combat.

## Problem

### SpellIdValue recalculated on every second boundary

`CalculatedValue::Get()` short-circuits its cache check for any interval below
2 seconds:

```cpp
time_t now = time(0);
if (!lastCheckTime || checkInterval < 2 || now - lastCheckTime >= checkInterval)
{
    lastCheckTime = now;
    value = Calculate();
}
```

`SpellIdValue` was constructed with the default interval of 1, so the
short-circuit applied and the value was recomputed at every second boundary.

This matters because of how value instances are keyed. `AI_VALUE2(type, name,
param)` expands to `context->GetValue<type>(name, param)->Get()`, and
`NamedObjectContext::create()` caches instances under the full name including
the qualifier. A bot therefore holds one `SpellIdValue` instance per distinct
spell name its active strategies reference.

Every recalculation is not a cheap lookup:

- `ChatHelper::parseItems()` parses the qualifier string
- a `PlayerbotChatHandler` is constructed
- `ChatHandler::ExtractSpellIdFromLink()` parses the link form
- the bot's entire `PlayerSpellMap` is walked, with a DBC lookup, `strlen()` and
  `Utf8FitTo()` per entry
- the pet spell map is walked as a fallback
- `Utf8toWStr()` converts the name for matching

The aggregate cost scales with bot count x distinct spell names x spell book
size, and it is paid again every second. In combat, `Engine::DoNextAction()`
evaluates `isPossible()` / `isUseful()` across many candidate actions and
targets, so the number of value reads per tick rises sharply.

### AI action trace written unconditionally

`Engine::DoNextAction()` opened with an unconditional
`LogAction("--- AI Tick ---")`, and `Engine::LogAction()` always ended in a
`sLog.outDetail()` call. Every bot on every tick therefore produced a log line,
and during combat the `A:<action> - IMPOSSIBLE` and `no actions executed` lines
add to it. The log write is pure overhead: the trace carries no gameplay
information.

## Changes

| File | Change |
|---|---|
| `strategy/values/SpellIdValue.cpp` | Pass an explicit check interval of 5 seconds to the `CalculatedValue` base |
| `PlayerbotAIConfig.h` | Add `bool logActions` |
| `PlayerbotAIConfig.cpp` | Initialise `logActions` to false and read `AiPlayerbot.LogActions` |
| `strategy/Engine.cpp` | Skip the server log write in `LogAction()` when `logActions` is off |
| `aiplayerbot.conf.dist.in` | Document `AiPlayerbot.LogActions` |

## Why the longer cache interval is safe

The concern with raising a cache interval is that a qualifier change could
return a stale value belonging to a different qualifier. That cannot happen
here:

- `NamedObjectContext::create()` keys its instance map on the full name
  including the `::qualifier` suffix, so `spell id::fireball` and
  `spell id::frostbolt` are separate objects.
- `Qualified::Qualify()` is called once, inside `create()`. A given instance's
  qualifier never changes afterwards.
- The value context is created per bot in `AiObjectContext`'s constructor with
  `shared = false`, so nothing is shared between bots.

The only observable difference is that a spell learned or removed from the bot's
spell book is picked up after up to 5 seconds instead of within the same
second. Bots do not change their spell book mid-fight.

The constructor also resets `lastCheckTime` to zero. `CalculatedValue` seeds it
with `(now - rand() % checkInterval)`, which is always shorter than a 5 second
interval, so without the reset the first `Get()` of every new value instance
would return the default-constructed 0 as the spell id and the bot would treat
the spell as unknown. The reset makes the first read perform the real lookup.

## Configuration

```
# Write the AI action trace to the server log. Disabled by default.
AiPlayerbot.LogActions = 0
```

Setting it to 1 restores the previous log output. The `action` chat command is
unaffected: `LogAction()` still fills the `lastAction` buffer before the log
write, so `GetLastAction()` keeps returning the recent action trace.

## Manual verification

1. Start the world server with bots logged in and pull them into combat.
2. Compare server tick latency before and after the change.
3. Confirm the server log no longer contains `--- AI Tick ---`,
   `A:<action> - IMPOSSIBLE` or `no actions executed` lines.
4. Send a bot the `action` command and confirm it still reports the last
   executed actions.
5. Set `AiPlayerbot.LogActions = 1`, restart, and confirm the trace lines are
   back.
6. Have a bot learn a new spell from a trainer and confirm it starts using it
   within a few seconds.

## Known limitations

- The spell name lookup inside `SpellIdValue::Calculate()` still walks the full
  spell map. Caching the resolved id removes the repeated cost, but the first
  resolution of each name is unchanged. Indexing spell names per bot would be
  the next step if more headroom is needed.
- Map updates are still serialised per map, so bots grouped on one map are
  handled by a single map updater worker. Reducing per-tick AI cost helps, but
  it does not make bot processing parallel.
- `AiPlayerbot.LogActions` defaults to off, which is a behaviour change for
  anyone relying on the trace lines in the server log.
