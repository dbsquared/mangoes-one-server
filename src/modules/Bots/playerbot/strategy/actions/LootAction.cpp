#include "botpch.h"
#include "../../playerbot.h"
#include "LootAction.h"

#include "../../LootObjectStack.h"
#include "../../PlayerbotAIConfig.h"
#include "../../../ahbot/AhBot.h"
#include "../../RandomPlayerbotMgr.h"
#include "../values/ItemUsageValue.h"
#include "../../GuildTaskMgr.h"
#include "../values/LootStrategyValue.h"

using namespace ai;

bool LootAction::Execute(Event event)
{
    if (!AI_VALUE(bool, "has available loot"))
    {
        return false;
    }

    LootObject prevLoot = AI_VALUE(LootObject, "loot target");
    LootObject const& lootObject = AI_VALUE(LootObjectStack*, "available loot")->GetLoot(sPlayerbotAIConfig.lootDistance);

    if (!prevLoot.IsEmpty() && prevLoot.guid != lootObject.guid)
    {
        bot->GetSession()->DoLootRelease(prevLoot.guid);
    }

    context->GetValue<LootObject>("loot target")->Set(lootObject);
    return true;
}

enum ProfessionSpells
{
    ALCHEMY                      = 2259,
    BLACKSMITHING                = 2018,
    COOKING                      = 2550,
    ENCHANTING                   = 7411,
    ENGINEERING                  = 49383,
    FIRST_AID                    = 3273,
    FISHING                      = 7620,
    HERB_GATHERING               = 2366,
    INSCRIPTION                  = 45357,
    JEWELCRAFTING                = 25229,
    MINING                       = 2575,
    SKINNING                     = 8613,
    TAILORING                    = 3908
};

bool OpenLootAction::Execute(Event event)
{
    LootObject lootObject = AI_VALUE(LootObject, "loot target");
    bool result = DoLoot(lootObject);
    if (result)
    {
        AI_VALUE(LootObjectStack*, "available loot")->Remove(lootObject.guid);
        context->GetValue<LootObject>("loot target")->Set(LootObject());
    }
    return result;
}

bool OpenLootAction::DoLoot(LootObject& lootObject)
{
    if (lootObject.IsEmpty())
    {
        return false;
    }

    Creature* creature = ai->GetCreature(lootObject.guid);
    if (creature && bot->GetDistance(creature) > INTERACTION_DISTANCE)
    {
        return false;
    }

    if (creature && creature->HasFlag(UNIT_DYNAMIC_FLAGS, UNIT_DYNFLAG_LOOTABLE))
    {
        bot->GetMotionMaster()->Clear();
        WorldPacket packet(CMSG_LOOT, 8);
        packet << lootObject.guid;
        bot->GetSession()->HandleLootOpcode(packet);
        return true;
    }

    if (creature)
    {
        SkillType skill = creature->GetCreatureInfo()->GetRequiredLootSkill();
        if (!CanOpenLock(skill, lootObject.reqSkillValue))
        {
            return false;
        }

        bot->GetMotionMaster()->Clear();
        switch (skill)
        {
        case SKILL_ENGINEERING:
            return ai->HasSkill(SKILL_ENGINEERING) ? ai->CastSpell(ENGINEERING, creature) : false;
        case SKILL_HERBALISM:
            return ai->HasSkill(SKILL_HERBALISM) ? ai->CastSpell(32605, creature) : false;
        case SKILL_MINING:
            return ai->HasSkill(SKILL_MINING) ? ai->CastSpell(32606, creature) : false;
        default:
            return ai->HasSkill(SKILL_SKINNING) ? ai->CastSpell(SKINNING, creature) : false;
        }
    }

    GameObject* go = ai->GetGameObject(lootObject.guid);
    if (go && bot->GetDistance(go) > INTERACTION_DISTANCE)
    {
        return false;
    }

    bot->GetMotionMaster()->Clear();
    // Some herbalism/mining-classified locks (e.g. Plant Bundle, lock 259) carry
    // a zero skill requirement and can be opened by any character. Only require
    // the profession when the lock actually needs skill.
    bool const needsProfession = lootObject.reqSkillValue > 0;

    if (lootObject.skillId == SKILL_MINING)
    {
        return (!needsProfession || ai->HasSkill(SKILL_MINING)) ? ai->CastSpell(MINING, bot) : false;
    }

    if (lootObject.skillId == SKILL_HERBALISM)
    {
        return (!needsProfession || ai->HasSkill(SKILL_HERBALISM)) ? ai->CastSpell(HERB_GATHERING, bot) : false;
    }

    uint32 spellId = GetOpeningSpell(lootObject);
    if (!spellId)
    {
        return false;
    }

    return ai->CastSpell(spellId, bot);
}

uint32 OpenLootAction::GetOpeningSpell(LootObject& lootObject)
{
    GameObject* go = ai->GetGameObject(lootObject.guid);
    if (go && go->isSpawned())
    {
        return GetOpeningSpell(lootObject, go);
    }

    return 0;
}

uint32 OpenLootAction::GetOpeningSpell(LootObject& lootObject, GameObject* go)
{
    for (PlayerSpellMap::iterator itr = bot->GetSpellMap().begin(); itr != bot->GetSpellMap().end(); ++itr)
    {
        uint32 spellId = itr->first;

        if (itr->second.state == PLAYERSPELL_REMOVED || itr->second.disabled || IsPassiveSpell(spellId))
  {
      continue;
  }

        if (spellId == MINING || spellId == HERB_GATHERING)
  {
      continue;
  }

        const SpellEntry* pSpellInfo = sSpellStore.LookupEntry(spellId);
        if (!pSpellInfo)
  {
      continue;
  }

        if (CanOpenLock(lootObject, pSpellInfo, go))
        {
            return spellId;
        }
    }

    for (uint32 spellId = 0; spellId < sSpellStore.GetNumRows(); spellId++)
    {
        if (spellId == MINING || spellId == HERB_GATHERING)
        {
            continue;
        }

        const SpellEntry* pSpellInfo = sSpellStore.LookupEntry(spellId);
        if (!pSpellInfo)
  {
      continue;
  }

        if (CanOpenLock(lootObject, pSpellInfo, go))
        {
            return spellId;
        }
    }

    return sPlayerbotAIConfig.openGoSpell;
}

bool OpenLootAction::CanOpenLock(LootObject& lootObject, const SpellEntry* pSpellInfo, GameObject* go)
{
    for (int effIndex = 0; effIndex <= EFFECT_INDEX_2; effIndex++)
    {
        // Unused effect slots are 0 on ordinary open-lock spells (e.g. 6478
        // has Effect[0]=OPEN_LOCK, Effect[1]=Effect[2]=0). Skip them instead
        // of rejecting the whole spell, otherwise GetOpeningSpell() falls
        // back to openGoSpell (6477, lock type 12) and cannot open lock 43/259.
        if (pSpellInfo->Effect[effIndex] != SPELL_EFFECT_OPEN_LOCK && pSpellInfo->Effect[effIndex] != SPELL_EFFECT_SKINNING)
        {
            continue;
        }

        uint32 lockId = go->GetGOInfo()->GetLockId();
        if (!lockId)
        {
            return false;
        }

        LockEntry const *lockInfo = sLockStore.LookupEntry(lockId);
        if (!lockInfo)
        {
            return false;
        }

        bool reqKey = false;                                    // some locks not have reqs

        for(int j = 0; j < 8; ++j)
        {
            switch(lockInfo->Type[j])
            {
            /*
            case LOCK_KEY_ITEM:
                return true;
            */
            case LOCK_KEY_SKILL:
                {
                    if (uint32(pSpellInfo->EffectMiscValue[effIndex]) != lockInfo->Index[j])
                    {
                        continue;
                    }

                    uint32 skillId = SkillByLockType(LockType(lockInfo->Index[j]));
                    if (skillId == SKILL_NONE)
                    {
                        return true;
                    }

                    if (CanOpenLock(skillId, lockInfo->Skill[j]))
                    {
                        return true;
                    }
                }
            }
        }
    }

    return false;
}

bool OpenLootAction::CanOpenLock(uint32 skillId, uint32 reqSkillValue)
{
    uint32 skillValue = bot->GetSkillValue(skillId);
    return skillValue >= reqSkillValue || !reqSkillValue;
}

bool StoreLootAction::Execute(Event event)
{
    WorldPacket p(event.getPacket()); // (8+1+4+1+1+4+4+4+4+4+1)
    ObjectGuid guid;
    uint8 loot_type;
    uint32 gold = 0;
    uint8 items = 0;

    p.rpos(0);
    p >> guid;      // 8 corpse guid
    p >> loot_type; // 1 loot type

    if (p.size() > 10)
    {
        p >> gold;      // 4 money on corpse
        p >> items;     // 1 number of items on corpse
    }

    // The engine rewrites LOOT_SKINNING / LOOT_PROSPECTING / LOOT_INSIGNIA to
    // LOOT_PICKPOCKETING on the wire (see Player::SendLoot), so the loot_type in this
    // packet is 2 for every gather/skin result and cannot be used to tell the playerbot
    // "this is a gathering result, take everything". Read the real type from the Loot
    // object instead, which the engine stores before the rewrite.
    LootType realLootType = (LootType)loot_type;
    ObjectGuid lootGuid = bot->GetLootGuid();
    if (lootGuid)
    {
        Loot* realLoot = NULL;
        switch (lootGuid.GetHigh())
        {
            case HIGHGUID_GAMEOBJECT:
            {
                GameObject* go = bot->GetMap()->GetGameObject(lootGuid);
                if (go) realLoot = &go->loot;
                break;
            }
            case HIGHGUID_UNIT:
            case HIGHGUID_CORPSE:
            {
                Creature* creature = bot->GetMap()->GetCreature(lootGuid);
                if (creature) realLoot = &creature->loot;
                break;
            }
            case HIGHGUID_ITEM:
            {
                Item* item = bot->GetItemByGuid(lootGuid);
                if (item) realLoot = &item->loot;
                break;
            }
        }
        if (realLoot) realLootType = realLoot->loot_type;
    }
    bool gatheringLoot = (realLootType == LOOT_SKINNING || realLootType == LOOT_PROSPECTING);

    if (gold > 0)
    {
        WorldPacket packet(CMSG_LOOT_MONEY, 0);
        bot->GetSession()->HandleLootMoneyOpcode(packet);
    }

    for (uint8 i = 0; i < items; ++i)
    {
        uint32 itemid;
        uint32 itemcount;
        uint8 lootslot_type;
        uint8 itemindex;
        bool grab = false;

        p >> itemindex;
        p >> itemid;
        p >> itemcount;
        p.read_skip<uint32>();  // display id
        p.read_skip<uint32>();  // randomSuffix
        p.read_skip<uint32>();  // randomPropertyId
        p >> lootslot_type;     // 0 = can get, 1 = look only, 2 = master get

        // Quest items and other single-player loot are sent by the engine with
        // slot type LOOT_SLOT_OWNER (4) instead of LOOT_SLOT_NORMAL (0); see
        // LootView::operator<< in LootMgr.cpp. Accept both, otherwise the bot
        // never takes quest items, the loot never empties, and the container
        // stays stuck in the "being used" state.
        if (lootslot_type != LOOT_SLOT_NORMAL && lootslot_type != LOOT_SLOT_OWNER)
  {
      continue;
  }

        if (!gatheringLoot && !IsLootAllowed(itemid, ai))
        {
            continue;
        }

        ItemPrototype const *proto = sItemStorage.LookupEntry<ItemPrototype>(itemid);
        if (!proto)
        {
            continue;
        }

        if (sRandomPlayerbotMgr.IsRandomBot(bot))
        {
            uint32 price = itemcount * auctionbot.GetSellPrice(proto) * sRandomPlayerbotMgr.GetSellMultiplier(bot) + gold;
            uint32 lootAmount = sRandomPlayerbotMgr.GetLootAmount(bot);
            if (price)
            {
                sRandomPlayerbotMgr.SetLootAmount(bot, bot->GetGroup() ? lootAmount + price : 0);
            }

            Group* group = bot->GetGroup();
            if (group)
            {
                for (GroupReference *ref = group->GetFirstMember(); ref; ref = ref->next())
                {
                    if ( ref->getSource() != bot)
                    {
                        sGuildTaskMgr.CheckItemTask(itemid, itemcount, ref->getSource(), bot);
                    }
                }
            }
        }

        WorldPacket packet(CMSG_AUTOSTORE_LOOT_ITEM, 1);
        packet << itemindex;
        bot->GetSession()->HandleAutostoreLootItemOpcode(packet);

        ostringstream out; out << "Looting " << chat->formatItem(proto);
        ai->TellMasterNoFacing(out.str());
    }

    AI_VALUE(LootObjectStack*, "available loot")->Remove(guid);

    // release loot
    bot->GetSession()->DoLootRelease(guid);
    return true;
}

bool StoreLootAction::IsLootAllowed(uint32 itemid, PlayerbotAI *ai)
{
    AiObjectContext *context = ai->GetAiObjectContext();
    LootStrategy* lootStrategy = AI_VALUE(LootStrategy*, "loot strategy");

    set<uint32>& lootItems = AI_VALUE(set<uint32>&, "always loot list");
    if (lootItems.find(itemid) != lootItems.end())
    {
        return true;
    }

    ItemPrototype const *proto = sObjectMgr.GetItemPrototype(itemid);
    if (!proto)
    {
        return false;
    }

    uint32 max = proto->MaxCount;
    if (max > 0 && ai->GetBot()->HasItemCount(itemid, max, true))
    {
        return false;
    }

    if (proto->StartQuest)
    {
        return true;
    }

    if (proto->Bonding == BIND_QUEST_ITEM ||
        proto->Bonding == BIND_QUEST_ITEM1 ||
        proto->Class == ITEM_CLASS_QUEST)
    {
        // Quest item objectives come in two flavours: ReqItem (turn-in) and
        // ReqSource (loot source). The old loop only checked ReqItemId, so
        // ReqSource-only quest drops were silently skipped. HasQuestForItem()
        // is the same predicate the server uses in LootItem::AllowedForPlayer,
        // and covers both flavours plus the "still need more" count check.
        if (ai->GetBot()->HasQuestForItem(itemid))
        {
            return true;
        }
    }

    return lootStrategy->CanLoot(proto, context);
}

bool ReleaseLootAction::Execute(Event event)
{
    list<ObjectGuid> gos = context->GetValue<list<ObjectGuid> >("nearest game objects")->Get();
    for (list<ObjectGuid>::iterator i = gos.begin(); i != gos.end(); i++)
    {
        bot->GetSession()->DoLootRelease(*i);
    }

    list<ObjectGuid> corpses = context->GetValue<list<ObjectGuid> >("nearest corpses")->Get();
    for (list<ObjectGuid>::iterator i = corpses.begin(); i != corpses.end(); i++)
    {
        bot->GetSession()->DoLootRelease(*i);
    }

    return true;
}
