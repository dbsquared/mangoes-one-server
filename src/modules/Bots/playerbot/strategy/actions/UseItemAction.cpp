#include "botpch.h"
#include "../../playerbot.h"
#include "UseItemAction.h"

#include "../../PlayerbotAIConfig.h"
#include "../../GearEvaluator.h"
#include "DBCStore.h"
#include <vector>
using namespace ai;

bool UseItemAction::Execute(Event event)
{
    string name = event.getParam();
    if (name.empty())
    {
        name = getName();
    }

    list<Item*> items = AI_VALUE2(list<Item*>, "inventory items", name);
    list<ObjectGuid> gos = chat->parseGameobjects(name);

    if (gos.empty())
    {
        if (items.size() > 1)
        {
            list<Item*>::iterator i = items.begin();
            Item* itemTarget = *i++;
            Item* item = *i;
            return UseItemOnItem(item, itemTarget);
        }
        else if (!items.empty())
        {
            return UseItemAuto(*items.begin());
        }
    }
    else
    {
        if (items.empty())
        {
            return UseGameObject(*gos.begin());
        }
        else
        {
            return UseItemOnGameObject(*items.begin(), *gos.begin());
        }
    }

    ai->TellMaster("No items (or game objects) available");
    return false;
}

bool UseItemAction::UseGameObject(ObjectGuid guid)
{
    GameObject* go = ai->GetGameObject(guid);
    if (!go || !go->isSpawned())
    {
        return false;
    }

    go->Use(bot);
    ostringstream out; out << "Using " << chat->formatGameobject(go);
    ai->TellMaster(out);
    return true;
}

bool UseItemAction::UseItemAuto(Item* item)
{
    return UseItem(item, ObjectGuid(), NULL);
}

bool UseItemAction::UseItemOnGameObject(Item* item, ObjectGuid go)
{
    return UseItem(item, go, NULL);
}

bool UseItemAction::UseItemOnItem(Item* item, Item* itemTarget)
{
    return UseItem(item, ObjectGuid(), itemTarget);
}

bool UseItemAction::UseItem(Item* item, ObjectGuid goGuid, Item* itemTarget)
{
    if (bot->CanUseItem(item) != EQUIP_ERR_OK)
    {
        return false;
    }

    if (bot->IsNonMeleeSpellCasted(true))
    {
        return false;
    }
    if (bot->IsInCombat())
    {
        for (int i = 0; i < MAX_ITEM_PROTO_SPELLS; ++i)
        {
            SpellEntry const *spellInfo = sSpellStore.LookupEntry(item->GetProto()->Spells[i].SpellId);
            if (spellInfo && IsNonCombatSpell(spellInfo))
            {
                return false;
            }
        }
    }
    uint8 bagIndex = item->GetBagSlot();
    uint8 slot = item->GetSlot();
    uint8 spell_count = 0;
    uint8 cast_count = 1;
    uint64 item_guid = item->GetObjectGuid().GetRawValue();
    //uint32 glyphIndex = 0;
    //uint8 unk_flags = 0;

    WorldPacket* const packet = new WorldPacket(CMSG_USE_ITEM, 1 + 1 + 1 + 4 + 8 + 4 + 1 + 8 + 1);
    *packet << bagIndex << slot << spell_count << cast_count << item_guid; //<< glyphIndex << unk_flags;

    bool targetSelected = false;
    ostringstream out; out << "Using " << chat->formatItem(item->GetProto());
    if (item->GetProto()->Stackable)
    {
        uint32 count = item->GetCount();
        if (count > 1)
        {
            out << " (" << count << " available) ";
        }
        else
        {
            out << " (the last one!)";
        }
    }

    if (goGuid)
    {
        GameObject* go = ai->GetGameObject(goGuid);
        if (go && go->isSpawned())
        {
            uint32 targetFlag = TARGET_FLAG_OBJECT;
            *packet << targetFlag << goGuid.WriteAsPacked();
            out << " on " << chat->formatGameobject(go);
            targetSelected = true;
        }
    }

    if (itemTarget)
    {
#if !defined(CLASSIC)
        if (item->GetProto()->Class == ITEM_CLASS_GEM)
        {
            bool fit = SocketItem(itemTarget, item) || SocketItem(itemTarget, item, true);
            if (!fit)
            {
                ai->TellMaster("Socket does not fit");
            }
            return fit;
        }
        else
#endif
        {
            uint32 targetFlag = TARGET_FLAG_ITEM;
            *packet << targetFlag << itemTarget->GetPackGUID();
            out << " on " << chat->formatItem(itemTarget->GetProto());
            targetSelected = true;
        }
    }

    Player* master = GetMaster();
    if (!targetSelected && item->GetProto()->Class != ITEM_CLASS_CONSUMABLE && master)
    {
        ObjectGuid masterSelection = master->GetSelectionGuid();
        if (masterSelection)
        {
            Unit* unit = ai->GetUnit(masterSelection);
            if (unit)
            {
                uint32 targetFlag = TARGET_FLAG_UNIT;
                *packet << targetFlag << masterSelection.WriteAsPacked();
                out << " on " << unit->GetName();
                targetSelected = true;
            }
        }
    }


    if (uint32 questid = item->GetProto()->StartQuest)
    {
        Quest const* qInfo = sObjectMgr.GetQuestTemplate(questid);
        if (qInfo)
        {
            WorldPacket* const packet = new WorldPacket(CMSG_QUESTGIVER_ACCEPT_QUEST, 8 + 4 + 4);
            *packet << item_guid;
            *packet << questid;
            *packet << uint32(0);
            bot->GetSession()->QueuePacket(packet); // queue the packet to get around race condition
            ostringstream out; out << "Got quest " << chat->formatQuest(qInfo);
            ai->TellMaster(out);
            return true;
        }
    }

    MotionMaster &mm = *bot->GetMotionMaster();
    mm.Clear();
    bot->clearUnitState(UNIT_STAT_CHASE);
    bot->clearUnitState(UNIT_STAT_FOLLOW);

    if (bot->isMoving())
    {
        return false;
    }

    for (int i = 0; i<MAX_ITEM_PROTO_SPELLS; i++)
    {
        uint32 spellId = item->GetProto()->Spells[i].SpellId;
        if (!spellId)
        {
            continue;
        }

        if (!ai->CanCastSpell(spellId, bot, false))
        {
            continue;
        }

        const SpellEntry* const pSpellInfo = sSpellStore.LookupEntry(spellId);
        if (pSpellInfo->Targets & TARGET_FLAG_ITEM)
        {
            Item* itemForSpell = AI_VALUE2(Item*, "item for spell", spellId);
            if (!itemForSpell)
            {
                continue;
            }

            if (itemForSpell->GetEnchantmentId(TEMP_ENCHANTMENT_SLOT))
            {
                continue;
            }

            if (bot->GetTrader())
            {
                if (selfOnly)
                {
                    return false;
                }

                *packet << (uint32)TARGET_FLAG_TRADE_ITEM << (uint8)1 << (uint64)TRADE_SLOT_NONTRADED;
                targetSelected = true;
                out << " on traded item";
            }
            else
            {
                *packet << (uint32)TARGET_FLAG_ITEM;
                packet->appendPackGUID(itemForSpell->GetObjectGuid());
                targetSelected = true;
                out << " on " << chat->formatItem(itemForSpell->GetProto());
            }

            Spell *spell = new Spell(bot, pSpellInfo, false);
            ai->WaitForSpellCast(spell);
            delete spell;
        }
        else if (!goGuid && !itemTarget)
        {
            *packet << (uint32)TARGET_FLAG_SELF;
            targetSelected = true;
            out << " on self";
        }
        break;
    }

    if (!targetSelected)
    {
        return false;
    }

    ItemPrototype const* proto = item->GetProto();
    if (proto->Class == ITEM_CLASS_CONSUMABLE && (proto->SubClass == ITEM_SUBCLASS_FOOD || proto->SubClass == ITEM_SUBCLASS_CONSUMABLE) &&
        (proto->Spells[0].SpellCategory == 11 || proto->Spells[0].SpellCategory == 59))
    {
        if (bot->IsInCombat())
        {
            return false;
        }

        ai->SetNextCheckDelay(30000);
    }
    ai->TellMaster(out);
    bot->GetSession()->QueuePacket(packet);
    return true;
}
#if !defined(CLASSIC)
bool UseItemAction::SocketItem(Item* item, Item* gem, bool replace)
{
    WorldPacket* const packet = new WorldPacket(CMSG_SOCKET_GEMS);
    *packet << item->GetObjectGuid();

    bool fits = false;
    for (uint32 enchant_slot = SOCK_ENCHANTMENT_SLOT; enchant_slot < SOCK_ENCHANTMENT_SLOT + MAX_GEM_SOCKETS; ++enchant_slot)
    {
        uint8 SocketColor = item->GetProto()->Socket[enchant_slot - SOCK_ENCHANTMENT_SLOT].Color;
        GemPropertiesEntry const* gemProperty = sGemPropertiesStore.LookupEntry(gem->GetProto()->GemProperties);
        if (gemProperty && (gemProperty->Type & SocketColor))
        {
            if (fits)
            {
                *packet << ObjectGuid();
                continue;
            }

            uint32 enchant_id = item->GetEnchantmentId(EnchantmentSlot(enchant_slot));
            if (!enchant_id)
            {
                *packet << gem->GetObjectGuid();
                fits = true;
                continue;
            }

            SpellItemEnchantmentEntry const* enchantEntry = sSpellItemEnchantmentStore.LookupEntry(enchant_id);
            if (!enchantEntry || !enchantEntry->Src_itemID)
            {
                *packet << gem->GetObjectGuid();
                fits = true;
                continue;
            }

            if (replace && enchantEntry->Src_itemID != gem->GetProto()->ItemId)
            {
                *packet << gem->GetObjectGuid();
                fits = true;
                continue;
            }

        }

        *packet << ObjectGuid();
    }

    if (fits)
    {
        ostringstream out; out << "Socketing " << chat->formatItem(item->GetProto());
        out << " with " << chat->formatItem(gem->GetProto());
        ai->TellMaster(out);

        bot->GetSession()->QueuePacket(packet);
    }
    return fits;
}
#endif

bool UseItemAction::isPossible()
{
    return getName() == "use" || AI_VALUE2(uint8, "item count", getName()) > 0;
}

bool UseSpellItemAction::isUseful()
{
    return AI_VALUE2(bool, "spell cast useful", getName());
}

// ---------------------------------------------------------------------------
// Generic weapon temporary enchant consumables (oils, sharpening/weightstones,
// rogue poisons). Catalog verified against server Spell.dbc,
// SpellItemEnchantment.dbc and item_template.
// Within each kind the entries are ordered by ascending RequiredLevel: when a
// bot owns several grades of the same effect, consume the lowest level first.
// ---------------------------------------------------------------------------
namespace
{
    WeaponBuffItem const sWeaponBuffs[] =
    {
        // Spell power oils
        { 20744, 25117, 2623, WBUFF_SPELL_POWER,  8,  5 }, // Minor Wizard Oil
        { 20750, 25121, 2627, WBUFF_SPELL_POWER, 24, 40 }, // Wizard Oil
        { 20749, 25122, 2628, WBUFF_SPELL_POWER, 35, 45 }, // Brilliant Wizard Oil
        { 22522, 28017, 2678, WBUFF_SPELL_POWER, 41, 58 }, // Superior Wizard Oil
        // Mana / healing oils
        { 20745, 25118, 2624, WBUFF_MANA_REGEN,   3, 20 }, // Minor Mana Oil
        { 20748, 25123, 2629, WBUFF_MANA_REGEN,  11, 45 }, // Brilliant Mana Oil (+11 mp5, +24 healing)
        { 22521, 28013, 2677, WBUFF_MANA_REGEN,  13, 52 }, // Superior Mana Oil
        // Bladed sharpening stones
        { 2862,  2828,   40, WBUFF_MELEE_SHARPEN,  1,  1 }, // Rough
        { 2863,  2829,   13, WBUFF_MELEE_SHARPEN,  2,  5 }, // Coarse
        { 2871,  2830,   14, WBUFF_MELEE_SHARPEN,  3, 15 }, // Heavy
        { 7964,  9900,  483, WBUFF_MELEE_SHARPEN,  5, 25 }, // Solid
        { 12404, 16138, 1643, WBUFF_MELEE_SHARPEN, 7, 35 }, // Dense
        { 23528, 29452, 2712, WBUFF_MELEE_SHARPEN, 11, 50 }, // Fel
        { 23529, 29453, 2713, WBUFF_MELEE_SHARPEN, 12, 60 }, // Adamantite
        // Blunt weightstones
        { 3239,  3112,   19, WBUFF_MELEE_WEIGHT,   1,  1 }, // Rough
        { 3240,  3113,   20, WBUFF_MELEE_WEIGHT,   2,  5 }, // Coarse
        { 3241,  3114,   21, WBUFF_MELEE_WEIGHT,   3, 15 }, // Heavy
        { 7965,  9903,  484, WBUFF_MELEE_WEIGHT,   5, 25 }, // Solid
        { 12643, 16622, 1703, WBUFF_MELEE_WEIGHT,  7, 35 }, // Dense
        { 28420, 34339, 2954, WBUFF_MELEE_WEIGHT,  11, 50 }, // Fel
        { 28421, 34340, 2955, WBUFF_MELEE_WEIGHT,  12, 60 }, // Adamantite
        // Instant poison
        { 6947,  8679,  323, WBUFF_POISON_INSTANT,  1, 20 },
        { 6949,  8686,  324, WBUFF_POISON_INSTANT,  2, 28 },
        { 6950,  8688,  325, WBUFF_POISON_INSTANT,  3, 36 },
        { 8926,  11338, 623, WBUFF_POISON_INSTANT,  4, 44 },
        { 8927,  11339, 624, WBUFF_POISON_INSTANT,  5, 52 },
        { 8928,  11340, 625, WBUFF_POISON_INSTANT,  6, 60 },
        { 21927, 26891, 2641, WBUFF_POISON_INSTANT, 7, 68 },
        // Deadly poison
        { 2892,  2823,    7, WBUFF_POISON_DEADLY,   1, 30 },
        { 2893,  2824,    8, WBUFF_POISON_DEADLY,   2, 38 },
        { 8984,  11355, 626, WBUFF_POISON_DEADLY,   3, 46 },
        { 8985,  11356, 627, WBUFF_POISON_DEADLY,   4, 54 },
        { 20844, 25351, 2630, WBUFF_POISON_DEADLY,  5, 60 },
        { 22053, 26967, 2642, WBUFF_POISON_DEADLY,  6, 62 },
        { 22054, 27186, 2643, WBUFF_POISON_DEADLY,  7, 70 },
        // Wound poison
        { 10918, 13219, 703, WBUFF_POISON_WOUND,    1, 32 },
        { 10920, 13225, 704, WBUFF_POISON_WOUND,    2, 40 },
        { 10921, 13226, 705, WBUFF_POISON_WOUND,    3, 48 },
        { 10922, 13227, 706, WBUFF_POISON_WOUND,    4, 56 },
        { 22055, 27188, 2644, WBUFF_POISON_WOUND,   5, 64 }
    };
    int const sWeaponBuffCount = sizeof(sWeaponBuffs) / sizeof(sWeaponBuffs[0]);
}

const WeaponBuffItem* WeaponBuffPolicy::FindByItemId(uint32 itemId)
{
    for (int i = 0; i < sWeaponBuffCount; ++i)
    {
        if (sWeaponBuffs[i].itemId == itemId)
            return &sWeaponBuffs[i];
    }
    return NULL;
}

const WeaponBuffItem* WeaponBuffPolicy::FindByEnchantId(uint32 enchantId)
{
    for (int i = 0; i < sWeaponBuffCount; ++i)
    {
        if (sWeaponBuffs[i].enchantId == enchantId)
            return &sWeaponBuffs[i];
    }
    return NULL;
}

void WeaponBuffPolicy::GetPreferredKinds(PlayerbotAI* ai, bool offHand, uint8 kinds[6], int& count)
{
    count = 0;
    Player* bot = ai->GetBot();
    if (!bot)
        return;

    // Shaman weapon imbues (Windfury/Flametongue/Rockbiter) own TEMP_ENCHANTMENT_SLOT.
    if (bot->getClass() == CLASS_SHAMAN)
        return;

    int role = GearEvaluator(ai).Role();
    if (role == GEAR_ROLE_RANGED)
        return; // Ranged weapons cannot be buffed; do not waste stones on melee weapons.

    if (bot->getClass() == CLASS_ROGUE)
    {
        kinds[count++] = offHand ? WBUFF_POISON_DEADLY : WBUFF_POISON_INSTANT;
        kinds[count++] = offHand ? WBUFF_POISON_WOUND : WBUFF_POISON_DEADLY;
        kinds[count++] = offHand ? WBUFF_POISON_INSTANT : WBUFF_POISON_WOUND;
        kinds[count++] = WBUFF_MELEE_SHARPEN;
        kinds[count++] = WBUFF_MELEE_WEIGHT;
        return;
    }

    switch (role)
    {
        case GEAR_ROLE_CASTER:
            kinds[count++] = WBUFF_SPELL_POWER;
            break;
        case GEAR_ROLE_HEALER:
            kinds[count++] = WBUFF_MANA_REGEN;
            break;
        case GEAR_ROLE_TANK:
        case GEAR_ROLE_PALADIN_TANK:
        case GEAR_ROLE_MELEE:
        default:
            kinds[count++] = WBUFF_MELEE_SHARPEN;
            kinds[count++] = WBUFF_MELEE_WEIGHT;
            break;
    }
}

const WeaponBuffItem* WeaponBuffPolicy::FindStockItem(uint8 kind, uint8 level)
{
    WeaponBuffItem const* best = NULL;
    for (int i = 0; i < sWeaponBuffCount; ++i)
    {
        WeaponBuffItem const* entry = &sWeaponBuffs[i];
        if (entry->kind != kind || entry->reqLevel > level)
            continue;
        if (!best || entry->reqLevel > best->reqLevel ||
            (entry->reqLevel == best->reqLevel && entry->power > best->power))
        {
            best = entry;
        }
    }
    return best;
}

Item* WeaponBuffPolicy::FindBestItem(PlayerbotAI* ai, Item* weapon, bool offHand, uint32& spellId)
{
    spellId = 0;
    if (!ai || !weapon)
        return NULL;

    Player* bot = ai->GetBot();
    uint8 kinds[6];
    int count = 0;
    GetPreferredKinds(ai, offHand, kinds, count);
    if (!count)
        return NULL;

    std::vector<Item*> candidates;
    for (int i = INVENTORY_SLOT_ITEM_START; i < INVENTORY_SLOT_ITEM_END; ++i)
    {
        if (Item* item = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, i))
            candidates.push_back(item);
    }
    for (int i = INVENTORY_SLOT_BAG_START; i < INVENTORY_SLOT_BAG_END; ++i)
    {
        Bag* bag = (Bag*)bot->GetItemByPos(INVENTORY_SLOT_BAG_0, i);
        if (!bag)
            continue;
        for (uint32 j = 0; j < bag->GetBagSize(); ++j)
        {
            if (Item* item = bag->GetItemByPos(j))
                candidates.push_back(item);
        }
    }

    Item* best = NULL;
    int bestRank = 99, bestLevel = 999, bestPower = 999;
    for (size_t i = 0; i < candidates.size(); ++i)
    {
        Item* item = candidates[i];
        ItemPrototype const* proto = item->GetProto();
        if (!proto || !item->GetCount())
            continue;

        WeaponBuffItem const* entry = FindByItemId(proto->ItemId);
        if (!entry || entry->reqLevel > bot->getLevel())
            continue;

        int rank = -1;
        for (int k = 0; k < count; ++k)
        {
            if (kinds[k] == entry->kind)
            {
                rank = k;
                break;
            }
        }
        if (rank < 0)
            continue;

        if (bot->CanUseItem(item) != EQUIP_ERR_OK)
            continue;

        SpellEntry const* spellInfo = sSpellStore.LookupEntry(entry->spellId);
        if (!spellInfo || !weapon->IsFitToSpellRequirements(spellInfo))
            continue;

        // Same effect kind: prefer the lowest level/power item first so higher
        // grades are saved for later.
        if (!best || rank < bestRank ||
            (rank == bestRank && (entry->reqLevel < bestLevel ||
            (entry->reqLevel == bestLevel && entry->power < bestPower))))
        {
            best = item;
            bestRank = rank;
            bestLevel = entry->reqLevel;
            bestPower = entry->power;
            spellId = entry->spellId;
        }
    }
    return best;
}

bool ApplyWeaponBuffAction::Execute(Event event)
{
    Player* bot = ai->GetBot();
    if (bot->IsInCombat() || bot->IsNonMeleeSpellCasted(true))
        return false;

    MotionMaster &mm = *bot->GetMotionMaster();
    mm.Clear();
    bot->clearUnitState(UNIT_STAT_CHASE);
    bot->clearUnitState(UNIT_STAT_FOLLOW);

    if (bot->isMoving())
        return false;

    uint8 slots[2] = { EQUIPMENT_SLOT_MAINHAND, EQUIPMENT_SLOT_OFFHAND };
    for (int s = 0; s < 2; ++s)
    {
        Item* weapon = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slots[s]);
        if (!weapon || weapon->GetProto()->Class != ITEM_CLASS_WEAPON)
            continue;
        if (weapon->GetEnchantmentId(TEMP_ENCHANTMENT_SLOT) != 0)
            continue; // v1: only fill empty slots, never overwrite existing buffs

        uint32 spellId = 0;
        Item* buff = WeaponBuffPolicy::FindBestItem(ai, weapon, slots[s] == EQUIPMENT_SLOT_OFFHAND, spellId);
        if (!buff || !spellId || bot->HasSpellCooldown(spellId))
            continue;

        SpellEntry const* spellInfo = sSpellStore.LookupEntry(spellId);
        if (!spellInfo || bot->CanUseItem(buff) != EQUIP_ERR_OK)
            continue;

        WorldPacket* packet = new WorldPacket(CMSG_USE_ITEM, 1 + 1 + 1 + 1 + 8 + 4 + 8);
        *packet << buff->GetBagSlot() << buff->GetSlot() << uint8(0) << uint8(1) << buff->GetObjectGuid().GetRawValue();
        *packet << uint32(TARGET_FLAG_ITEM) << weapon->GetPackGUID();

        Spell* spell = new Spell(bot, spellInfo, false);
        ai->WaitForSpellCast(spell);
        delete spell;

        ostringstream out;
        out << "Using " << chat->formatItem(buff->GetProto()) << " on " << chat->formatItem(weapon->GetProto());
        ai->TellMaster(out);
        bot->GetSession()->QueuePacket(packet);
        return true;
    }
    return false;
}
