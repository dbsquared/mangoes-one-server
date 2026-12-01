# Playerbot Minimap Ping Movement

## Summary

This change teaches playerbots to walk to a location the master shift-clicks
on the minimap, to abort that walk as soon as any authorized chat command
arrives, and to reroute immediately when a new ping is received.

The three behaviours are:

1. A master shift + left-click on the minimap makes the bot walk to the
   pinged world coordinates.
2. An authorized bot chat command interrupts the walk before the command is
   executed (`~follow`, `~stay`, `~summon`, and all other master commands).
3. A new ping reroutes the bot at once; when several pings arrive in a burst,
   only the most recent one is kept.

No client AddOn is required. The feature reuses the existing client
`MSG_MINIMAP_PING` packet, the server's `WorldSession::HandleMinimapPingOpcode`
handler, and the existing master-to-bot packet forwarding chain.

## How it works

### Ping to movement

```
MSG_MINIMAP_PING
  -> PlayerbotAI::HandleMasterIncomingPacket()
  -> "minimap ping" WorldPacketTrigger
  -> WorldPacketHandlerStrategy
  -> "go to ping" Action
  -> GoToPingAction::Execute()
  -> MovementAction::MoveTo()
```

`GoToPingAction` reads the world `x, y` from the packet, resolves a walkable
`z` on the bot's current map via `UpdateGroundPositionZ()` and `Map::GetHeight()`,
rejects underwater or invalid terrain targets, switches the non-combat
strategy to `+stay` so the follow strategy cannot override the walk, whispers
`Moving to ping x,y` to the master, and calls `MoveTo()`.

### Command interruption

`PlayerbotAI` gains a `walkingToPing` flag. After `MoveTo()` succeeds the flag
is set. `PlayerbotAI::HandleCommand()` calls `InterruptMovingToPing()` once the
command is authorized, which clears the flag, clears `last movement`, clears
the motion master (unless flying), clears chase/follow unit states, and sets
the next AI check delay to zero so the command runs on the next tick.

The flag is also cleared automatically when the motion master is no longer
running a point movement, so an unrelated later command cannot stop some
other movement.

### Rerouting and latest-ping-only

`HandleMasterIncomingPacket()` sets the AI check delay to zero for a new ping
so the bot does not wait for the old `WaitForReach` delay to expire.
`PacketHandlingHelper::AddPacket()` drops any queued `MSG_MINIMAP_PING`
packets before appending the new one, so a burst of clicks keeps only the
last point. Other opcodes are unaffected.

## Files changed

| File | Change |
|---|---|
| `src/modules/Bots/CMakeLists.txt` | Add `GoToPingAction.cpp/.h` to the bot source list |
| `src/modules/Bots/playerbot/PlayerbotAI.cpp` | Register `MSG_MINIMAP_PING`, track the walk state, add `InterruptMovingToPing()`, interrupt on authorized commands, wake the AI on new pings, deduplicate queued pings |
| `src/modules/Bots/playerbot/PlayerbotAI.h` | Add the `walkingToPing` field and its accessors |
| `src/modules/Bots/playerbot/strategy/triggers/WorldPacketTriggerContext.h` | Register the `minimap ping` trigger |
| `src/modules/Bots/playerbot/strategy/generic/WorldPacketHandlerStrategy.cpp` | Map `minimap ping` to the `go to ping` action |
| `src/modules/Bots/playerbot/strategy/actions/ActionContext.h` | Register the `go to ping` action |
| `src/modules/Bots/playerbot/strategy/actions/GoToPingAction.cpp` | New action: parse coordinates, resolve `z`, switch strategy, call `MoveTo()`, set the walk flag |
| `src/modules/Bots/playerbot/strategy/actions/GoToPingAction.h` | `GoToPingAction` declaration |
| `extra/doc/Playerbot_MinimapPingMove_ChangeNote.md` | This document |

## Manual verification

1. Log in with a character that has a bot in the party.
2. Shift + left-click a walkable ground spot within the bot's react distance.
   The bot should whisper `Moving to ping x,y` and start walking.
3. While it is walking, send `~follow` or `~stay`. The bot should stop heading
   for the ping immediately and execute the new command.
4. Click ping A, then click ping B while the bot is walking. It should reroute
   to B at once. Clicking B, C, D in quick succession should leave it heading
   for D only.

## Known limitations

- The ping packet contains only `x, y` — no map id and no `z`. The bot's
  current map is used.
- Walk distance is bounded by `AiPlayerbot.ReactDistance`.
- The ping walk switches the non-combat strategy to `+stay` and does not
  restore `+follow` afterward.
- If a second ping is underwater or has invalid height, the bot keeps its
  current route.
- `UpdateAIInternal()` handles chat commands before network packets. If a
  command and a new ping arrive in the same AI tick, the ping can still
  override the command's effect.
