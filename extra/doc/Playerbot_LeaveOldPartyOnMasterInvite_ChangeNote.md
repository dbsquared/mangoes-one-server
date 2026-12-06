# Playerbot leaves the old party on master invite

## Summary

When a playerbot receives a group invitation from its master, it now leaves
its current party first if the master is not in that party. The bot then
accepts the invite and ends up in the master's party only.

Invitations from anyone other than the bot's master, and invitations received
while the bot is already in the master's party, keep the existing behaviour.
No configuration change is needed.

## Problem

`SMSG_GROUP_INVITE` reaches `AcceptInvitationAction`, which accepts the
pending invite through `WorldSession::HandleGroupAcceptOpcode()`. The core
accept path calls `Group::AddMember()`, whose `_addMember()` only calls
`player->SetGroup()` when the player is not in a group. If the player already
belongs to a group, it calls `SetOriginalGroup()` instead, which is the
battleground-raid bookkeeping link and does not change the player's active
group.

A bot that was in a pickup group therefore stayed in that group after
accepting the master's invite. The master saw the bot in the new group's
roster while the bot's own `GetGroup()` still pointed at the old one, so the
bot's party-follow and party-combat strategies kept running against the wrong
party.

## Change

In `AcceptInvitationAction::Execute()`, after the existing invite security
check succeeds:

1. Resolve the inviter from the pending group's leader guid (already done by
   the current code).
2. If the inviter is the bot's master (`ai->GetMaster()`) and the bot is in a
   group that is not the master's group, call `bot->RemoveFromGroup()`.
3. Continue with the unchanged accept path.

`Player::RemoveFromGroup()` delegates to the normal core group removal
(`Group::RemoveMember(guid, 0)`), so leader transfer, disband when the group
becomes too small, and the `SMSG_GROUP_LIST` update sent to the bot all follow
standard server rules. With no active group left, the following
`Group::AddMember()` takes the `SetGroup()` path and the bot truly joins the
master's party.

The security check still runs before anything else, so a player who is not
allowed to invite bots cannot make the bot abandon its party.

## Files changed

| File | Change |
|---|---|
| `src/modules/Bots/playerbot/strategy/actions/AcceptInvitationAction.h` | Leave a non-master party before accepting the master's invite |
| `extra/doc/Playerbot_LeaveOldPartyOnMasterInvite_ChangeNote.md` | This document |

## Manual verification

1. Put a bot in a party that does not contain its master. Invite the bot from
   the master. The bot should leave the old party, join the master's party,
   and its group-related behaviour should follow the master's party.
2. Invite a bot that is already in the master's party. No extra leave should
   happen; the accept and the usual `Hello` whisper behave as before.
3. Send an invite from a player who fails the invite security check. The bot
   should decline as before and remain in its current party.
4. A random bot with no master assigned should behave exactly as before when
   an arbitrary player invites it.
