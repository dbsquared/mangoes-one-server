#include "botpch.h"
#include "../../playerbot.h"
#include "TradeStatusAction.h"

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
    // Profession that learns recipes of the given item subclass, or 0 when the
    // subclass is not a profession recipe (e.g. plain books).
    uint32 RecipeProfessionSkill(uint32 subClass)
    {
        switch (subClass)
        {
            case ITEM_SUBCLASS_LEATHERWORKING_PATTERN: return SKILL_LEATHERWORKING;
            case ITEM_SUBCLASS_TAILORING_PATTERN:     return SKILL_TAILORING;
            case ITEM_SUBCLASS_ENGINEERING_SCHEMATIC: return SKILL_ENGINEERING;
            case ITEM_SUBCLASS_BLACKSMITHING:         return SKILL_BLACKSMITHING;
            case ITEM_SUBCLASS_COOKING_RECIPE:        return SKILL_COOKING;
            case ITEM_SUBCLASS_ALCHEMY_RECIPE:        return SKILL_ALCHEMY;
            case ITEM_SUBCLASS_FIRST_AID_MANUAL:      return SKILL_FIRST_AID;
            case ITEM_SUBCLASS_ENCHANTING_FORMULA:    return SKILL_ENCHANTING;
            case ITEM_SUBCLASS_FISHING_MANUAL:        return SKILL_FISHING;
            case ITEM_SUBCLASS_JEWELCRAFTING_RECIPE:  return SKILL_JEWELCRAFTING;
            default:                                  return 0;
        }
    }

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

    // True when the class has the given power type and can therefore benefit
    // from effects that restore or buff it.
    bool ClassHasPower(uint8 cls, int32 power)
    {
        switch (power)
        {
            case POWER_MANA:   return cls != CLASS_WARRIOR && cls != CLASS_ROGUE;
            case POWER_RAGE:   return cls == CLASS_WARRIOR || cls == CLASS_DRUID;
            case POWER_ENERGY: return cls == CLASS_ROGUE || cls == CLASS_DRUID;
            default:           return true;
        }
    }

    bool ClassUsesStat(uint8 cls, uint32 stat)
    {
        switch (stat)
        {
            case STAT_STRENGTH:
                return cls == CLASS_WARRIOR || cls == CLASS_PALADIN || cls == CLASS_ROGUE ||
                       cls == CLASS_SHAMAN || cls == CLASS_DRUID;
            case STAT_AGILITY:
                return cls == CLASS_WARRIOR || cls == CLASS_PALADIN || cls == CLASS_HUNTER ||
                       cls == CLASS_ROGUE || cls == CLASS_SHAMAN || cls == CLASS_DRUID;
            case STAT_STAMINA:
                return true;
            case STAT_INTELLECT:
            case STAT_SPIRIT:
                return ClassHasPower(cls, POWER_MANA);
            default:
                return true;
        }
    }

    bool IsClassPower(int32 power)
    {
        return power == POWER_MANA || power == POWER_RAGE || power == POWER_ENERGY;
    }

    // True only when the effect is provably wasted on this class. Neutral,
    // unknown or universally useful effects return false so the item is kept.
    // 'evaluated' records that a class-restricted effect was inspected.
    bool EffectIsWasted(SpellEntry const* spell, uint32 eff, uint8 cls, bool& evaluated)
    {
        switch (spell->Effect[eff])
        {
            case SPELL_EFFECT_APPLY_AURA:
                switch (spell->EffectAura[eff])
                {
                    case SPELL_AURA_MOD_STAT:
                    {
                        int32 stat = spell->EffectMiscValue[eff];
                        if (stat < 0 || stat >= MAX_STATS)
                        {
                            return false;       // all stats -> useful to everyone
                        }
                        evaluated = true;
                        return !ClassUsesStat(cls, uint32(stat));
                    }
                    case SPELL_AURA_PERIODIC_ENERGIZE:
                    case SPELL_AURA_MOD_POWER_REGEN:
                    case SPELL_AURA_MOD_POWER_REGEN_PERCENT:
                    case SPELL_AURA_MOD_INCREASE_ENERGY:
                    {
                        int32 power = spell->EffectMiscValue[eff];
                        if (!IsClassPower(power))
                        {
                            return false;       // health etc. -> useful to everyone
                        }
                        evaluated = true;
                        return !ClassHasPower(cls, power);
                    }
                    default:
                        return false;
                }
            case SPELL_EFFECT_ENERGIZE:
            {
                int32 power = spell->EffectMiscValue[eff];
                if (!IsClassPower(power))
                {
                    return false;
                }
                evaluated = true;
                return !ClassHasPower(cls, power);
            }
            default:
                return false;
        }
    }

    // True when every effect of the consumed spells is a class-specific effect
    // this class cannot use (mana potion on a warrior, spirit scroll on a
    // rogue). General or unrecognised effects keep the item.
    bool ConsumableIsUseless(uint8 cls, std::vector<SpellEntry const*> const& spells)
    {
        bool evaluated = false;
        for (std::vector<SpellEntry const*>::const_iterator i = spells.begin();
             i != spells.end(); ++i)
        {
            SpellEntry const* spell = *i;
            for (uint32 eff = 0; eff < MAX_EFFECT_INDEX; ++eff)
            {
                if (spell->Effect[eff] == SPELL_EFFECT_NONE)
                {
                    continue;
                }
                if (!EffectIsWasted(spell, eff, cls, evaluated))
                {
                    return false;
                }
            }
        }
        return evaluated;
    }

    bool IsOnUseSpellItem(ItemPrototype const* proto)
    {
        for (uint32 i = 0; i < MAX_ITEM_PROTO_SPELLS; ++i)
        {
            if (proto->Spells[i].SpellId &&
                proto->Spells[i].SpellTrigger == ITEM_SPELLTRIGGER_ON_USE)
            {
                return true;
            }
        }
        return false;
    }

    // Bit of a profession skill in the masks below, 0 for unrelated skills.
    uint32 ProfessionBit(uint32 skill)
    {
        switch (skill)
        {
            case SKILL_TAILORING:      return 1 << 0;
            case SKILL_LEATHERWORKING: return 1 << 1;
            case SKILL_ENGINEERING:    return 1 << 2;
            case SKILL_BLACKSMITHING:  return 1 << 3;
            case SKILL_ALCHEMY:        return 1 << 4;
            case SKILL_ENCHANTING:     return 1 << 5;
            case SKILL_FISHING:        return 1 << 6;
            case SKILL_FIRST_AID:      return 1 << 7;
            case SKILL_COOKING:        return 1 << 8;
            case SKILL_MINING:         return 1 << 9;
            case SKILL_HERBALISM:      return 1 << 10;
            case SKILL_SKINNING:       return 1 << 11;
            default:                   return 0;
        }
    }

    // Gathering professions only gather raw resources; what they refine (the
    // bars a miner smelts) is a material for the crafting professions.
    bool IsGatheringProfession(uint32 skill)
    {
        return skill == SKILL_MINING || skill == SKILL_HERBALISM ||
               skill == SKILL_SKINNING || skill == SKILL_FISHING;
    }

    // Item ids created by profession spells (bars, ammunition, ...).
    std::set<uint32> const& CraftedItems()
    {
        static std::set<uint32> items;
        static bool built = false;
        if (built)
        {
            return items;
        }
        built = true;

        for (uint32 row = 0; row < sSkillLineAbilityStore.GetNumRows(); ++row)
        {
            SkillLineAbilityEntry const* ability = sSkillLineAbilityStore.LookupEntry(row);
            if (!ability || !ProfessionBit(ability->SkillLine))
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
                    items.insert(spell->EffectItemType[e]);
                }
            }
        }
        return items;
    }

    // Item id -> professions that consume it as a reagent, built once from the
    // skill line abilities of every profession spell (and the spells they
    // trigger, as recipes commonly craft through a triggered spell). A
    // gathering profession does not claim the items it refines itself, so a
    // miner keeps ore (reagent of smelting) but not the bars it smelts.
    typedef std::map<uint32, uint32> ItemProfessionMap;

    void AddSpellReagents(SpellEntry const* spell, uint32 bit, bool skipCrafted,
                          ItemProfessionMap& map)
    {
        std::set<uint32> const& crafted = CraftedItems();
        for (uint32 i = 0; i < MAX_SPELL_REAGENTS; ++i)
        {
            int32 reagent = spell->Reagent[i];
            if (reagent <= 0)
            {
                continue;
            }
            if (skipCrafted && crafted.find(uint32(reagent)) != crafted.end())
            {
                continue;
            }
            map[uint32(reagent)] |= bit;
        }
    }

    ItemProfessionMap const& ItemProfessions()
    {
        static ItemProfessionMap map;
        static bool built = false;
        if (built)
        {
            return map;
        }
        built = true;

        for (uint32 row = 0; row < sSkillLineAbilityStore.GetNumRows(); ++row)
        {
            SkillLineAbilityEntry const* ability = sSkillLineAbilityStore.LookupEntry(row);
            if (!ability)
            {
                continue;
            }

            uint32 bit = ProfessionBit(ability->SkillLine);
            if (!bit)
            {
                continue;
            }

            SpellEntry const* spell = sSpellStore.LookupEntry(ability->Spell);
            if (!spell)
            {
                continue;
            }

            bool skipCrafted = IsGatheringProfession(ability->SkillLine);
            AddSpellReagents(spell, bit, skipCrafted, map);
            for (uint32 e = 0; e < MAX_EFFECT_INDEX; ++e)
            {
                SpellEntry const* triggered = sSpellStore.LookupEntry(spell->EffectTriggerSpell[e]);
                if (triggered)
                {
                    AddSpellReagents(triggered, bit, skipCrafted, map);
                }
            }
        }
        return map;
    }

    // Professions whose items the bot keeps because it learned them. Only the
    // professions actually learned count: a miner keeps ore (smelting is part
    // of mining) but not the bars it smelts, as only blacksmithing and
    // engineering consume those.
    uint32 BotClaimedProfessions(Player* bot)
    {
        uint32 const skills[] =
        {
            SKILL_TAILORING, SKILL_LEATHERWORKING, SKILL_ENGINEERING,
            SKILL_BLACKSMITHING, SKILL_ALCHEMY, SKILL_ENCHANTING, SKILL_FISHING,
            SKILL_FIRST_AID, SKILL_COOKING, SKILL_MINING, SKILL_HERBALISM,
            SKILL_SKINNING
        };

        uint32 mask = 0;
        for (uint32 i = 0; i < sizeof(skills) / sizeof(skills[0]); ++i)
        {
            if (bot->GetSkillValue(skills[i]) > 0)
            {
                mask |= ProfessionBit(skills[i]);
            }
        }
        return mask;
    }

    // Spell ids that belong to a profession skill line (recipes, smelting,
    // ...). Their reagents are already handled by the profession map above;
    // only ordinary spells (class abilities with reagent costs such as Ankh or
    // Flash Powder) need the extra protection of CollectBotSpellReagents().
    std::set<uint32> const& ProfessionSpells()
    {
        static std::set<uint32> spells;
        static bool built = false;
        if (built)
        {
            return spells;
        }
        built = true;

        for (uint32 row = 0; row < sSkillLineAbilityStore.GetNumRows(); ++row)
        {
            SkillLineAbilityEntry const* ability = sSkillLineAbilityStore.LookupEntry(row);
            if (ability && ProfessionBit(ability->SkillLine))
            {
                spells.insert(ability->Spell);
            }
        }
        return spells;
    }

    // Item ids that appear as reagents in the non-profession spells the bot
    // knows. These stay with the bot even when no profession claims them
    // (class reagents such as Ankh or Flash Powder).
    void CollectBotSpellReagents(Player* bot, std::set<uint32>& reagents)
    {
        std::set<uint32> const& professionSpells = ProfessionSpells();
        PlayerSpellMap const& spells = bot->GetSpellMap();
        for (PlayerSpellMap::const_iterator itr = spells.begin(); itr != spells.end(); ++itr)
        {
            if (itr->second.state == PLAYERSPELL_REMOVED || itr->second.disabled)
            {
                continue;
            }

            if (professionSpells.find(itr->first) != professionSpells.end())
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
        TradeGiveItemsCollector(TradeStatusAction const* action, std::set<uint32> const& reagents)
            : action(action), reagents(reagents) {}

        virtual bool Visit(Item* item)
        {
            if (action->ShouldGiveToMaster(item, reagents))
            {
                items.push_back(item);
            }
            return true;
        }

        std::list<Item*> items;

    private:
        TradeStatusAction const* action;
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

bool TradeStatusAction::ShouldGiveToMaster(Item* item, std::set<uint32> const& reagents) const
{
    ItemPrototype const* proto = item ? item->GetProto() : NULL;
    if (!proto)
    {
        return false;
    }

    // Only free bag items the bot can actually hand over (not soulbound, not
    // already offered, not bound by enchant, ...).
    if (item->IsInTrade() || !item->CanBeTraded())
    {
        return false;
    }

    // Poor quality is vendor trash and would only flood the six trade slots.
    if (proto->Quality == ITEM_QUALITY_POOR)
    {
        return false;
    }

    // Never give away conjured items, quest starters or items a quest still needs.
    if (proto->Flags & ITEM_FLAG_CONJURED)
    {
        return false;
    }
    if (proto->StartQuest || bot->HasQuestForItem(proto->ItemId))
    {
        return false;
    }

    uint8 cls = bot->getClass();

    switch (proto->Class)
    {
        case ITEM_CLASS_TRADE_GOODS:
        case ITEM_CLASS_MISC:
        case ITEM_CLASS_REAGENT:
        {
            // Reagents for spells the bot knows (class reagents and its own
            // recipes) are needed - keep them.
            if (reagents.find(proto->ItemId) != reagents.end())
            {
                return false;
            }

            // A usable gadget (Hearthstone, lures, ...) is not a material.
            if (proto->Class == ITEM_CLASS_MISC && IsOnUseSpellItem(proto))
            {
                return false;
            }

            // Keep materials of any profession the bot learned (including the
            // raw materials of gathering professions); the rest is useless to
            // this bot and worth handing to the master.
            ItemProfessionMap const& professions = ItemProfessions();
            ItemProfessionMap::const_iterator itr = professions.find(proto->ItemId);
            uint32 itemProfessions = itr != professions.end() ? itr->second : 0;
            if (itemProfessions & BotClaimedProfessions(bot))
            {
                return false;
            }
            return true;
        }
        case ITEM_CLASS_RECIPE:
        {
            uint32 skill = RecipeProfessionSkill(proto->SubClass);
            if (!skill)
            {
                return false;
            }

            // Profession not learned: the recipe is of no use to this bot.
            if (bot->GetSkillValue(skill) == 0)
            {
                return true;
            }

            uint32 taught = RecipeTaughtSpell(proto);
            if (!taught)
            {
                return false;
            }

            // A duplicate of a recipe the bot already knows.
            return bot->HasSpell(taught);
        }
        case ITEM_CLASS_CONSUMABLE:
        {
            switch (proto->SubClass)
            {
                case ITEM_SUBCLASS_POTION:
                case ITEM_SUBCLASS_ELIXIR:
                case ITEM_SUBCLASS_FLASK:
                case ITEM_SUBCLASS_SCROLL:
                    break;
                default:
                    return false;
            }

            // Class / race / skill locked: the bot can never use it.
            if ((proto->AllowableClass & bot->getClassMask()) == 0)
            {
                return true;
            }
            if ((proto->AllowableRace & bot->getRaceMask()) == 0)
            {
                return true;
            }
            if (proto->RequiredSkill &&
                (bot->GetSkillValue(proto->RequiredSkill) == 0 ||
                 bot->GetSkillValue(proto->RequiredSkill) < proto->RequiredSkillRank))
            {
                return true;
            }
            if (proto->RequiredSpell && !bot->HasSpell(proto->RequiredSpell))
            {
                return true;
            }

            std::vector<SpellEntry const*> spells;
            for (uint32 i = 0; i < MAX_ITEM_PROTO_SPELLS; ++i)
            {
                if (!proto->Spells[i].SpellId ||
                    proto->Spells[i].SpellTrigger != ITEM_SPELLTRIGGER_ON_USE)
                {
                    continue;
                }
                if (SpellEntry const* spell = sSpellStore.LookupEntry(proto->Spells[i].SpellId))
                {
                    spells.push_back(spell);
                }
            }
            if (spells.empty())
            {
                return false;
            }

            return ConsumableIsUseless(cls, spells);
        }
        default:
            return false;
    }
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

    std::set<uint32> reagents;
    CollectBotSpellReagents(bot, reagents);

    TradeGiveItemsCollector collector(this, reagents);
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
