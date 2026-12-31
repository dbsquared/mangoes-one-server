#include "botpch.h"
#include "../../playerbot.h"
#include "TradeStatusAction.h"
#include "TradeGiveSelector.h"
#include "DatabaseEnv.h"
#include "DBCEnums.h"

#include "../ItemVisitors.h"
#include "../../PlayerbotAIConfig.h"
#include "../../../ahbot/AhBot.h"
#include "../../RandomPlayerbotMgr.h"
#include "../../GuildTaskMgr.h"
#include "../values/ItemUsageValue.h"

#include <list>
#include <set>
#include <vector>

using namespace ai;

namespace
{
    // Spell taught by a recipe item. TBC recipes use the special "generic
    // learn" layout: spell_1 is SPELL_ID_GENERIC_LEARN and spell_2 (trigger
    // ITEM_SPELLTRIGGER_LEARN_SPELL_ID) holds the recipe spell itself.
    uint32 RecipeTaughtSpell(ItemPrototype const* proto)
    {
        if (proto->Spells[0].SpellId == SPELL_ID_GENERIC_LEARN)
        {
            return proto->Spells[1].SpellId;
        }

        for (uint32 i = 0; i < MAX_ITEM_PROTO_SPELLS; ++i)
        {
            if (proto->Spells[i].SpellId &&
                proto->Spells[i].SpellTrigger == ITEM_SPELLTRIGGER_LEARN_SPELL_ID)
            {
                return proto->Spells[i].SpellId;
            }
        }

        // Normal layout: the on-use spell itself teaches the recipe.
        SpellEntry const* spell = sSpellStore.LookupEntry(proto->Spells[0].SpellId);
        if (spell)
        {
            for (uint32 e = 0; e < MAX_EFFECT_INDEX; ++e)
            {
                if (spell->Effect[e] == SPELL_EFFECT_LEARN_SPELL)
                {
                    return spell->EffectTriggerSpell[e];
                }
            }
        }
        return 0;
    }

    // DBC-derived lookup tables for the pure trade rules, built once.
    tradegive::RuleTables const& GiveRuleTables()
    {
        static tradegive::RuleTables tables;
        static bool built = false;
        if (built)
        {
            return tables;
        }
        built = true;

        // Spells taught by trainers (npc_trainer and trainer templates). Only
        // trainer-taught recipes define the reagents a learned profession
        // needs; materials that appear only in drop or quest recipes are not
        // claimed.
        QueryResult* trainerResult = WorldDatabase.Query(
            "SELECT DISTINCT `spell` FROM `npc_trainer` UNION "
            "SELECT DISTINCT `spell` FROM `npc_trainer_template`");
        if (trainerResult)
        {
            do
            {
                Field* fields = trainerResult->Fetch();
                tables.trainerSpells.insert(fields[0].GetUInt32());
            }
            while (trainerResult->NextRow());
            delete trainerResult;
        }

        // Totem category compatibility data (type, mask).
        for (uint32 row = 0; row < sTotemCategoryStore.GetNumRows(); ++row)
        {
            TotemCategoryEntry const* category = sTotemCategoryStore.LookupEntry(row);
            if (category)
            {
                tables.totemCategories[category->Id] =
                    std::make_pair(category->TotemCategoryType, category->TotemCategoryMask);
            }
        }

        // First collect every item created directly by a profession spell, so
        // gathering professions can skip those refined goods as reagents below.
        for (uint32 row = 0; row < sSkillLineAbilityStore.GetNumRows(); ++row)
        {
            SkillLineAbilityEntry const* ability = sSkillLineAbilityStore.LookupEntry(row);
            if (!ability || !tradegive::ProfessionBit(ability->SkillLine))
            {
                continue;
            }
            SpellEntry const* spell = sSpellStore.LookupEntry(ability->Spell);
            if (!spell)
            {
                continue;
            }
            for (uint32 e = 0; e < MAX_EFFECT_INDEX; ++e)
            {
                if (spell->Effect[e] == SPELL_EFFECT_CREATE_ITEM && spell->EffectItemType[e])
                {
                    tables.craftedItems.insert(spell->EffectItemType[e]);
                }
            }
        }

        for (uint32 row = 0; row < sSkillLineAbilityStore.GetNumRows(); ++row)
        {
            SkillLineAbilityEntry const* ability = sSkillLineAbilityStore.LookupEntry(row);
            if (!ability)
            {
                continue;
            }

            uint32 bit = tradegive::ProfessionBit(ability->SkillLine);
            if (!bit)
            {
                continue;
            }

            SpellEntry const* spell = sSpellStore.LookupEntry(ability->Spell);
            if (!spell)
            {
                continue;
            }

            tables.spellProfessions[spell->ID] |= bit;

            bool gathering = tradegive::IsGatheringProfession(ability->SkillLine);
            // Trainer-taught recipes: listed in npc_trainer(_template), or
            // granted automatically when training the profession (Smelt
            // Copper and other profession-granted basics).
            bool trainerTaught =
                tables.trainerSpells.find(spell->ID) != tables.trainerSpells.end() ||
                ability->AcquireMethod == ABILITY_LEARNED_ON_GET_PROFESSION_SKILL;

            // Direct spell plus the spells it triggers (recipes commonly craft
            // through a triggered spell).
            for (uint32 pass = 0; pass <= MAX_EFFECT_INDEX; ++pass)
            {
                SpellEntry const* current = pass == 0
                    ? spell
                    : sSpellStore.LookupEntry(spell->EffectTriggerSpell[pass - 1]);
                if (!current)
                {
                    continue;
                }

                for (uint32 i = 0; i < MAX_SPELL_TOTEM_CATEGORIES; ++i)
                {
                    if (current->RequiredTotemCategoryID[i])
                    {
                        tables.totemProfessions[current->RequiredTotemCategoryID[i]] |= bit;
                    }
                }

                for (uint32 e = 0; e < MAX_EFFECT_INDEX; ++e)
                {
                    if (current->Effect[e] == SPELL_EFFECT_CREATE_ITEM && current->EffectItemType[e])
                    {
                        uint32 item = current->EffectItemType[e];
                        if (!gathering)
                        {
                            tables.producedBy[item] |= bit;
                        }
                    }
                }

                for (uint32 r = 0; r < MAX_SPELL_REAGENTS; ++r)
                {
                    int32 reagent = current->Reagent[r];
                    if (reagent <= 0 || !trainerTaught)
                    {
                        continue;
                    }
                    if (gathering && tables.craftedItems.find(uint32(reagent)) != tables.craftedItems.end())
                    {
                        continue;
                    }
                    tables.reagentProfessions[uint32(reagent)] |= bit;
                }
            }
        }
        return tables;
    }

    tradegive::ItemInfo MakeItemInfo(ItemPrototype const* proto)
    {
        tradegive::ItemInfo info;
        info.itemId = proto->ItemId;
        info.itemClass = proto->Class;
        info.subClass = proto->SubClass;
        info.quality = proto->Quality;
        info.flags = proto->Flags;
        info.startQuest = proto->StartQuest != 0;

        info.requiresLockpicking = false;
        if (LockEntry const* lockInfo = sLockStore.LookupEntry(proto->LockID))
        {
            info.requiresLockpicking =
                tradegive::LockNeedsLockpicking(lockInfo->Type, lockInfo->Index);
        }

        info.requiredLevel = proto->RequiredLevel;
        info.allowableClass = proto->AllowableClass;
        info.allowableRace = proto->AllowableRace;
        info.requiredSkill = proto->RequiredSkill;
        info.requiredSkillRank = proto->RequiredSkillRank;
        info.requiredSpell = proto->RequiredSpell;
        info.totemCategory = proto->TotemCategory;

        info.onUse = false;
        info.recipeSkill = 0;
        info.recipeTaughtSpell = 0;

        for (uint32 i = 0; i < MAX_ITEM_PROTO_SPELLS; ++i)
        {
            if (!proto->Spells[i].SpellId ||
                proto->Spells[i].SpellTrigger != ITEM_SPELLTRIGGER_ON_USE)
            {
                continue;
            }
            info.onUse = true;

            SpellEntry const* spell = sSpellStore.LookupEntry(proto->Spells[i].SpellId);
            if (!spell)
            {
                continue;
            }
            for (uint32 e = 0; e < MAX_EFFECT_INDEX; ++e)
            {
                if (spell->Effect[e] == SPELL_EFFECT_NONE)
                {
                    continue;
                }
                tradegive::Effect effect;
                effect.effect = spell->Effect[e];
                effect.aura = spell->EffectAura[e];
                effect.miscValue = spell->EffectMiscValue[e];
                info.useEffects.push_back(effect);
            }
        }

        if (proto->Class == ITEM_CLASS_RECIPE)
        {
            info.recipeSkill = tradegive::RecipeProfessionSkill(proto->SubClass);
            if (info.recipeSkill)
            {
                info.recipeTaughtSpell = RecipeTaughtSpell(proto);
            }
        }
        return info;
    }

    void FillBotInfo(Player* bot, tradegive::BotInfo& info)
    {
        info.cls = bot->getClass();
        info.race = bot->getRace();
        info.level = bot->getLevel();
        info.classMask = bot->getClassMask();
        info.raceMask = bot->getRaceMask();

        uint32 const* professionSkills = tradegive::ProfessionSkills();
        for (uint32 i = 0; i < tradegive::ProfessionSkillCount(); ++i)
        {
            uint32 value = bot->GetSkillValue(professionSkills[i]);
            if (value > 1)
            {
                info.skills[professionSkills[i]] = value;
            }
        }

        PlayerSpellMap const& spells = bot->GetSpellMap();
        for (PlayerSpellMap::const_iterator itr = spells.begin(); itr != spells.end(); ++itr)
        {
            if (itr->second.state == PLAYERSPELL_REMOVED || itr->second.disabled)
            {
                continue;
            }
            info.knownSpells.insert(itr->first);
        }
    }

    // Item ids that appear as reagents in the non-profession spells the bot
    // knows (class reagents such as Ankh or Flash Powder). Profession recipe
    // reagents are added by tradegive::CollectRecipeReagents().
    void CollectBotSpellReagents(Player* bot, tradegive::RuleTables const& tables,
                                 std::set<uint32>& reagents)
    {
        PlayerSpellMap const& spells = bot->GetSpellMap();
        for (PlayerSpellMap::const_iterator itr = spells.begin(); itr != spells.end(); ++itr)
        {
            if (itr->second.state == PLAYERSPELL_REMOVED || itr->second.disabled)
            {
                continue;
            }

            if (tables.spellProfessions.find(itr->first) != tables.spellProfessions.end())
            {
                continue;
            }

            SpellEntry const* spell = sSpellStore.LookupEntry(itr->first);
            if (!spell)
            {
                continue;
            }

            for (uint32 i = 0; i < MAX_SPELL_REAGENTS; ++i)
            {
                if (spell->Reagent[i] > 0)
                {
                    reagents.insert(uint32(spell->Reagent[i]));
                }
            }
        }
    }

    class TradeGiveItemsCollector : public IterateItemsVisitor
    {
    public:
        TradeGiveItemsCollector(Player* bot, tradegive::BotInfo const& botInfo,
                                tradegive::RuleTables const& tables,
                                std::set<uint32> const& reagents)
            : bot(bot), botInfo(botInfo), tables(tables), reagents(reagents) {}

        virtual bool Visit(Item* item)
        {
            if (!item || item->IsInTrade() || !item->CanBeTraded())
            {
                return true;
            }

            ItemPrototype const* proto = item->GetProto();
            if (!proto)
            {
                return true;
            }

            if (bot->HasQuestForItem(proto->ItemId))
            {
                return true;
            }

            tradegive::ItemInfo info = MakeItemInfo(proto);
            if (tradegive::ShouldGiveToMaster(botInfo, info, tables, reagents))
            {
                items.push_back(item);
            }
            return true;
        }

        std::list<Item*> items;

    private:
        Player* bot;
        tradegive::BotInfo const& botInfo;
        tradegive::RuleTables const& tables;
        std::set<uint32> const& reagents;
    };

    // Most valuable candidates go into the six trade slots first: recipes and
    // rare materials before common ones.
    bool CompareGiveItems(Item* left, Item* right)
    {
        ItemPrototype const* a = left->GetProto();
        ItemPrototype const* b = right->GetProto();
        if (a->Quality != b->Quality)
        {
            return a->Quality > b->Quality;
        }
        if (a->ItemLevel != b->ItemLevel)
        {
            return a->ItemLevel > b->ItemLevel;
        }
        return a->ItemId < b->ItemId;
    }
}

bool TradeStatusAction::Execute(Event event)
{
    Player* trader = bot->GetTrader();
    Player* master = GetMaster();
    if (!trader)
    {
        return false;
    }

    if (trader != master)
    {
        bot->Whisper("I'm kind of busy now", LANG_UNIVERSAL, trader->GetObjectGuid());
    }

    if (trader != master || !ai->GetSecurity()->CheckLevelFor(PLAYERBOT_SECURITY_ALLOW_ALL, true, master))
    {
        WorldPacket p;
        uint32 status = 0;
        p << status;
        bot->GetSession()->HandleCancelTradeOpcode(p);
        return false;
    }

    WorldPacket p(event.getPacket());
    p.rpos(0);
    uint32 status;
    p >> status;

    if (status == TRADE_STATUS_TRADE_ACCEPT)
    {
        WorldPacket p;
        uint32 status = 0;
        p << status;

        if (CheckTrade())
        {
            int32 botMoney = CalculateCost(bot->GetTradeData(), true);

            map<uint32, uint32> itemIds;
            for (uint32 slot = 0; slot < TRADE_SLOT_TRADED_COUNT; ++slot)
            {
                Item* item = master->GetTradeData()->GetItem((TradeSlots)slot);
                if (item)
                {
                    itemIds[item->GetProto()->ItemId] += item->GetCount();
                }
            }

            bot->GetSession()->HandleAcceptTradeOpcode(p);
            if (bot->GetTradeData())
            {
                return false;
            }

            for (map<uint32, uint32>::iterator i = itemIds.begin(); i != itemIds.end(); ++i)
            {
                sGuildTaskMgr.CheckItemTask(i->first, i->second, master, bot);
            }

            if (sRandomPlayerbotMgr.IsRandomBot(bot))
            {
                int32 lootAmount = sRandomPlayerbotMgr.GetLootAmount(bot);
                sRandomPlayerbotMgr.SetLootAmount(bot, max(0, lootAmount - botMoney * 10));
            }
            return true;
        }
    }
    else if (status == TRADE_STATUS_BEGIN_TRADE)
    {
        if (!bot->IsInFront(trader, sPlayerbotAIConfig.sightDistance, CAST_ANGLE_IN_FRONT))
        {
            bot->SetFacingToObject(trader);
        }
        BeginTrade();
        return true;
    }

    return false;
}


void TradeStatusAction::BeginTrade()
{
    WorldPacket p;
    bot->GetSession()->HandleBeginTradeOpcode(p);

    ListItemsVisitor visitor;
    IterateItems(&visitor);

    ai->TellMaster("=== Inventory ===");
    TellItems(visitor.items, visitor.soulbound);

    if (sRandomPlayerbotMgr.IsRandomBot(bot))
    {
        uint32 discount = sRandomPlayerbotMgr.GetTradeDiscount(bot);
        if (discount)
        {
            ostringstream out; out << "Discount up to: " << chat->formatMoney(discount);
            ai->TellMaster(out);
        }
    }

    // Hand over everything the master can use better than this bot can.
    OfferUnneededItems(GetMaster());
}

void TradeStatusAction::OfferUnneededItems(Player* master)
{
    // Random bots act as travelling merchants and price their items in
    // CheckTrade(). Auto-adding free items would silently change their price,
    // so the giveaway is limited to the master's own (alt) bots.
    if (!master || sRandomPlayerbotMgr.IsRandomBot(bot))
    {
        return;
    }

    TradeData* myTrade = bot->GetTradeData();
    if (!myTrade || myTrade->GetTrader() != master)
    {
        return;
    }

    bool used[TRADE_SLOT_TRADED_COUNT];
    uint32 freeSlots = 0;
    for (uint32 i = 0; i < TRADE_SLOT_TRADED_COUNT; ++i)
    {
        used[i] = myTrade->GetItem(TradeSlots(i)) != NULL;
        if (!used[i])
        {
            ++freeSlots;
        }
    }
    if (!freeSlots)
    {
        return;
    }

    tradegive::RuleTables const& tables = GiveRuleTables();
    tradegive::BotInfo botInfo;
    FillBotInfo(bot, botInfo);

    std::set<uint32> reagents;
    CollectBotSpellReagents(bot, tables, reagents);
    tradegive::CollectRecipeReagents(botInfo, tables, reagents);

    TradeGiveItemsCollector collector(bot, botInfo, tables, reagents);
    IterateItems(&collector, ITERATE_ITEMS_IN_BAGS);
    if (collector.items.empty())
    {
        return;
    }

    collector.items.sort(CompareGiveItems);

    uint32 offered = 0;
    uint32 remaining = 0;
    for (std::list<Item*>::iterator i = collector.items.begin(); i != collector.items.end(); ++i)
    {
        uint32 slot = 0;
        while (slot < TRADE_SLOT_TRADED_COUNT && used[slot])
        {
            ++slot;
        }
        if (slot >= TRADE_SLOT_TRADED_COUNT)
        {
            ++remaining;
            continue;
        }

        Item* item = *i;

        // Only queue the packet and let the bot session pump it through
        // HandleSetTradeItemOpcode: that handler rejects an item already present
        // in TradeData as a dupe attempt and cancels the trade, so the slot must
        // be recorded by the handler itself, not pre-set here.
        WorldPacket* const packet = new WorldPacket(CMSG_SET_TRADE_ITEM, 3);
        *packet << (uint8) slot << (uint8) item->GetBagSlot() << (uint8) item->GetSlot();
        bot->GetSession()->QueuePacket(packet);

        used[slot] = true;
        ++offered;
    }

    ostringstream out;
    out << "Trading you " << offered << " stack(s) of items I don't need";
    if (remaining)
    {
        out << " (" << remaining << " more left, trade me again for the rest)";
    }
    out << ".";
    ai->TellMaster(out);
}

bool TradeStatusAction::CheckTrade()
{
    if (!sRandomPlayerbotMgr.IsRandomBot(bot))
    {
        return true;
    }

    Player* master = GetMaster();
    if (!bot->GetTradeData() || !master->GetTradeData())
    {
        return false;
    }

    for (uint32 slot = 0; slot < TRADE_SLOT_TRADED_COUNT; ++slot)
    {
        Item* item = bot->GetTradeData()->GetItem((TradeSlots)slot);
        if (item && !auctionbot.GetSellPrice(item->GetProto()))
        {
            ostringstream out;
            out << chat->formatItem(item->GetProto()) << " - This is not for sale";
            ai->TellMaster(out);
            return false;
        }

        item = master->GetTradeData()->GetItem((TradeSlots)slot);
        if (item)
        {
            ostringstream out; out << item->GetProto()->ItemId;
            ItemUsage usage = AI_VALUE2(ItemUsage, "item usage", out.str());
            if (!auctionbot.GetBuyPrice(item->GetProto()) || usage == ITEM_USAGE_NONE)
            {
                ostringstream out;
                out << chat->formatItem(item->GetProto()) << " - I don't need this";
                ai->TellMaster(out);
                return false;
            }
        }
    }

    int32 botItemsMoney = CalculateCost(bot->GetTradeData(), true);
    int32 botMoney = bot->GetTradeData()->GetMoney() + botItemsMoney;
    int32 playerItemsMoney = CalculateCost(master->GetTradeData(), false);
    int32 playerMoney = master->GetTradeData()->GetMoney() + playerItemsMoney;

    if (!botMoney && !playerMoney)
    {
        return true;
    }

    if (!botItemsMoney && !playerItemsMoney)
    {
        ai->TellMaster("There are no items to trade");
        return false;
    }

    int32 discount = min(botItemsMoney, (int32)sRandomPlayerbotMgr.GetTradeDiscount(bot));
    botMoney = max(0, botMoney - discount);

    if (playerMoney >= botMoney)
    {
        switch (urand(0, 4)) {
        case 0:
            ai->TellMaster("A pleasure doing business with you");
            break;
        case 1:
            ai->TellMaster("Fair trade");
            break;
        case 2:
            ai->TellMaster("Thanks");
            break;
        case 3:
            ai->TellMaster("Off with you");
            break;
        }
        return true;
    }

    ostringstream out;
    out << "I want " << chat->formatMoney(botMoney - playerMoney) << " for this";
    ai->TellMaster(out);
    return false;
}

int32 TradeStatusAction::CalculateCost(TradeData* data, bool sell)
{
    if (!data)
    {
        return 0;
    }

    uint32 sum = 0;
    for (uint32 slot = 0; slot < TRADE_SLOT_TRADED_COUNT; ++slot)
    {
        Item* item = data->GetItem((TradeSlots)slot);
        if (!item)
        {
            continue;
        }

        ItemPrototype const* proto = item->GetProto();
        if (!proto)
        {
            continue;
        }

        if (proto->Quality < ITEM_QUALITY_NORMAL)
        {
            return 0;
        }

        if (sell)
        {
            sum += item->GetCount() * auctionbot.GetSellPrice(proto) * sRandomPlayerbotMgr.GetSellMultiplier(bot);
        }
        else
        {
            sum += item->GetCount() * auctionbot.GetBuyPrice(proto) * sRandomPlayerbotMgr.GetBuyMultiplier(bot);
        }
    }

    return sum;
}
