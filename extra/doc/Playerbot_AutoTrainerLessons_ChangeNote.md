# Playerbot: follow the master to the trainer and learn every available spell

## Summary

When the master opens a conversation with a trainer, bots now greet the same
trainer and buy every spell the trainer can teach them. A single report is sent
to the master listing what was learned, and a separate error is sent when a
spell is affordable by the trainer's requirements but too expensive for the
bot's purse.

## Problem

The AI already reacts to the master's `CMSG_GOSSIP_HELLO` /
`CMSG_QUESTGIVER_HELLO` by running the `trainer` action, but that action only
printed the trainer's spell list. Learning required an explicit `~trainer learn`
command, and the old `Learn()` helper silently skipped spells when the bot was
short on money. The master therefore had to babysit every bot at every trainer.

## Fix

`TrainerAction::Execute()` now distinguishes the automatic gossip event from a
chat command:

- On a gossip event with no command parameter it calls `LearnAll()` instead of
  printing the list. The creature GUID is taken from the master's packet, with
  the master's current selection as a fallback, so the bot follows the NPC the
  master actually clicked.
- The bot greets that NPC (when it is close enough to interact), faces it, and
  marks it as talked to before buying.
- `LearnAll()` merges the creature's own trainer list and its trainer template
  list, de-duplicating spell IDs. It buys every spell whose trainer state is
  `TRAINER_SPELL_GREEN`, applying the same reputation discount and money check
  as the server's trainer handler.
- Trainer ranks form chains: a higher rank can be red until a lower rank is
  learned. The buy loop repeats until a pass learns nothing (at most eight
  passes), so chained ranks are bought in one visit.
- Every purchase uses `Player::learnSpell()` (the same call the core trainer
  handler uses) instead of casting the training spell on the bot.
- After the visit the master gets one `Learned from <trainer>: ...` line with
  the total price, or a `No new spells to learn` line. Unaffordable spells are
  reported separately as `Error: Not enough money ...` with the missing total
  and the bot's remaining money.

Manual `~trainer` / `~trainer learn` behaviour is unchanged: it still lists
spells and only buys the optional spell ID, using the master's selection. The
only change to that path is that learning now goes through `learnSpell()` as
well.

## Files

- `src/modules/Bots/playerbot/strategy/actions/TrainerAction.h`
- `src/modules/Bots/playerbot/strategy/actions/TrainerAction.cpp`
