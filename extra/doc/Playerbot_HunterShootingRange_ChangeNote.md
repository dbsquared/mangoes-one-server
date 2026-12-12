# Playerbot hunter shooting range

## Summary

A hunter bot could shoot from melee range. That is not a bot setting, it is a
side effect of how ranged minimum range works: the server does not enforce it,
and a bot never goes through the client that does.

Two changes:

1. `CastSpellAction::isPossible()` now refuses to start an auto-repeat ranged
   spell while the bot is inside `AiPlayerbot.MinShootDistance` (default 5.0).
2. A new `hunter break away` action handles being too close: shed aggro when
   the mob is chasing the hunter, otherwise step back.

## Why the server allowed point-blank shots

Measured against this realm's own data:

| Source | Value |
| --- | --- |
| `Spell.dbc`, spell 75 (Auto Shot) | `RangeIndex = 114` |
| `SpellRange.dbc`, id 114 | `RangeMin = 0.00`, `RangeMax = 35.00` |
| In-game tooltip for Auto Shot | `5-35 yards` |
| Core `ATTACK_DISTANCE` | `5.0f` |

`Unit::_UpdateAutoRepeatSpell()` asks `Spell::CheckCast()`, which compares the
distance against `GetSpellMinRange()` only. For Auto Shot that value is
`0.00`, so `SPELL_FAILED_TOO_CLOSE` is unreachable and the cast succeeds at any
distance up to 35 yards. The 5 yard minimum shown by the tooltip is applied by
the client, and a playerbot has no client.

Expansion matters: in Classic the minimum was 8 yards, TBC reduced it to 5
yards, which equals melee range. This realm runs with `Expansion = 1` (TBC), so
5 yards is the correct value and a TBC hunter shooting at 5 yards or more is
legitimate.

## Rules

### Minimum distance

`AiPlayerbot.MinShootDistance`, default `5.0`, matching the tooltip and
`ATTACK_DISTANCE`.

- distance `>= MinShootDistance`: the shot is allowed
- distance `< MinShootDistance`: `isPossible()` returns false for
  `IsAutoRepeatRangedSpell` spells, so no Auto Shot is started or continued

Only auto-repeat ranged spells are gated. Melee classes, instant shots and
non-ranged spells are unaffected.

### What happens when the hunter gets too close

Handled by `hunter break away` (relevance 60, above the older `flee` at 49).

| Situation | Behaviour |
| --- | --- |
| target is chasing the hunter (`target->getVictim() == bot`) | shed aggro, never kite the mob through the camp |
| target is held by someone else | step back to `MinShootDistance + 3` yards |

Aggro priority when the mob is on the hunter:

1. **Misdirection** (34477) onto the group tank, if the bot knows it
2. **Feign Death** (5384), if the bot knows it
3. no tank tool available: walk to the tank and whisper the master once
4. no tank in the group: pet **Growl** (2649) taunt, then step back

The old mapping `"enemy too close for shoot" -> flee` never fired in practice:
`FleeAction::isUseful()` requires health at or below `lowHealth`, so a healthy
hunter stood in melee range and kept shooting. `hunter break away` has no such
health gate.

Every branch degrades: an unknown spell, a missing pet, no tank and no master
all fall through to backing off instead of standing still.

## Verification

Deployed on the live realm: service active, restart counter 0, no
assertion/abort, playerbot initialized, binary contains `hunter break away`.
