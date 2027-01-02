#include <algorithm>
#include "../botpch.h"
#include "playerbot.h"
#include "PlayerbotFactory.h"
#include "GearEvaluator.h"
#include "strategy/actions/UseItemAction.h"
void AutoAssignBotTalents(Player* bot);

#include "SQLStorages.h"
#include "ItemPrototype.h"
#include "PlayerbotAIConfig.h"
#include "AccountMgr.h"
#include "DBCStore.h"
#include "SharedDefines.h"
#include "ahbot/AhBot.h"
#include "RandomPlayerbotFactory.h"

using namespace ai;
using namespace std;

// List of trade skills available for player bots
uint32 PlayerbotFactory::tradeSkills[] =
{
    SKILL_ALCHEMY,
    SKILL_ENCHANTING,
    SKILL_SKINNING,
    SKILL_TAILORING,
#if !defined(CLASSIC)
    SKILL_JEWELCRAFTING,
#endif
    SKILL_LEATHERWORKING,
    SKILL_ENGINEERING,
    SKILL_HERBALISM,
    SKILL_MINING,
    SKILL_BLACKSMITHING,
    SKILL_COOKING,
    SKILL_FIRST_AID,
    SKILL_FISHING
};

// List of class-specific quest IDs
list<uint32> PlayerbotFactory::classQuestIds;

/**
 * Randomizes the player bot's attributes and equipment.
 */
void PlayerbotFactory::Randomize()
{
    Randomize(true);
}

/**
 * Refreshes the player bot's attributes and equipment.
 */
void PlayerbotFactory::Refresh()
{
    Prepare();
    InitEquipment(true);
    InitAmmo();
    InitFood();
    InitPotions();
    InitWeaponBuffs();
    InitPet();

    uint32 money = urand(level * 1000, level * 5 * 1000);
    if (bot->GetMoney() < money)
    {
        bot->SetMoney(money);
    }
    bot->SaveToDB();
}

/**
 * Randomizes the player bot's attributes and equipment without incremental changes.
 */
void PlayerbotFactory::CleanRandomize()
{
    Randomize(false);
}

/**
 * Prepares the player bot for randomization by setting initial attributes and flags.
 */
void PlayerbotFactory::Prepare()
{
    if (!itemQuality)
    {
        if (level <= 10)
        {
            itemQuality = urand(ITEM_QUALITY_NORMAL, ITEM_QUALITY_UNCOMMON);
        }
        else if (level <= 20)
        {
            itemQuality = urand(ITEM_QUALITY_UNCOMMON, ITEM_QUALITY_RARE);
        }
        else if (level <= 40)
        {
            itemQuality = urand(ITEM_QUALITY_UNCOMMON, ITEM_QUALITY_EPIC);
        }
        else if (level < 60)
        {
            itemQuality = urand(ITEM_QUALITY_UNCOMMON, ITEM_QUALITY_EPIC);
        }
        else
        {
            itemQuality = urand(ITEM_QUALITY_RARE, ITEM_QUALITY_EPIC);
        }
    }

    if (bot->IsDead())
    {
        bot->ResurrectPlayer(1.0f, false);
    }

    bot->CombatStop(true);
    bot->SetLevel(level);
    if (!sPlayerbotAIConfig.randomBotShowHelmet)
    {
        bot->SetFlag(PLAYER_FLAGS, PLAYER_FLAGS_HIDE_HELM);
    }

    if (!sPlayerbotAIConfig.randomBotShowCloak)
    {
        bot->SetFlag(PLAYER_FLAGS, PLAYER_FLAGS_HIDE_CLOAK);
    }
}

/**
 * Randomizes the player bot's attributes and equipment.
 * @param incremental Whether to apply incremental changes.
 */
void PlayerbotFactory::Randomize(bool incremental)
{
    sLog.outDetail("Preparing to randomize...");
    Prepare();

    sLog.outDetail("Resetting player...");
    bot->resetTalents(true);
    ClearSpells();
    ClearInventory();
    bot->SaveToDB();

    sLog.outDetail("Initializing quests...");
    InitQuests();
    // quest rewards boost bot level, so reduce back
    bot->SetLevel(level);
    ClearInventory();
    bot->SetUInt32Value(PLAYER_XP, 0);
    CancelAuras();
    bot->SaveToDB();

    sLog.outDetail("Initializing spells (step 1)...");
    InitAvailableSpells();

    sLog.outDetail("Initializing skills (step 1)...");
    InitSkills();
    InitTradeSkills();

    sLog.outDetail("Initializing spells (step 2)...");
    InitAvailableSpells();
    InitSpecialSpells();

    sLog.outDetail("Initializing Quest Spells...");
    InitQuestSpells();

    sLog.outDetail("Initializing mounts...");
    InitMounts();

    sLog.outDetail("Initializing skills (step 2)...");
    UpdateTradeSkills();
    bot->SaveToDB();

    sLog.outDetail("Initializing equipment...");
    InitEquipment(incremental);

    sLog.outDetail("Initializing talents from equipment...");
    bot->resetTalents(true);
    InitTalents();
    InitAvailableSpells();
    InitSpecialSpells();

    sLog.outDetail("Initializing bags...");
    InitBags();

    sLog.outDetail("Initializing ammo...");
    InitAmmo();

    sLog.outDetail("Initializing food...");
    InitFood();

    sLog.outDetail("Initializing potions...");
    InitPotions();
    InitWeaponBuffs();

    sLog.outDetail("Initializing second equipment set...");
    InitSecondEquipmentSet();

    sLog.outDetail("Initializing inventory...");
    InitInventory();

    sLog.outDetail("Initializing guilds...");
    InitGuild();

    sLog.outDetail("Initializing pet...");
    InitPet();

    sLog.outDetail("Saving to DB...");
    bot->SetMoney(urand(level * 1000, level * 5 * 1000));
    bot->SetHealth(bot->GetMaxHealth());
    bot->SaveToDB();
    sLog.outDetail("Done.");
}

/**
 * Initializes the player bot's pet.
 */
void PlayerbotFactory::InitPet()
{
    Pet* pet = bot->GetPet();
    if (!pet)
    {
        if (bot->getClass() != CLASS_HUNTER)
        {
            return;
        }

        Map* map = bot->GetMap();
        if (!map)
        {
            return;
        }

        vector<uint32> ids;
        for (uint32 id = 0; id < sCreatureStorage.GetMaxEntry(); ++id)
        {
            CreatureInfo const* co = sCreatureStorage.LookupEntry<CreatureInfo>(id);
            if (!co)
            {
                continue;
            }

            if (!co->isTameable())
            {
                continue;
            }

            if ((int)co->MinLevel > (int)bot->getLevel())
            {
                continue;
            }

            ids.push_back(id);
        }

        if (ids.empty())
        {
            sLog.outError("No pets available for bot %s (%d level)", bot->GetName(), bot->getLevel());
            return;
        }

        for (int i = 0; i < 100; i++)
        {
            int index = urand(0, ids.size() - 1);
            CreatureInfo const* co = sCreatureStorage.LookupEntry<CreatureInfo>(ids[index]);
            if (!co)
            {
                continue;
            }

            uint32 guid = map->GenerateLocalLowGuid(HIGHGUID_PET);
            uint32 pet_number = sObjectMgr.GeneratePetNumber();
            CreatureCreatePos pos(map, bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), bot->GetOrientation());
            pet = new Pet(HUNTER_PET);

            if (!pet->Create(guid, pos, co, pet_number))
            {
                delete pet;
                pet = NULL;
                continue;
            }
            pet->GetCharmInfo()->SetPetNumber(pet_number, true);
            pet->SetOwnerGuid(bot->GetObjectGuid());
            pet->SetCreatorGuid(bot->GetObjectGuid());
            pet->setFaction(bot->getFaction());
            pet->SetLevel(bot->getLevel());
            pet->setPetType(HUNTER_PET);
            pet->SetCanModifyStats(true);
            pet->InitStatsForLevel(bot->getLevel(), bot);
            pet->SetUInt32Value(UNIT_FIELD_PET_NAME_TIMESTAMP, uint32(time(NULL)));
            pet->SetUInt32Value(UNIT_NPC_FLAGS, UNIT_NPC_FLAG_NONE);
            pet->SetLoyaltyLevel(BEST_FRIEND);
            pet->SetUInt32Value(UNIT_FIELD_FLAGS, UNIT_FLAG_PVP_ATTACKABLE);
            pet->SetFlag(UNIT_FIELD_FLAGS, UNIT_FLAG_RENAME); // Allow renaming
            pet->SetPowerType(POWER_FOCUS);
            pet->SetMaxPower(POWER_HAPPINESS, pet->GetCreatePowers(POWER_HAPPINESS));
            pet->SetPower(POWER_HAPPINESS, pet->GetMaxPower(POWER_HAPPINESS));
            pet->GetCharmInfo()->SetPetNumber(sObjectMgr.GeneratePetNumber(), true);
            map->Add((Creature*)pet);
            pet->AIM_Initialize();
            pet->InitPetCreateSpells();
            pet->LearnPetPassives();
            pet->CastPetAuras(true);
            pet->SetHealth(pet->GetMaxHealth());
            pet->SetPower(POWER_FOCUS, pet->GetMaxPower(POWER_FOCUS));
            bot->SetPet(pet);
            bot->SetPetGuid(pet->GetObjectGuid());

            sLog.outDebug("Bot %s: assign pet %d (%d level)", bot->GetName(), co->Entry, bot->getLevel());
            pet->SavePetToDB(PET_SAVE_AS_CURRENT);
            bot->PetSpellInitialize();
            break;
        }
    }

    pet = bot->GetPet();
    if (pet)
    {
        pet->InitStatsForLevel(bot->getLevel());
        pet->SetLevel(bot->getLevel());
        pet->SetLoyaltyLevel(BEST_FRIEND);
        pet->SetPower(POWER_HAPPINESS, pet->GetMaxPower(POWER_HAPPINESS));
        pet->SetHealth(pet->GetMaxHealth());
    }
    else
    {
        sLog.outError("Cannot create pet for bot %s", bot->GetName());
        return;
    }

    for (PetSpellMap::const_iterator itr = pet->m_spells.begin(); itr != pet->m_spells.end(); ++itr)
    {
        if (itr->second.state == PETSPELL_REMOVED)
        {
            continue;
        }

        uint32 spellId = itr->first;
        if (IsPassiveSpell(spellId))
        {
            continue;
        }

        pet->ToggleAutocast(spellId, true);
    }
}

/**
 * Clears the player bot's spells.
 */
void PlayerbotFactory::ClearSpells()
{
    list<uint32> spells;
    for (PlayerSpellMap::iterator itr = bot->GetSpellMap().begin(); itr != bot->GetSpellMap().end(); ++itr)
    {
        uint32 spellId = itr->first;
        if (itr->second.state == PLAYERSPELL_REMOVED || itr->second.disabled || IsPassiveSpell(spellId))
        {
            continue;
        }

        spells.push_back(spellId);
    }

    for (list<uint32>::iterator i = spells.begin(); i != spells.end(); ++i)
    {
        bot->removeSpell(*i, false, false);
    }
}

/**
 * Initializes the player bot's spells.
 */
void PlayerbotFactory::InitSpells()
{
    for (int i = 0; i < 15; i++)
    {
        InitAvailableSpells();
    }
}

/**
 * Initializes the player bot's talents.
 */
void PlayerbotFactory::InitTalents()
{
    // PVE/Raid auto assignment driven by current talents, equipment, or class default.
    AutoAssignBotTalents(bot);
}

/**
 * Visitor class for destroying items in the player bot's inventory.
 */
class DestroyItemsVisitor : public IterateItemsVisitor
{
public:
    DestroyItemsVisitor(Player* bot) : IterateItemsVisitor(), bot(bot) {}

    virtual bool Visit(Item* item)
    {
        uint32 id = item->GetProto()->ItemId;
        if (CanKeep(id))
        {
            keep.insert(id);
            return true;
        }

        bot->DestroyItem(item->GetBagSlot(), item->GetSlot(), true);
        return true;
    }

private:
    bool CanKeep(uint32 id)
    {
        if (keep.find(id) != keep.end())
        {
            return false;
        }

        if (sPlayerbotAIConfig.IsInRandomQuestItemList(id))
        {
            return true;
        }

        ItemPrototype const* proto = sItemStorage.LookupEntry<ItemPrototype>(id);
        if (proto->Class == ITEM_CLASS_MISC && proto->SubClass == ITEM_SUBCLASS_JUNK)
        {
            return true;
        }

        return false;
    }

private:
    Player* bot;
    set<uint32> keep;
};

/**
 * Checks if the player bot can equip the specified armor item.
 * @param proto The item prototype.
 * @return True if the player bot can equip the item, false otherwise.
 */
bool PlayerbotFactory::CanEquipArmor(ItemPrototype const* proto)
{
    if (bot->HasSkill(SKILL_SHIELD) && proto->SubClass == ITEM_SUBCLASS_ARMOR_SHIELD)
    {
        return true;
    }

    if (bot->HasSkill(SKILL_PLATE_MAIL))
    {
        if (proto->SubClass != ITEM_SUBCLASS_ARMOR_PLATE)
        {
            return false;
        }
    }
    else if (bot->HasSkill(SKILL_MAIL))
    {
        if (proto->SubClass != ITEM_SUBCLASS_ARMOR_MAIL)
        {
            return false;
        }
    }
    else if (bot->HasSkill(SKILL_LEATHER))
    {
        if (proto->SubClass != ITEM_SUBCLASS_ARMOR_LEATHER)
        {
            return false;
        }
    }

    if (proto->Quality <= ITEM_QUALITY_NORMAL)
    {
        return true;
    }

    uint8 sp = 0, ap = 0, tank = 0;
    for (int j = 0; j < MAX_ITEM_PROTO_STATS; ++j)
    {
        // for ItemStatValue != 0
        if (!proto->ItemStat[j].ItemStatValue)
        {
            continue;
        }

        AddItemStats(proto->ItemStat[j].ItemStatType, sp, ap, tank);
    }

    return CheckItemStats(sp, ap, tank);
}

/**
 * Checks if the player bot's item stats are valid.
 * @param sp The spell power stat.
 * @param ap The attack power stat.
 * @param tank The tank stat.
 * @return True if the item stats are valid, false otherwise.
 */
bool PlayerbotFactory::CheckItemStats(uint8 sp, uint8 ap, uint8 tank)
{
    switch (bot->getClass())
    {
        case CLASS_PRIEST:
        case CLASS_MAGE:
        case CLASS_WARLOCK:
            if (!sp || ap > sp || tank > sp)
            {
                return false;
            }
            break;
        case CLASS_PALADIN:
        case CLASS_WARRIOR:
            if ((!ap && !tank) || sp > ap || sp > tank)
            {
                return false;
            }
            break;
        case CLASS_HUNTER:
        case CLASS_ROGUE:
            if (!ap || sp > ap || sp > tank)
            {
                return false;
            }
            break;
    }

    return sp || ap || tank;
}

/**
 * Adds item stats to the player bot.
 * @param mod The stat modifier.
 * @param sp The spell power stat.
 * @param ap The attack power stat.
 * @param tank The tank stat.
 */
void PlayerbotFactory::AddItemStats(uint32 mod, uint8 &sp, uint8 &ap, uint8 &tank)
{
    switch (mod)
    {
        case ITEM_MOD_HEALTH:
        case ITEM_MOD_STAMINA:
        case ITEM_MOD_MANA:
        case ITEM_MOD_INTELLECT:
        case ITEM_MOD_SPIRIT:
            sp++;
            break;
    }

    switch (mod)
    {
        case ITEM_MOD_AGILITY:
        case ITEM_MOD_STRENGTH:
        case ITEM_MOD_HEALTH:
        case ITEM_MOD_STAMINA:
            tank++;
            break;
    }

    switch (mod)
    {
        case ITEM_MOD_HEALTH:
        case ITEM_MOD_STAMINA:
        case ITEM_MOD_AGILITY:
        case ITEM_MOD_STRENGTH:
            ap++;
            break;
    }
}

/**
 * Checks if the player bot can equip the specified weapon item.
 * @param proto The item prototype.
 * @return True if the player bot can equip the item, false otherwise.
 */
bool PlayerbotFactory::CanEquipWeapon(ItemPrototype const* proto)
{
    switch (bot->getClass())
    {
        case CLASS_PRIEST:
            if (proto->SubClass != ITEM_SUBCLASS_WEAPON_STAFF &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_WAND &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_MACE)
                return false;
            break;
        case CLASS_MAGE:
        case CLASS_WARLOCK:
            if (proto->SubClass != ITEM_SUBCLASS_WEAPON_STAFF &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_WAND &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_DAGGER &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_SWORD)
                return false;
            break;
        case CLASS_WARRIOR:
            if (proto->SubClass != ITEM_SUBCLASS_WEAPON_MACE2 &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_AXE &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_POLEARM &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_SWORD2 &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_MACE &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_SWORD &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_GUN &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_CROSSBOW &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_BOW &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_THROWN)
                return false;
            break;
        case CLASS_PALADIN:
            if (proto->SubClass != ITEM_SUBCLASS_WEAPON_MACE2 &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_SWORD2 &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_MACE &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_AXE2 &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_SWORD)
                return false;
            break;
        case CLASS_SHAMAN:
            if (proto->SubClass != ITEM_SUBCLASS_WEAPON_MACE &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_AXE &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_FIST &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_MACE2 &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_AXE2 &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_DAGGER &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_FIST &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_STAFF)
                return false;
            break;
        case CLASS_DRUID:
            if (proto->SubClass != ITEM_SUBCLASS_WEAPON_MACE &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_MACE2 &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_DAGGER &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_STAFF)
                return false;
            break;
        case CLASS_HUNTER:
            if (proto->SubClass != ITEM_SUBCLASS_WEAPON_AXE2 &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_AXE &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_SWORD2 &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_POLEARM &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_FIST &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_GUN &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_CROSSBOW &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_STAFF &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_BOW)
                return false;
            break;
        case CLASS_ROGUE:
            if (proto->SubClass != ITEM_SUBCLASS_WEAPON_DAGGER &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_SWORD &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_FIST &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_MACE &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_GUN &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_CROSSBOW &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_BOW &&
                proto->SubClass != ITEM_SUBCLASS_WEAPON_THROWN)
                return false;
            break;
    }

    return true;
}

/**
 * Checks if the player bot can equip the specified item.
 * @param proto The item prototype.
 * @param desiredQuality The desired quality of the item.
 * @return True if the player bot can equip the item, false otherwise.
 */
bool PlayerbotFactory::CanEquipItem(ItemPrototype const* proto, uint32 desiredQuality)
{
    if (proto->Duration & 0x80000000)
    {
        return false;
    }

    if (proto->Quality != desiredQuality)
    {
        return false;
    }

    if (proto->Bonding == BIND_QUEST_ITEM || proto->Bonding == BIND_WHEN_USE)
    {
        return false;
    }

    if (proto->Class == ITEM_CLASS_CONTAINER)
    {
        return true;
    }

    uint32 requiredLevel = proto->RequiredLevel;
    if (!requiredLevel)
    {
        return false;
    }

    uint32 level = bot->getLevel();
    uint32 delta = 2;
    if (level < 15)
    {
        delta = urand(7, 15);
    }
    else if (proto->Class == ITEM_CLASS_WEAPON || proto->SubClass == ITEM_SUBCLASS_ARMOR_SHIELD)
    {
        delta = urand(2, 3);
    }
    else if (!(level % 10) || (level % 10) == 9)
    {
        delta = 2;
    }
    else if (level < 40)
    {
        delta = urand(5, 10);
    }
    else if (level < 60)
    {
        delta = urand(3, 7);
    }
    else if (level < 70)
    {
        delta = urand(2, 5);
    }
    else if (level < 80)
    {
        delta = urand(2, 4);
    }

    if (desiredQuality > ITEM_QUALITY_NORMAL &&
        (requiredLevel > level || requiredLevel < level - delta))
        return false;

    for (uint32 gap = 60; gap <= 80; gap += 10)
    {
        if (level > gap && requiredLevel <= gap)
        {
            return false;
        }
    }

    return true;
}

/**
 * Initializes the player bot's equipment.
 * @param incremental Whether to apply incremental changes.
 */
void PlayerbotFactory::InitEquipment(bool incremental)
{
    DestroyItemsVisitor visitor(bot);
    IterateItems(&visitor, ITERATE_ALL_ITEMS);

    map<uint8, vector<uint32> > items;
    for (uint8 slot = 0; slot < EQUIPMENT_SLOT_END; ++slot)
    {
        if (slot == EQUIPMENT_SLOT_TABARD || slot == EQUIPMENT_SLOT_BODY)
        {
            continue;
        }

        uint32 desiredQuality = itemQuality;
        if (urand(0, 100) < 100 * sPlayerbotAIConfig.randomGearLoweringChance && desiredQuality > ITEM_QUALITY_NORMAL)
        {
            desiredQuality--;
        }

        do
        {
            for (uint32 itemId = 0; itemId < sItemStorage.GetMaxEntry(); ++itemId)
            {
                ItemPrototype const* proto = sObjectMgr.GetItemPrototype(itemId);
                if (!proto)
                {
                    continue;
                }

                if (proto->Class != ITEM_CLASS_WEAPON &&
                    proto->Class != ITEM_CLASS_ARMOR &&
                    proto->Class != ITEM_CLASS_CONTAINER &&
                    proto->Class != ITEM_CLASS_PROJECTILE)
                    continue;

                if (!CanEquipItem(proto, desiredQuality))
                {
                    continue;
                }

                if (proto->Class == ITEM_CLASS_ARMOR && (
                    slot == EQUIPMENT_SLOT_HEAD ||
                    slot == EQUIPMENT_SLOT_SHOULDERS ||
                    slot == EQUIPMENT_SLOT_CHEST ||
                    slot == EQUIPMENT_SLOT_WAIST ||
                    slot == EQUIPMENT_SLOT_LEGS ||
                    slot == EQUIPMENT_SLOT_FEET ||
                    slot == EQUIPMENT_SLOT_WRISTS ||
                    slot == EQUIPMENT_SLOT_HANDS) && !CanEquipArmor(proto))
                {
                    continue;
                }

                if (proto->Class == ITEM_CLASS_WEAPON && !CanEquipWeapon(proto))
                {
                    continue;
                }

                if (slot == EQUIPMENT_SLOT_OFFHAND && bot->getClass() == CLASS_ROGUE && proto->Class != ITEM_CLASS_WEAPON)
                {
                    continue;
                }
                if (slot == EQUIPMENT_SLOT_OFFHAND && bot->getClass() == CLASS_PALADIN && proto->SubClass != ITEM_SUBCLASS_ARMOR_SHIELD)
                {
                    continue;
                }

                uint16 dest = 0;
                if (CanEquipUnseenItem(slot, dest, itemId))
                {
                    items[slot].push_back(itemId);
                }
            }
        } while (items[slot].empty() && desiredQuality-- > ITEM_QUALITY_NORMAL);
    }

    for (uint8 slot = 0; slot < EQUIPMENT_SLOT_END; ++slot)
    {
        if (slot == EQUIPMENT_SLOT_TABARD || slot == EQUIPMENT_SLOT_BODY)
        {
            continue;
        }

        vector<uint32>& ids = items[slot];
        if (ids.empty())
        {
            sLog.outDebug("%s: no items to equip for slot %d", bot->GetName(), slot);
            continue;
        }

        for (int attempts = 0; attempts < 15; attempts++)
        {
            uint32 index = urand(0, ids.size() - 1);
            uint32 newItemId = ids[index];
            Item* oldItem = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);

            if (incremental && !IsDesiredReplacement(oldItem))
            {
                continue;
            }

            uint16 dest;
            if (!CanEquipUnseenItem(slot, dest, newItemId))
            {
                continue;
            }

            if (oldItem)
            {
                bot->RemoveItem(INVENTORY_SLOT_BAG_0, slot, true);
                oldItem->DestroyForPlayer(bot);
            }

            Item* newItem = bot->EquipNewItem(dest, newItemId, true);
            if (newItem)
            {
                newItem->AddToWorld();
                newItem->AddToUpdateQueueOf(bot);
                bot->AutoUnequipOffhandIfNeed();
                EnchantItem(newItem);
                break;
            }
        }
    }
}
/**
 * Checks if the given item is a desired replacement for the current item.
 * @param item The current item.
 * @return True if the item is a desired replacement, false otherwise.
 */
bool PlayerbotFactory::IsDesiredReplacement(Item* item)
{
    if (!item)
    {
        return true;
    }

    ItemPrototype const* proto = item->GetProto();
    int delta = 1 + (80 - bot->getLevel()) / 10;
    return (int)bot->getLevel() - (int)proto->RequiredLevel > delta;
}

/**
 * Initializes the second equipment set for the player bot.
 */
void PlayerbotFactory::InitSecondEquipmentSet()
{
    // Skip for classes that do not need a second equipment set
    if (bot->getClass() == CLASS_MAGE || bot->getClass() == CLASS_WARLOCK || bot->getClass() == CLASS_PRIEST)
    {
        return;
    }

    map<uint32, vector<uint32> > items;

    uint32 desiredQuality = itemQuality;
    while (urand(0, 100) < 100 * sPlayerbotAIConfig.randomGearLoweringChance && desiredQuality > ITEM_QUALITY_NORMAL) {
        desiredQuality--;
    }

    do
    {
        for (uint32 itemId = 0; itemId < sItemStorage.GetMaxEntry(); ++itemId)
        {
            ItemPrototype const* proto = sObjectMgr.GetItemPrototype(itemId);
            if (!proto)
            {
                continue;
            }

            if (!CanEquipItem(proto, desiredQuality))
            {
                continue;
            }

            if (proto->Class == ITEM_CLASS_WEAPON)
            {
                if (!CanEquipWeapon(proto))
                {
                    continue;
                }

                Item* existingItem = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_MAINHAND);
                if (existingItem)
                {
                    switch (existingItem->GetProto()->SubClass)
                    {
                        case ITEM_SUBCLASS_WEAPON_AXE:
                        case ITEM_SUBCLASS_WEAPON_DAGGER:
                        case ITEM_SUBCLASS_WEAPON_FIST:
                        case ITEM_SUBCLASS_WEAPON_MACE:
                        case ITEM_SUBCLASS_WEAPON_SWORD:
                            if (proto->SubClass == ITEM_SUBCLASS_WEAPON_AXE || proto->SubClass == ITEM_SUBCLASS_WEAPON_DAGGER ||
                                proto->SubClass == ITEM_SUBCLASS_WEAPON_FIST || proto->SubClass == ITEM_SUBCLASS_WEAPON_MACE ||
                                proto->SubClass == ITEM_SUBCLASS_WEAPON_SWORD)
                                continue;
                            break;
                        default:
                            if (proto->SubClass != ITEM_SUBCLASS_WEAPON_AXE && proto->SubClass != ITEM_SUBCLASS_WEAPON_DAGGER &&
                                proto->SubClass != ITEM_SUBCLASS_WEAPON_FIST && proto->SubClass != ITEM_SUBCLASS_WEAPON_MACE &&
                                proto->SubClass != ITEM_SUBCLASS_WEAPON_SWORD)
                                continue;
                            break;
                    }
                }
            }
            else if (proto->Class == ITEM_CLASS_ARMOR && proto->SubClass == ITEM_SUBCLASS_ARMOR_SHIELD)
            {
                if (!CanEquipArmor(proto))
                {
                    continue;
                }

                Item* existingItem = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_OFFHAND);
                if (existingItem && existingItem->GetProto()->SubClass == ITEM_SUBCLASS_ARMOR_SHIELD)
                {
                    continue;
                }
            }
            else
            {
                continue;
            }

            items[proto->Class].push_back(itemId);
        }
    } while (items[ITEM_CLASS_ARMOR].empty() && items[ITEM_CLASS_WEAPON].empty() && desiredQuality-- > ITEM_QUALITY_NORMAL);

    for (map<uint32, vector<uint32> >::iterator i = items.begin(); i != items.end(); ++i)
    {
        vector<uint32>& ids = i->second;
        if (ids.empty())
        {
            sLog.outDebug(  "%s: no items to make second equipment set for slot %d", bot->GetName(), i->first);
            continue;
        }

        for (int attempts = 0; attempts < 15; attempts++)
        {
            uint32 index = urand(0, ids.size() - 1);
            uint32 newItemId = ids[index];

            Item* newItem = bot->StoreNewItemInInventorySlot(newItemId, 1);
            if (newItem)
            {
                EnchantItem(newItem);
                newItem->AddToWorld();
                newItem->AddToUpdateQueueOf(bot);
                break;
            }
        }
    }
}

/**
 * Initializes the bags for the player bot.
 */
void PlayerbotFactory::InitBags()
{
    vector<uint32> ids;

    for (uint32 itemId = 0; itemId < sItemStorage.GetMaxEntry(); ++itemId)
    {
        ItemPrototype const* proto = sObjectMgr.GetItemPrototype(itemId);
        if (!proto || proto->Class != ITEM_CLASS_CONTAINER)
        {
            continue;
        }

        if (!CanEquipItem(proto, ITEM_QUALITY_NORMAL))
        {
            continue;
        }

        ids.push_back(itemId);
    }

    if (ids.empty())
    {
        sLog.outError("%s: no bags found", bot->GetName());
        return;
    }

    for (uint8 slot = INVENTORY_SLOT_BAG_START; slot < INVENTORY_SLOT_BAG_END; ++slot)
    {
        for (int attempts = 0; attempts < 15; attempts++)
        {
            uint32 index = urand(0, ids.size() - 1);
            uint32 newItemId = ids[index];

            uint16 dest;
            if (!CanEquipUnseenItem(slot, dest, newItemId))
            {
                continue;
            }

            Item* newItem = bot->EquipNewItem(dest, newItemId, true);
            if (newItem)
            {
                newItem->AddToWorld();
                newItem->AddToUpdateQueueOf(bot);
                break;
            }
        }
    }
}

/**
 * Enchants the given item for the player bot.
 * @param item The item to enchant.
 */
void PlayerbotFactory::EnchantItem(Item* item)
{
    if (urand(0, 100) < 100 * sPlayerbotAIConfig.randomGearLoweringChance)
    {
        return;
    }

    if (bot->getLevel() < urand(40, 50))
    {
        return;
    }

    ItemPrototype const* proto = item->GetProto();
    int32 itemLevel = proto->ItemLevel;

    vector<uint32> ids;
    for (uint32 id = 0; id < sSpellStore.GetNumRows(); ++id)
    {
        SpellEntry const *entry = sSpellStore.LookupEntry(id);
        if (!entry)
        {
            continue;
        }

        int32 requiredLevel = (int32)entry->BaseLevel;
        if (requiredLevel && (requiredLevel > itemLevel || requiredLevel < itemLevel - 35))
        {
            continue;
        }

        if (entry->MaxLevel && level > entry->MaxLevel)
        {
            continue;
        }

        uint32 spellLevel = entry->SpellLevel;
        if (spellLevel && (spellLevel > level || spellLevel < level - 10))
        {
            continue;
        }

        for (int j = 0; j < 3; ++j)
        {
            if (entry->Effect[j] != SPELL_EFFECT_ENCHANT_ITEM)
            {
                continue;
            }

            uint32 enchant_id = entry->EffectMiscValue[j];
            if (!enchant_id)
            {
                continue;
            }

            SpellItemEnchantmentEntry const* enchant = sSpellItemEnchantmentStore.LookupEntry(enchant_id);
            if (!enchant || enchant->Flags != PERM_ENCHANTMENT_SLOT)
            {
                continue;
            }

            const SpellEntry *enchantSpell = sSpellStore.LookupEntry(enchant->EffectArg[0]);
            if (!enchantSpell || (enchantSpell->SpellLevel && enchantSpell->SpellLevel > level))
            {
                continue;
            }

            uint8 sp = 0, ap = 0, tank = 0;
            for (int i = 0; i < 3; ++i)
            {
                if (enchant->Effect[i] != ITEM_ENCHANTMENT_TYPE_STAT)
                {
                    continue;
                }

                AddItemStats(enchant->EffectArg[i], sp, ap, tank);
            }

            if (!CheckItemStats(sp, ap, tank))
            {
                continue;
            }

            if (!item->IsFitToSpellRequirements(entry))
            {
                continue;
            }

            ids.push_back(enchant_id);
        }
    }

    if (ids.empty())
    {
        sLog.outDebug(  "%s: no enchantments found for item %d", bot->GetName(), item->GetProto()->ItemId);
        return;
    }

    int index = urand(0, ids.size() - 1);
    uint32 id = ids[index];

    SpellItemEnchantmentEntry const* enchant = sSpellItemEnchantmentStore.LookupEntry(id);
    if (!enchant)
    {
        return;
    }

    bot->ApplyEnchantment(item, PERM_ENCHANTMENT_SLOT, false);
    item->SetEnchantment(PERM_ENCHANTMENT_SLOT, id, 0, 0);
    bot->ApplyEnchantment(item, PERM_ENCHANTMENT_SLOT, true);
}

/**
 * Checks if the player bot can equip the specified unseen item.
 * @param slot The equipment slot.
 * @param dest The destination slot.
 * @param item The item ID.
 * @return True if the player bot can equip the item, false otherwise.
 */
bool PlayerbotFactory::CanEquipUnseenItem(uint8 slot, uint16 &dest, uint32 item)
{
    dest = 0;
    Item *pItem = Item::CreateItem(item, 1, bot);
    if (pItem)
    {
        InventoryResult result = bot->CanEquipItem(slot, dest, pItem, true, false);
        pItem->RemoveFromUpdateQueueOf(bot);
        delete pItem;
        return result == EQUIP_ERR_OK;
    }

    return false;
}

/**
 * Initializes the trade skills for the player bot.
 */
#define PLAYER_SKILL_INDEX(x)       (PLAYER_SKILL_INFO_1_1 + ((x)*3))
void PlayerbotFactory::InitTradeSkills()
{
    for (int i = 0; i < sizeof(tradeSkills) / sizeof(uint32); ++i)
    {
        bot->SetSkill(tradeSkills[i], 0, 0, 0);
    }

    bot->SetUInt32Value(PLAYER_SKILL_INDEX(0), 0);
    bot->SetUInt32Value(PLAYER_SKILL_INDEX(1), 0);

    vector<uint32> firstSkills;
    vector<uint32> secondSkills;
    switch (bot->getClass())
    {
        case CLASS_WARRIOR:
        case CLASS_PALADIN:
            firstSkills.push_back(SKILL_MINING);
            secondSkills.push_back(SKILL_BLACKSMITHING);
            secondSkills.push_back(SKILL_ENGINEERING);
            break;
        case CLASS_SHAMAN:
        case CLASS_DRUID:
        case CLASS_HUNTER:
        case CLASS_ROGUE:
            firstSkills.push_back(SKILL_SKINNING);
            secondSkills.push_back(SKILL_LEATHERWORKING);
            break;
        default:
            firstSkills.push_back(SKILL_TAILORING);
            secondSkills.push_back(SKILL_ENCHANTING);
    }

    SetRandomSkill(SKILL_FIRST_AID);
    SetRandomSkill(SKILL_FISHING);
    SetRandomSkill(SKILL_COOKING);

    switch (urand(0, 3))
    {
        case 0:
            SetRandomSkill(SKILL_HERBALISM);
            SetRandomSkill(SKILL_ALCHEMY);
            break;
        case 1:
            SetRandomSkill(SKILL_HERBALISM);
            break;
        case 2:
            SetRandomSkill(SKILL_MINING);
#if !defined(CLASSIC)
            SetRandomSkill(SKILL_JEWELCRAFTING);
#endif
            break;
        case 3:
            SetRandomSkill(firstSkills[urand(0, firstSkills.size() - 1)]);
            SetRandomSkill(secondSkills[urand(0, secondSkills.size() - 1)]);
            break;
    }
}

/**
 * Updates the trade skills for the player bot.
 */
void PlayerbotFactory::UpdateTradeSkills()
{
    for (int i = 0; i < sizeof(tradeSkills) / sizeof(uint32); ++i)
    {
        if (bot->GetSkillValue(tradeSkills[i]) == 1)
        {
            bot->SetSkill(tradeSkills[i], 0, 0, 0);
        }
    }
}

/**
 * Initializes the skills for the player bot based on its class and level.
 */
void PlayerbotFactory::InitSkills() //Cosine
{
    uint32 maxValue = level * 5;
    if (bot->getLevel() >= 70)
    {
        bot->SetSkill(SKILL_RIDING, 300, 300);
    }
    else if (bot->getLevel() >= 60)
    {
        bot->SetSkill(SKILL_RIDING, 225, 225);
    }
    else if (bot->getLevel() >= 40)
    {
        bot->SetSkill(SKILL_RIDING, 150, 150);
    }
    else if (bot->getLevel() >= 20)
    {
        bot->SetSkill(SKILL_RIDING, 75, 75);
    }
    else
    {
        bot->SetSkill(SKILL_RIDING, 0, 0);
    }

    uint32 skillLevel = bot->getLevel() < 40 ? 0 : 1;
    switch (bot->getClass())
    {
        case CLASS_DRUID:
            SetRandomSkill(SKILL_MACES);
            SetRandomSkill(SKILL_STAVES);
            SetRandomSkill(SKILL_2H_MACES);
            SetRandomSkill(SKILL_DAGGERS);
            SetRandomSkill(SKILL_POLEARMS);
            SetRandomSkill(SKILL_FIST_WEAPONS);
            break;
        case CLASS_WARRIOR:
            SetRandomSkill(SKILL_SWORDS);
            SetRandomSkill(SKILL_AXES);
            SetRandomSkill(SKILL_BOWS);
            SetRandomSkill(SKILL_GUNS);
            SetRandomSkill(SKILL_MACES);
            SetRandomSkill(SKILL_2H_SWORDS);
            SetRandomSkill(SKILL_STAVES);
            SetRandomSkill(SKILL_2H_MACES);
            SetRandomSkill(SKILL_2H_AXES);
            SetRandomSkill(SKILL_DAGGERS);
            SetRandomSkill(SKILL_CROSSBOWS);
            SetRandomSkill(SKILL_POLEARMS);
            SetRandomSkill(SKILL_FIST_WEAPONS);
            SetRandomSkill(SKILL_THROWN);
            break;
        case CLASS_PALADIN:
            bot->SetSkill(SKILL_PLATE_MAIL, 0, skillLevel, skillLevel);
            SetRandomSkill(SKILL_SWORDS);
            SetRandomSkill(SKILL_AXES);
            SetRandomSkill(SKILL_MACES);
            SetRandomSkill(SKILL_2H_SWORDS);
            SetRandomSkill(SKILL_2H_MACES);
            SetRandomSkill(SKILL_2H_AXES);
            SetRandomSkill(SKILL_POLEARMS);
            break;
        case CLASS_PRIEST:
            SetRandomSkill(SKILL_MACES);
            SetRandomSkill(SKILL_STAVES);
            SetRandomSkill(SKILL_DAGGERS);
            SetRandomSkill(SKILL_WANDS);
            break;
        case CLASS_SHAMAN:
            SetRandomSkill(SKILL_AXES);
            SetRandomSkill(SKILL_MACES);
            SetRandomSkill(SKILL_STAVES);
            SetRandomSkill(SKILL_2H_MACES);
            SetRandomSkill(SKILL_2H_AXES);
            SetRandomSkill(SKILL_DAGGERS);
            SetRandomSkill(SKILL_FIST_WEAPONS);
            break;
        case CLASS_MAGE:
             SetRandomSkill(SKILL_SWORDS);
             SetRandomSkill(SKILL_STAVES);
             SetRandomSkill(SKILL_DAGGERS);
             SetRandomSkill(SKILL_WANDS);
             break;
        case CLASS_WARLOCK:
             SetRandomSkill(SKILL_SWORDS);
             SetRandomSkill(SKILL_STAVES);
             SetRandomSkill(SKILL_DAGGERS);
             SetRandomSkill(SKILL_WANDS);
             break;
        case CLASS_HUNTER:
             SetRandomSkill(SKILL_SWORDS);
             SetRandomSkill(SKILL_AXES);
             SetRandomSkill(SKILL_BOWS);
             SetRandomSkill(SKILL_GUNS);
             SetRandomSkill(SKILL_2H_SWORDS);
             SetRandomSkill(SKILL_STAVES);
             SetRandomSkill(SKILL_2H_AXES);
             SetRandomSkill(SKILL_DAGGERS);
             SetRandomSkill(SKILL_CROSSBOWS);
             SetRandomSkill(SKILL_POLEARMS);
             SetRandomSkill(SKILL_FIST_WEAPONS);
             SetRandomSkill(SKILL_THROWN);
             bot->SetSkill(SKILL_MAIL, 0, skillLevel, skillLevel);
             break;
       case CLASS_ROGUE:
             SetRandomSkill(SKILL_SWORDS);
             SetRandomSkill(SKILL_AXES);
             SetRandomSkill(SKILL_BOWS);
             SetRandomSkill(SKILL_GUNS);
             SetRandomSkill(SKILL_MACES);
             SetRandomSkill(SKILL_DAGGERS);
             SetRandomSkill(SKILL_CROSSBOWS);
             SetRandomSkill(SKILL_FIST_WEAPONS);
             SetRandomSkill(SKILL_THROWN);
    }
}

/**
 * Sets a random skill value for the player bot.
 * @param id The skill ID.
 */
void PlayerbotFactory::SetRandomSkill(uint16 id)
{
    uint32 maxValue = level * 5;
    uint32 curValue = urand(maxValue - level, maxValue);
    bot->SetSkill(id, curValue, maxValue);
}

/**
 * Initializes the available spells for the player bot.
 */
void PlayerbotFactory::InitAvailableSpells()
{
    // Learn default spells for the bot
    bot->learnDefaultSpells();

    // Iterate through all creature entries
    for (uint32 id = 0; id < sCreatureStorage.GetMaxEntry(); ++id)
    {
        CreatureInfo const* co = sCreatureStorage.LookupEntry<CreatureInfo>(id);
        if (!co)
        {
            continue;
        }

        // Check if the creature is a trainer for tradeskills or class
        if (co->TrainerType != TRAINER_TYPE_TRADESKILLS && co->TrainerType != TRAINER_TYPE_CLASS)
        {
            continue;
        }

        // Check if the trainer's class matches the bot's class
        if (co->TrainerType == TRAINER_TYPE_CLASS && co->TrainerClass != bot->getClass())
        {
            continue;
        }

        uint32 trainerId = co->TrainerTemplateId;
        if (!trainerId)
        {
            trainerId = co->Entry;
        }

        // Get the trainer's spells
        TrainerSpellData const* trainer_spells = sObjectMgr.GetNpcTrainerTemplateSpells(trainerId);
        if (!trainer_spells)
        {
            trainer_spells = sObjectMgr.GetNpcTrainerSpells(trainerId);
        }

        if (!trainer_spells)
        {
            continue;
        }

        // Iterate through the trainer's spells and learn them if the bot meets the requirements
        for (TrainerSpellMap::const_iterator itr = trainer_spells->spellList.begin(); itr != trainer_spells->spellList.end(); ++itr)
        {
            TrainerSpell const* tSpell = &itr->second;

            if (!tSpell)
            {
                continue;
            }

            uint32 reqLevel = 0;

            reqLevel = tSpell->isProvidedReqLevel ? tSpell->reqLevel : std::max(reqLevel, tSpell->reqLevel);
            TrainerSpellState state = bot->GetTrainerSpellState(tSpell, reqLevel);
            if (state != TRAINER_SPELL_GREEN)
            {
                continue;
            }

            bot->learnSpell(tSpell->spell, false);
        }
    }
}

/**
 * Initializes special spells for the player bot.
 */
void PlayerbotFactory::InitSpecialSpells()
{
    // Iterate through the list of random bot spell IDs and learn each spell
    for (list<uint32>::iterator i = sPlayerbotAIConfig.randomBotSpellIds.begin(); i != sPlayerbotAIConfig.randomBotSpellIds.end(); ++i)
    {
        uint32 spellId = *i;
        bot->learnSpell(spellId, false);
    }
}

/**
 * Initializes quest-reward and auto-learned spells for the player bot.
 * These are class-specific spells that aren't learned from trainers.
 */
void PlayerbotFactory::InitQuestSpells()
{
    uint8 cls = bot->getClass();
    uint32 level = bot->getLevel();

    switch (cls)
    {
        case CLASS_HUNTER:
            if (level >= 10)
            {
                if (!bot->HasSpell(883))   bot->learnSpell(883, false);   // Call Pet
                if (!bot->HasSpell(982))   bot->learnSpell(982, false);   // Revive Pet
                if (!bot->HasSpell(1515))  bot->learnSpell(1515, false);  // Tame Beast
                if (!bot->HasSpell(6991))  bot->learnSpell(6991, false);  // Feed Pet
                if (!bot->HasSpell(5149))  bot->learnSpell(5149, false);  // Beast Training
            }
            if (level >= 12)
            {
                if (!bot->HasSpell(136))   bot->learnSpell(136, false);   // Mend Pet
            }
            break;

        case CLASS_WARLOCK:
            if (level >= 1)
            {
                if (!bot->HasSpell(688))   bot->learnSpell(688, false);   // Summon Imp
            }
            if (level >= 10)
            {
                if (!bot->HasSpell(697))   bot->learnSpell(697, false);   // Summon Voidwalker
            }
            if (level >= 20)
            {
                if (!bot->HasSpell(712))   bot->learnSpell(712, false);   // Summon Succubus
            }
            if (level >= 30)
            {
                if (!bot->HasSpell(691))   bot->learnSpell(691, false);   // Summon Felhunter
            }
            break;

        case CLASS_WARRIOR:
            if (level >= 10)
            {
                if (!bot->HasSpell(71))    bot->learnSpell(71, false);    // Defensive Stance
            }
            if (level >= 30)
            {
                if (!bot->HasSpell(2458))  bot->learnSpell(2458, false);  // Berserker Stance
            }
            break;

        case CLASS_DRUID:
            if (level >= 10)
            {
                if (!bot->HasSpell(5487))  bot->learnSpell(5487, false);  // Bear Form
            }
            if (level >= 16)
            {
                if (!bot->HasSpell(1066))  bot->learnSpell(1066, false);  // Aquatic Form
            }
            if (level >= 20)
            {
                if (!bot->HasSpell(768))   bot->learnSpell(768, false);   // Cat Form
            }
            if (level >= 30)
            {
                if (!bot->HasSpell(783))   bot->learnSpell(783, false);   // Travel Form
            }
            if (level >= 40)
            {
                if (!bot->HasSpell(9634))  bot->learnSpell(9634, false);  // Dire Bear Form
            }
            break;

        case CLASS_PALADIN:
            if (level >= 12)
            {
                if (!bot->HasSpell(7328))  bot->learnSpell(7328, false);  // Redemption
            }
            if (level >= 40)
            {
                if (!bot->HasSpell(13819)) bot->learnSpell(13819, false); // Summon Warhorse
            }
            if (level >= 60)
            {
                if (!bot->HasSpell(23214)) bot->learnSpell(23214, false); // Summon Charger
            }
            // Horde-specific
            if (bot->GetTeam() == HORDE && level >= 50)
            {
                if (!bot->HasSpell(31892)) bot->learnSpell(31892, false); // Seal of Blood
            }
            break;

        case CLASS_SHAMAN:
            // Totem quests - these vary by race/level but add common ones
            if (level >= 10)
            {
                if (!bot->HasSpell(8012))  bot->learnSpell(8012, false);  // Purge (often quest)
            }
            break;
        case CLASS_PRIEST:
            break;
        case CLASS_ROGUE:
            break;
        case CLASS_MAGE:
            break;
        default:
            break;
    }
}

/**
 * Initializes the talents for the player bot based on the specified specialization number.
 * @param specNo The specialization number.
 */
void PlayerbotFactory::InitTalents(uint32 specNo)
{
    uint32 classMask = bot->getClassMask();

    // Map to store spells by talent row
    map<uint32, vector<TalentEntry const*> > spells;
    for (uint32 i = 0; i < sTalentStore.GetNumRows(); ++i)
    {
        TalentEntry const *talentInfo = sTalentStore.LookupEntry(i);
        if (!talentInfo)
        {
            continue;
        }

        TalentTabEntry const *talentTabInfo = sTalentTabStore.LookupEntry( talentInfo->TalentTab );
        if (!talentTabInfo || talentTabInfo->OrderIndex != specNo)
        {
            continue;
        }

        if ( (classMask & talentTabInfo->ClassMask) == 0 )
        {
            continue;
        }

        spells[talentInfo->TierID].push_back(talentInfo);
    }

    uint32 freePoints = bot->GetFreeTalentPoints();
    for (map<uint32, vector<TalentEntry const*> >::iterator i = spells.begin(); i != spells.end(); ++i)
    {
        vector<TalentEntry const*> &spells = i->second;
        if (spells.empty())
        {
            sLog.outError("%s: No spells for talent row %d", bot->GetName(), i->first);
            continue;
        }

        int attemptCount = 0;
        while (!spells.empty() && (int)freePoints - (int)bot->GetFreeTalentPoints() < 5 && attemptCount++ < 3 && bot->GetFreeTalentPoints())
        {
            int index = urand(0, spells.size() - 1);
            TalentEntry const *talentInfo = spells[index];
            for (int rank = 0; rank < MAX_TALENT_RANK && bot->GetFreeTalentPoints(); ++rank)
            {
                uint32 spellId = talentInfo->SpellRank[rank];
                if (!spellId)
                {
                    continue;
                }
                bot->learnSpell(spellId, false);
                bot->UpdateFreeTalentPoints(false);
            }
            spells.erase(spells.begin() + index);
        }

        freePoints = bot->GetFreeTalentPoints();
    }
}

/**
 * Retrieves a random bot from the list of random bot accounts.
 * @return The GUID of the random bot.
 */
ObjectGuid PlayerbotFactory::GetRandomBot()
{
    vector<ObjectGuid> guids;
    // Iterate through the list of random bot accounts
    for (list<uint32>::iterator i = sPlayerbotAIConfig.randomBotAccounts.begin(); i != sPlayerbotAIConfig.randomBotAccounts.end(); i++)
    {
        uint32 accountId = *i;
        // Check if the account has any characters
        if (!sAccountMgr.GetCharactersCount(accountId))
        {
            continue;
        }

        // Query the database for character GUIDs associated with the account
        QueryResult *result = CharacterDatabase.PQuery("SELECT `guid` FROM `characters` WHERE `account` = '%u'", accountId);
        if (!result)
        {
            continue;
        }

        // Add the character GUIDs to the list if they are not already in use
        do
        {
            Field* fields = result->Fetch();
            ObjectGuid guid = ObjectGuid(fields[0].GetUInt64());
            if (!sObjectMgr.GetPlayer(guid))
            {
                guids.push_back(guid);
            }
        } while (result->NextRow());

        delete result;
    }

    // Return a random GUID from the list
    if (guids.empty())
    {
        return ObjectGuid();
    }

    int index = urand(0, guids.size() - 1);
    return guids[index];
}

/**
 * Adds previous quests to the list of quest IDs.
 * @param questId The quest ID.
 * @param questIds The list of quest IDs.
 */
void AddPrevQuests(uint32 questId, list<uint32>& questIds)
{
    Quest const *quest = sObjectMgr.GetQuestTemplate(questId);
    // Recursively add previous quests to the list
    for (Quest::PrevQuests::const_iterator iter = quest->prevQuests.begin(); iter != quest->prevQuests.end(); ++iter)
    {
        uint32 prevId = abs(*iter);
        AddPrevQuests(prevId, questIds);
        questIds.remove(prevId);
        questIds.push_back(prevId);
    }
}

/**
 * Initializes the quests for the player bot.
 */
void PlayerbotFactory::InitQuests()
{
    // Initialize the list of class-specific quest IDs if it is empty
    if (classQuestIds.empty())
    {
        ObjectMgr::QuestMap const& questTemplates = sObjectMgr.GetQuestTemplates();
        for (ObjectMgr::QuestMap::const_iterator i = questTemplates.begin(); i != questTemplates.end(); ++i)
        {
            uint32 questId = i->first;
            Quest const *quest = i->second;

            if (!quest->GetRequiredClasses() || quest->IsRepeatable())
            {
                continue;
            }

            AddPrevQuests(questId, classQuestIds);
            classQuestIds.remove(questId);
            classQuestIds.push_back(questId);
        }
    }

    int count = 0;
    // Iterate through the list of class-specific quest IDs and complete the quests for the bot
    for (list<uint32>::iterator i = classQuestIds.begin(); i != classQuestIds.end(); ++i)
    {
        uint32 questId = *i;
        Quest const *quest = sObjectMgr.GetQuestTemplate(questId);

        if (!bot->SatisfyQuestClass(quest, false) ||
                quest->GetMinLevel() > bot->getLevel() ||
                !bot->SatisfyQuestRace(quest, false))
            continue;

        bot->SetQuestStatus(questId, QUEST_STATUS_COMPLETE);
        bot->RewardQuest(quest, 0, bot, false);
        if (!(count++ % 10))
        {
            ClearInventory();
        }
    }
    ClearInventory();
}

/**
 * Clears the inventory of the player bot.
 */
void PlayerbotFactory::ClearInventory()
{
    DestroyItemsVisitor visitor(bot);
    IterateItems(&visitor);
}

/**
 * Initializes the ammo for the player bot.
 */
void PlayerbotFactory::InitAmmo()
{
    // Check if the bot's class requires ammo
    if (bot->getClass() != CLASS_HUNTER && bot->getClass() != CLASS_ROGUE && bot->getClass() != CLASS_WARRIOR)
    {
        return;
    }

    Item* const pItem = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_RANGED);
    if (!pItem)
    {
        return;
    }

    uint32 subClass = 0;
    // Determine the type of ammo required based on the ranged weapon
    switch (pItem->GetProto()->SubClass)
    {
    case ITEM_SUBCLASS_WEAPON_GUN:
        subClass = ITEM_SUBCLASS_BULLET;
        break;
    case ITEM_SUBCLASS_WEAPON_BOW:
    case ITEM_SUBCLASS_WEAPON_CROSSBOW:
        subClass = ITEM_SUBCLASS_ARROW;
        break;
    }

    if (!subClass)
    {
        return;
    }

    // Query the database for the highest level ammo that the bot can use
    QueryResult *results = WorldDatabase.PQuery("select max(`entry`), max(`RequiredLevel`) from `item_template` where `class` = '%u' and `subclass` = '%u' and `RequiredLevel` <= '%u'",
            ITEM_CLASS_PROJECTILE, subClass, bot->getLevel());
    if (!results)
    {
        return;
    }

    Field* fields = results->Fetch();
    if (fields)
    {
        uint32 entry = fields[0].GetUInt32();
        // Add the ammo to the bot's inventory
        for (int i = 0; i < 10; i++)
        {
            Item* newItem = bot->StoreNewItemInInventorySlot(entry, 200);
            if (newItem)
            {
                newItem->AddToUpdateQueueOf(bot);
            }
        }
        bot->SetAmmo(entry);
    }

    delete results;
}

/**
 * Initializes the mounts for the player bot.
 */
void PlayerbotFactory::InitMounts()
{
    map<int32, vector<uint32> > spells;

    // Iterate through all spell entries and find mount spells
    for (uint32 spellId = 0; spellId < sSpellStore.GetNumRows(); ++spellId)
    {
        SpellEntry const *spellInfo = sSpellStore.LookupEntry(spellId);
        if (!spellInfo || spellInfo->EffectAura[0] != SPELL_AURA_MOUNTED)
        {
            continue;
        }

        if (GetSpellCastTime(spellInfo) < 500 || GetSpellDuration(spellInfo) != -1)
        {
            continue;
        }

        int32 effect = max(spellInfo->EffectBasePoints[1], spellInfo->EffectBasePoints[2]);
        if (effect < 50)
        {
            continue;
        }

        spells[effect].push_back(spellId);
    }

    // Learn a random mount spell for each type of mount
    for (uint32 type = 0; type < 2; ++type)
    {
        for (map<int32, vector<uint32> >::iterator i = spells.begin(); i != spells.end(); ++i)
        {
            int32 effect = i->first;
            vector<uint32>& ids = i->second;
            uint32 index = urand(0, ids.size() - 1);
            if (index >= ids.size())
            {
                continue;
            }

            bot->learnSpell(ids[index], false);
        }
    }
}

/**
 * Initializes the potions for the player bot.
 */
void PlayerbotFactory::InitPotions()
{
    map<uint32, vector<uint32> > items;
    // Iterate through all item entries and find potions that the bot can use
    for (uint32 itemId = 0; itemId < sItemStorage.GetMaxEntry(); ++itemId)
    {
        ItemPrototype const* proto = sObjectMgr.GetItemPrototype(itemId);
        if (!proto)
        {
            continue;
        }

        if (proto->Class != ITEM_CLASS_CONSUMABLE ||
            proto->SubClass != ITEM_SUBCLASS_POTION ||
            proto->Spells[0].SpellCategory != 4 ||
            proto->Bonding != NO_BIND)
        {
            continue;
        }

        if (proto->RequiredLevel > bot->getLevel() || proto->RequiredLevel < bot->getLevel() - 10)
        {
            continue;
        }

        if (proto->RequiredSkill && !bot->HasSkill(proto->RequiredSkill))
        {
            continue;
        }

        if (proto->Area || proto->Map || proto->RequiredCityRank || proto->RequiredHonorRank)
        {
            continue;
        }

        // Add the potion to the list of items
        for (int j = 0; j < MAX_ITEM_PROTO_SPELLS; j++)
        {
            const SpellEntry* const spellInfo = sSpellStore.LookupEntry(proto->Spells[j].SpellId);
            if (!spellInfo)
            {
                continue;
            }

            for (int i = 0 ; i < 3; i++)
            {
                if (spellInfo->Effect[i] == SPELL_EFFECT_HEAL || spellInfo->Effect[i] == SPELL_EFFECT_ENERGIZE)
                {
                    items[spellInfo->Effect[i]].push_back(itemId);
                    break;
                }
            }
        }
    }

    // Add a random potion to the bot's inventory
    uint32 effects[] = { SPELL_EFFECT_HEAL, SPELL_EFFECT_ENERGIZE };
    for (int i = 0; i < sizeof(effects) / sizeof(uint32); ++i)
    {
        uint32 effect = effects[i];
        vector<uint32>& ids = items[effect];
        uint32 index = urand(0, ids.size() - 1);
        if (index >= ids.size())
        {
            continue;
        }

        uint32 itemId = ids[index];
        ItemPrototype const* proto = sObjectMgr.GetItemPrototype(itemId);
        Item* newItem = bot->StoreNewItemInInventorySlot(itemId, urand(1, proto->GetMaxStackSize()));
        if (newItem)
        {
            newItem->AddToUpdateQueueOf(bot);
        }
   }
}

/**
 * Stocks role-appropriate weapon buff consumables (oils, stones, rogue poisons).
 * Oils are not stackable, so cap them at 3 items to limit bag usage.
 * Re-running this is idempotent: already-stocked amounts are left untouched.
 */
void PlayerbotFactory::InitWeaponBuffs()
{
    PlayerbotAI* ai = bot->GetPlayerbotAI();
    if (!ai)
    {
        return;
    }

    int role = GearEvaluator(ai).Role();
    // Shaman weapon imbues own the temporary enchant slot; hunters use ranged weapons.
    if (bot->getClass() == CLASS_SHAMAN || role == GEAR_ROLE_RANGED)
    {
        return;
    }

    vector<uint32> stockIds;
    vector<uint32> stockCaps;
    uint8 level = bot->getLevel();

    if (bot->getClass() == CLASS_ROGUE)
    {
        WeaponBuffItem const* instant = WeaponBuffPolicy::FindStockItem(WBUFF_POISON_INSTANT, level);
        WeaponBuffItem const* deadly = WeaponBuffPolicy::FindStockItem(WBUFF_POISON_DEADLY, level);
        if (instant)
        {
            stockIds.push_back(instant->itemId);
            stockCaps.push_back(20);
        }
        if (deadly)
        {
            stockIds.push_back(deadly->itemId);
            stockCaps.push_back(20);
        }
        if (!instant && !deadly)
        {
            // Low-level rogues without poisons: stock a fitting stone instead.
            uint8 kinds[6];
            int count = 0;
            WeaponBuffPolicy::GetPreferredKinds(ai, false, kinds, count);
            for (int k = 0; k < count; ++k)
            {
                if (kinds[k] != WBUFF_MELEE_SHARPEN && kinds[k] != WBUFF_MELEE_WEIGHT)
                {
                    continue;
                }
                WeaponBuffItem const* stone = WeaponBuffPolicy::FindStockItem(kinds[k], level);
                if (stone)
                {
                    stockIds.push_back(stone->itemId);
                    stockCaps.push_back(20);
                }
            }
        }
    }
    else if (role == GEAR_ROLE_CASTER)
    {
        WeaponBuffItem const* oil = WeaponBuffPolicy::FindStockItem(WBUFF_SPELL_POWER, level);
        if (oil)
        {
            stockIds.push_back(oil->itemId);
            stockCaps.push_back(3); // oils have stackable=1
        }
    }
    else if (role == GEAR_ROLE_HEALER)
    {
        WeaponBuffItem const* oil = WeaponBuffPolicy::FindStockItem(WBUFF_MANA_REGEN, level);
        if (oil)
        {
            stockIds.push_back(oil->itemId);
            stockCaps.push_back(3);
        }
    }
    else
    {
        // Melee / tank: stock both bladed and blunt stones to cover weapon swaps.
        WeaponBuffItem const* sharpen = WeaponBuffPolicy::FindStockItem(WBUFF_MELEE_SHARPEN, level);
        WeaponBuffItem const* weight = WeaponBuffPolicy::FindStockItem(WBUFF_MELEE_WEIGHT, level);
        if (sharpen)
        {
            stockIds.push_back(sharpen->itemId);
            stockCaps.push_back(20);
        }
        if (weight)
        {
            stockIds.push_back(weight->itemId);
            stockCaps.push_back(20);
        }
    }

    for (size_t i = 0; i < stockIds.size(); ++i)
    {
        uint32 have = bot->GetItemCount(stockIds[i]);
        if (have >= stockCaps[i])
        {
            continue;
        }
        Item* newItem = bot->StoreNewItemInInventorySlot(stockIds[i], stockCaps[i] - have);
        if (newItem)
        {
            newItem->AddToUpdateQueueOf(bot);
        }
    }
}

/**
 * Initializes the food for the player bot.
 */
void PlayerbotFactory::InitFood()
{
    map<uint32, vector<uint32> > items;
    // Iterate through all item entries and find food that the bot can use
    for (uint32 itemId = 0; itemId < sItemStorage.GetMaxEntry(); ++itemId)
    {
        ItemPrototype const* proto = sObjectMgr.GetItemPrototype(itemId);
        if (!proto)
        {
            continue;
        }

        if (proto->Class != ITEM_CLASS_CONSUMABLE ||
            proto->SubClass != ITEM_SUBCLASS_FOOD ||
            (proto->Spells[0].SpellCategory != 11 && proto->Spells[0].SpellCategory != 59) ||
            proto->Bonding != NO_BIND)
        {
            continue;
        }

        if (proto->RequiredLevel > bot->getLevel() || proto->RequiredLevel < bot->getLevel() - 10)
        {
            continue;
        }

        if (proto->RequiredSkill && !bot->HasSkill(proto->RequiredSkill))
        {
            continue;
        }

        if (proto->Area || proto->Map || proto->RequiredCityRank || proto->RequiredHonorRank)
        {
            continue;
        }

        items[proto->Spells[0].SpellCategory].push_back(itemId);
    }

    // Add a random food item to the bot's inventory
    uint32 categories[] = { 11, 59 };
    for (int i = 0; i < sizeof(categories) / sizeof(uint32); ++i)
    {
        uint32 category = categories[i];
        vector<uint32>& ids = items[category];
        uint32 index = urand(0, ids.size() - 1);
        if (index >= ids.size())
        {
            continue;
        }

        uint32 itemId = ids[index];
        ItemPrototype const* proto = sObjectMgr.GetItemPrototype(itemId);
        Item* newItem = bot->StoreNewItemInInventorySlot(itemId, urand(1, proto->GetMaxStackSize()));
        if (newItem)
        {
            newItem->AddToUpdateQueueOf(bot);
        }
   }
}

/**
 * Cancels all auras on the player bot.
 */
void PlayerbotFactory::CancelAuras()
{
    bot->RemoveAllAuras();
}

/**
 * Initializes the inventory for the player bot.
 */
void PlayerbotFactory::InitInventory()
{
    InitInventoryTrade();
    InitInventoryEquip();
    InitInventorySkill();
}

/**
 * Initializes the skill-related items in the player bot's inventory.
 */
void PlayerbotFactory::InitInventorySkill()
{
    if (bot->HasSkill(SKILL_MINING))
    {
        StoreItem(2901, 1); // Mining Pick
    }
#if !defined(CLASSIC)
    if (bot->HasSkill(SKILL_JEWELCRAFTING))
    {
        StoreItem(20815, 1); // Jeweler's Kit
        StoreItem(20824, 1); // Simple Grinder
    }
#endif
    if (bot->HasSkill(SKILL_BLACKSMITHING) || bot->HasSkill(SKILL_ENGINEERING))
    {
        StoreItem(5956, 1); // Blacksmith Hammer
    }
    if (bot->HasSkill(SKILL_ENGINEERING))
    {
        StoreItem(6219, 1); // Arclight Spanner
    }
    if (bot->HasSkill(SKILL_ENCHANTING))
    {
        StoreItem(16207, 1); // Runed Arcanite Rod
    }
    /*if (bot->HasSkill(SKILL_INSCRIPTION)) {
        StoreItem(39505, 1); // Virtuoso Inking Set
    }*/
    if (bot->HasSkill(SKILL_SKINNING))
    {
        StoreItem(7005, 1); // Skinning Knife
    }
}

/**
 * Stores an item in the player bot's inventory.
 * @param itemId The item ID.
 * @param count The quantity of the item.
 * @return The stored item.
 */
Item* PlayerbotFactory::StoreItem(uint32 itemId, uint32 count)
{
    ItemPrototype const* proto = sObjectMgr.GetItemPrototype(itemId);
    ItemPosCountVec sDest;
    InventoryResult msg = bot->CanStoreNewItem(INVENTORY_SLOT_BAG_0, NULL_SLOT, sDest, itemId, count);
    if (msg != EQUIP_ERR_OK)
    {
        return NULL;
    }

    return bot->StoreNewItem(sDest, itemId, true, Item::GenerateItemRandomPropertyId(itemId));
}

/**
 * Initializes the trade-related items in the player bot's inventory.
 */
void PlayerbotFactory::InitInventoryTrade()
{
    vector<uint32> ids;
    // Iterate through all item entries and find trade goods that the bot can use
    for (uint32 itemId = 0; itemId < sItemStorage.GetMaxEntry(); ++itemId)
    {
        ItemPrototype const* proto = sObjectMgr.GetItemPrototype(itemId);
        if (!proto)
        {
            continue;
        }

        if (proto->Class != ITEM_CLASS_TRADE_GOODS || proto->Bonding != NO_BIND)
        {
            continue;
        }

        if (proto->ItemLevel < bot->getLevel())
        {
            continue;
        }

        if (proto->RequiredLevel > bot->getLevel() || proto->RequiredLevel < bot->getLevel() - 10)
        {
            continue;
        }

        if (proto->RequiredSkill && !bot->HasSkill(proto->RequiredSkill))
        {
            continue;
        }

        ids.push_back(itemId);
    }

    if (ids.empty())
    {
        sLog.outError("No trade items available for bot %s (%d level)", bot->GetName(), bot->getLevel());
        return;
    }

    // Add a random trade good item to the bot's inventory
    uint32 index = urand(0, ids.size() - 1);
    if (index >= ids.size())
    {
        return;
    }

    uint32 itemId = ids[index];
    ItemPrototype const* proto = sObjectMgr.GetItemPrototype(itemId);
    if (!proto)
    {
        return;
    }

    uint32 count = 1, stacks = 1;
    switch (proto->Quality)
    {
        case ITEM_QUALITY_NORMAL:
            count = proto->GetMaxStackSize();
            stacks = urand(1, 7) / auctionbot.GetRarityPriceMultiplier(proto);
            break;
        case ITEM_QUALITY_UNCOMMON:
            stacks = 1;
            count = urand(1, proto->GetMaxStackSize());
            break;
        case ITEM_QUALITY_RARE:
            stacks = 1;
            count = urand(1, min(uint32(3), proto->GetMaxStackSize()));
            break;
    }

    for (uint32 i = 0; i < stacks; i++)
    {
        StoreItem(itemId, count);
    }
}

/**
 * Initializes the equipment for the player bot.
 */
void PlayerbotFactory::InitInventoryEquip()
{
    vector<uint32> ids;

    // Determine the desired quality of items
    uint32 desiredQuality = itemQuality;
    if (urand(0, 100) < 100 * sPlayerbotAIConfig.randomGearLoweringChance && desiredQuality > ITEM_QUALITY_NORMAL)
    {
        desiredQuality--;
    }

    // Iterate through all item entries and find items that the bot can equip
    for (uint32 itemId = 0; itemId < sItemStorage.GetMaxEntry(); ++itemId)
    {
        ItemPrototype const* proto = sObjectMgr.GetItemPrototype(itemId);
        if (!proto)
        {
            continue;
        }

        // Check if the item is armor or weapon and if it can be equipped by the bot
        if (proto->Class != ITEM_CLASS_ARMOR && proto->Class != ITEM_CLASS_WEAPON || (proto->Bonding == BIND_WHEN_PICKED_UP ||
                proto->Bonding == BIND_WHEN_USE))
        {
            continue;
        }

        if (proto->Class == ITEM_CLASS_ARMOR && !CanEquipArmor(proto))
        {
            continue;
        }

        if (proto->Class == ITEM_CLASS_WEAPON && !CanEquipWeapon(proto))
        {
            continue;
        }

        if (!CanEquipItem(proto, desiredQuality))
        {
            continue;
        }

        ids.push_back(itemId);
    }

    // Add a random number of items to the bot's inventory
    int maxCount = urand(0, 3);
    int count = 0;
    for (int attempts = 0; attempts < 15; attempts++)
    {
        uint32 index = urand(0, ids.size() - 1);
        if (index >= ids.size())
        {
            continue;
        }

        uint32 itemId = ids[index];
        if (StoreItem(itemId, 1) && count++ >= maxCount)
        {
            break;
        }
   }
}

/**
 * Initializes the guild for the player bot.
 */
void PlayerbotFactory::InitGuild()
{
    // Check if the bot is already in a guild
    if (bot->GetGuildId())
    {
        return;
    }

    // Create random guilds if the list is empty
    if (sPlayerbotAIConfig.randomBotGuilds.empty())
    {
        RandomPlayerbotFactory::CreateRandomGuilds();
    }

    vector<uint32> guilds;
    for(list<uint32>::iterator i = sPlayerbotAIConfig.randomBotGuilds.begin(); i != sPlayerbotAIConfig.randomBotGuilds.end(); ++i)
    {
        guilds.push_back(*i);
    }

    if (guilds.empty())
    {
        sLog.outError("No random guilds available");
        return;
    }

    // Add the bot to a random guild
    int index = urand(0, guilds.size() - 1);
    uint32 guildId = guilds[index];
    Guild* guild = sGuildMgr.GetGuildById(guildId);
    if (!guild)
    {
        sLog.outError("Invalid guild %u", guildId);
        return;
    }

    if (guild->GetMemberSize() < 10)
    {
        guild->AddMember(bot->GetObjectGuid(), urand(GR_OFFICER, GR_INITIATE));
    }
}

// =============================================================================
// Bot auto talent assignment - TBC 2.4.3 PVE / Raid builds
// Generated from server Talent.dbc (md5 ae4adcf247db68328e171d2da703a153)
// 28 builds x 61 points, legal level-up order verified against DBC prereqs/tier gates.
// Triggered on bot login (PlayerbotHolder::OnBotLogin), level-up (Player::GiveLevel),
// and random bot regeneration (PlayerbotFactory::Randomize).
// =============================================================================
#include <algorithm>
#include <map>
#include <set>
#include <vector>

namespace
{
enum BotTalentAffinity
{
    AFF_CASTER_AFFLICTION = 0,
    AFF_CASTER_ARCANE = 1,
    AFF_CASTER_BALANCE = 2,
    AFF_CASTER_DEMONOLOGY = 3,
    AFF_CASTER_DESTRUCTION = 4,
    AFF_CASTER_ELEMENTAL = 5,
    AFF_CASTER_FIRE = 6,
    AFF_CASTER_FROST = 7,
    AFF_CASTER_SHADOW = 8,
    AFF_ENHANCEMENT = 9,
    AFF_FERAL_CAT = 10,
    AFF_HEAL_DISC = 11,
    AFF_HEAL_HOLY = 12,
    AFF_HEAL_RESTO = 13,
    AFF_HUNTER_BM = 14,
    AFF_HUNTER_MM = 15,
    AFF_HUNTER_SV = 16,
    AFF_PALADIN_RET = 17,
    AFF_ROGUE_ASSASSINATION = 18,
    AFF_ROGUE_COMBAT = 19,
    AFF_ROGUE_SUBTLETY = 20,
    AFF_TANK_BEAR = 21,
    AFF_TANK_PLATE = 22,
    AFF_WARRIOR_ARMS = 23,
    AFF_WARRIOR_FURY = 24
};

struct BotTalentBuildData
{
    uint8 cls;
    uint8 affinity;
    uint8 defaultOrder;
    const char* key;
    uint32 steps[61];
};

static const BotTalentBuildData s_botTalentBuilds[] =
{
    // warrior_arms - Arms DPS (2H)
    { CLASS_WARRIOR, AFF_WARRIOR_ARMS, 1, "warrior_arms", {
        157, 157, 157, 157, 157, 159, 159, 159, 159, 159,
        124, 124, 124, 130, 130, 126, 126, 130, 130, 130,
        121, 121, 121, 131, 131, 136, 136, 136, 136, 136,
        662, 662, 137, 133, 123, 123, 123, 123, 123, 641,
        1664, 1664, 135, 641, 641, 1824, 1824, 1824, 1824, 1824,
        1661, 158, 158, 158, 158, 158, 154, 154, 154, 154,
        154
    }},
    // warrior_fury - Fury DPS (dual wield)
    { CLASS_WARRIOR, AFF_WARRIOR_FURY, 2, "warrior_fury", {
        157, 157, 157, 157, 157, 159, 159, 159, 159, 159,
        158, 158, 158, 158, 158, 161, 161, 161, 161, 161,
        1581, 1581, 1581, 1581, 1581, 155, 155, 155, 155, 155,
        165, 1543, 1543, 1541, 1541, 156, 156, 156, 156, 156,
        1657, 1657, 1657, 167, 1659, 124, 124, 124, 130, 130,
        130, 130, 130, 126, 126, 641, 641, 641, 641, 641,
        137
    }},
    // warrior_prot - Protection tank
    { CLASS_WARRIOR, AFF_TANK_PLATE, 0, "warrior_prot", {
        157, 157, 157, 157, 157, 159, 159, 159, 159, 159,
        158, 158, 158, 158, 158, 138, 138, 138, 138, 138,
        141, 141, 141, 1601, 1601, 1601, 1601, 1601, 140, 140,
        140, 140, 140, 153, 145, 144, 144, 144, 146, 146,
        146, 152, 150, 1654, 1654, 1654, 702, 702, 702, 702,
        702, 148, 1652, 1652, 1652, 1653, 1653, 1653, 1653, 1653,
        1666
    }},
    // paladin_holy - Holy healer
    { CLASS_PALADIN, AFF_HEAL_HOLY, 0, "paladin_holy", {
        1449, 1449, 1449, 1449, 1449, 1463, 1463, 1463, 1463, 1463,
        1444, 1444, 1444, 1432, 1432, 1432, 1432, 1432, 1435, 1628,
        1628, 1461, 1461, 1461, 1461, 1461, 1446, 1446, 1433, 1465,
        1465, 1465, 1743, 1743, 1627, 1627, 1627, 1627, 1627, 1745,
        1745, 1745, 1502, 1744, 1744, 1746, 1746, 1746, 1746, 1746,
        1747, 1401, 1401, 1401, 1401, 1401, 1407, 1407, 1407, 1407,
        1407
    }},
    // paladin_prot - Protection tank
    { CLASS_PALADIN, AFF_TANK_PLATE, 3, "paladin_prot", {
        1450, 1450, 1450, 1450, 1450, 1449, 1449, 1449, 1449, 1449,
        1422, 1422, 1422, 1422, 1422, 1421, 1421, 1421, 1421, 1421,
        1630, 1630, 1630, 1425, 1425, 1423, 1423, 1423, 1423, 1423,
        1442, 1501, 1501, 1501, 1424, 1424, 1424, 1629, 1629, 1629,
        1629, 1629, 1748, 1748, 1521, 1521, 1521, 1749, 1749, 1431,
        1750, 1750, 1430, 1829, 1829, 1751, 1751, 1751, 1751, 1751,
        1754
    }},
    // paladin_ret - Retribution DPS
    { CLASS_PALADIN, AFF_PALADIN_RET, 1, "paladin_ret", {
        1407, 1407, 1407, 1407, 1407, 1401, 1401, 1401, 1401, 1401,
        1631, 1631, 1464, 1464, 1464, 1411, 1411, 1411, 1411, 1411,
        1481, 1633, 1633, 1633, 1755, 1755, 1755, 1410, 1410, 1410,
        1409, 1756, 1756, 1402, 1402, 1402, 1402, 1402, 1758, 1758,
        1758, 1441, 1761, 1761, 1761, 1632, 1632, 1757, 1757, 1757,
        1759, 1759, 1759, 1759, 1759, 1823, 1403, 1403, 1403, 1403,
        1403
    }},
    // hunter_bm - Beast Mastery
    { CLASS_HUNTER, AFF_HUNTER_BM, 1, "hunter_bm", {
        1382, 1382, 1382, 1382, 1382, 1389, 1389, 1389, 1389, 1389,
        1624, 1624, 1395, 1395, 1395, 1396, 1396, 1396, 1396, 1396,
        1393, 1393, 1393, 1393, 1393, 1390, 1390, 1387, 1397, 1397,
        1397, 1397, 1397, 1800, 1800, 1800, 1386, 1802, 1802, 1802,
        1803, 1344, 1344, 1344, 1344, 1344, 1342, 1342, 1342, 1342,
        1342, 1345, 1343, 1343, 1343, 1343, 1349, 1349, 1349, 1349,
        1349
    }},
    // hunter_mm - Marksmanship
    { CLASS_HUNTER, AFF_HUNTER_MM, 0, "hunter_mm", {
        1344, 1344, 1344, 1344, 1344, 1342, 1342, 1342, 1342, 1342,
        1343, 1343, 1343, 1343, 1343, 1345, 1348, 1348, 1348, 1348,
        1348, 1349, 1349, 1349, 1349, 1349, 1353, 1362, 1362, 1362,
        1362, 1362, 1806, 1806, 1806, 1361, 1807, 1807, 1807, 1807,
        1807, 1808, 1623, 1623, 1623, 1301, 1301, 1301, 1311, 1311,
        1311, 1311, 1311, 1622, 1622, 1622, 1622, 1622, 1310, 1310,
        1310
    }},
    // hunter_sv - Survival
    { CLASS_HUNTER, AFF_HUNTER_SV, 3, "hunter_sv", {
        1623, 1623, 1623, 1301, 1301, 1301, 1311, 1311, 1311, 1311,
        1311, 1622, 1622, 1622, 1622, 1622, 1310, 1310, 1310, 1820,
        1820, 1820, 1810, 1810, 1321, 1321, 1321, 1303, 1303, 1303,
        1303, 1303, 1812, 1812, 1812, 1813, 1813, 1813, 1813, 1813,
        1814, 1344, 1344, 1344, 1344, 1344, 1342, 1342, 1342, 1342,
        1342, 1345, 1343, 1343, 1343, 1343, 1349, 1349, 1349, 1349,
        1349
    }},
    // rogue_combat - Combat DPS
    { CLASS_ROGUE, AFF_ROGUE_COMBAT, 0, "rogue_combat", {
        201, 201, 186, 186, 186, 186, 186, 1827, 1827, 1827,
        181, 181, 181, 181, 181, 187, 187, 187, 187, 187,
        301, 204, 204, 221, 221, 221, 221, 221, 242, 242,
        242, 242, 242, 223, 206, 206, 1703, 1703, 1122, 1122,
        1122, 1705, 1705, 205, 1707, 1825, 1825, 1825, 1825, 1825,
        1709, 270, 270, 270, 270, 270, 261, 261, 261, 261,
        261
    }},
    // rogue_assassination - Assassination DPS
    { CLASS_ROGUE, AFF_ROGUE_ASSASSINATION, 2, "rogue_assassination", {
        270, 270, 270, 270, 270, 276, 276, 276, 273, 273,
        273, 274, 274, 277, 277, 277, 281, 269, 269, 269,
        269, 269, 682, 682, 682, 682, 682, 268, 268, 268,
        268, 268, 280, 1762, 283, 283, 283, 283, 283, 382,
        1719, 201, 201, 186, 186, 186, 186, 186, 1827, 1827,
        1827, 181, 181, 181, 181, 181, 221, 221, 221, 221,
        221
    }},
    // rogue_subtlety - Subtlety DPS
    { CLASS_ROGUE, AFF_ROGUE_SUBTLETY, 3, "rogue_subtlety", {
        261, 261, 261, 261, 261, 244, 244, 244, 244, 244,
        1700, 1700, 245, 245, 245, 303, 1123, 1123, 1123, 247,
        247, 265, 265, 681, 284, 1713, 1713, 1713, 1702, 1702,
        1702, 1702, 1702, 381, 1722, 1712, 1712, 1712, 1712, 1712,
        1714, 270, 270, 270, 270, 270, 276, 276, 276, 273,
        273, 273, 274, 274, 281, 269, 269, 269, 269, 269,
        272
    }},
    // priest_disc_heal - Discipline healer
    { CLASS_PRIEST, AFF_HEAL_DISC, 3, "priest_disc_heal", {
        345, 345, 345, 345, 345, 352, 352, 352, 352, 352,
        343, 343, 343, 347, 347, 347, 341, 341, 341, 341,
        341, 1201, 1201, 1201, 1201, 1201, 351, 1770, 1770, 1202,
        1202, 1202, 1202, 1202, 322, 1772, 1772, 1772, 1772, 1772,
        1774, 410, 410, 406, 406, 406, 401, 401, 401, 401,
        401, 1181, 1181, 1181, 1181, 1181, 361, 361, 361, 408,
        408
    }},
    // priest_holy_heal - Holy healer
    { CLASS_PRIEST, AFF_HEAL_HOLY, 0, "priest_holy_heal", {
        345, 345, 345, 345, 345, 352, 352, 352, 352, 352,
        343, 343, 343, 347, 347, 347, 344, 344, 348, 410,
        410, 406, 406, 406, 401, 401, 401, 401, 1181, 1181,
        1181, 1181, 1181, 361, 361, 361, 408, 408, 408, 1635,
        1635, 1561, 402, 402, 402, 402, 402, 404, 404, 404,
        404, 404, 1768, 1768, 1768, 1767, 1767, 1767, 1767, 1767,
        1815
    }},
    // priest_shadow - Shadow DPS
    { CLASS_PRIEST, AFF_CASTER_SHADOW, 1, "priest_shadow", {
        345, 345, 345, 345, 345, 342, 342, 342, 342, 342,
        348, 343, 343, 465, 465, 465, 465, 465, 482, 482,
        463, 463, 463, 463, 463, 481, 481, 481, 481, 481,
        501, 881, 881, 461, 461, 461, 461, 461, 484, 1638,
        1638, 1777, 1777, 1777, 462, 462, 462, 462, 462, 521,
        1778, 1778, 1778, 1778, 1778, 1816, 1816, 1816, 1816, 1816,
        1779
    }},
    // shaman_elemental - Elemental DPS
    { CLASS_SHAMAN, AFF_CASTER_ELEMENTAL, 2, "shaman_elemental", {
        563, 563, 563, 563, 563, 564, 564, 564, 564, 564,
        1640, 1640, 1640, 561, 561, 561, 574, 575, 575, 575,
        575, 575, 562, 562, 562, 562, 562, 567, 567, 1642,
        1642, 1642, 1645, 1645, 1645, 1641, 1641, 565, 1682, 1682,
        1682, 1682, 1682, 1685, 1685, 1685, 721, 721, 721, 721,
        721, 573, 1683, 1683, 1683, 1686, 1686, 1686, 1686, 1686,
        1687
    }},
    // shaman_enhancement - Enhancement DPS
    { CLASS_SHAMAN, AFF_ENHANCEMENT, 1, "shaman_enhancement", {
        612, 614, 614, 614, 614, 613, 613, 613, 613, 613,
        614, 607, 607, 607, 605, 605, 609, 609, 610, 610,
        617, 602, 602, 602, 602, 602, 615, 615, 615, 615,
        615, 611, 611, 611, 1647, 1647, 616, 1691, 1691, 1691,
        1643, 1643, 1643, 1643, 1643, 1690, 1692, 1692, 1692, 901,
        1689, 1689, 1689, 1689, 1689, 1693, 601, 601, 601, 601,
        601
    }},
    // shaman_restoration - Restoration healer
    { CLASS_SHAMAN, AFF_HEAL_RESTO, 0, "shaman_restoration", {
        586, 586, 586, 586, 586, 593, 593, 593, 593, 593,
        581, 581, 581, 595, 595, 595, 595, 595, 587, 587,
        587, 587, 587, 583, 583, 583, 1646, 1646, 1646, 588,
        588, 588, 588, 588, 594, 594, 594, 594, 594, 1648,
        1648, 1648, 591, 592, 592, 592, 592, 592, 590, 1699,
        1699, 1699, 1696, 1696, 1696, 1697, 1697, 1698, 1695, 1695,
        1695
    }},
    // mage_fire - Fire DPS
    { CLASS_MAGE, AFF_CASTER_FIRE, 0, "mage_fire", {
        26, 26, 26, 26, 26, 30, 30, 30, 30, 30,
        34, 34, 34, 34, 34, 28, 28, 27, 27, 27,
        1141, 1141, 31, 31, 31, 29, 23, 23, 25, 25,
        25, 1639, 1639, 1639, 24, 24, 1730, 1730, 1730, 33,
        33, 33, 32, 35, 35, 35, 35, 35, 1731, 1733,
        1733, 1733, 36, 1732, 1732, 1734, 1734, 1734, 1734, 1734,
        1735
    }},
    // mage_frost - Frost DPS
    { CLASS_MAGE, AFF_CASTER_FROST, 1, "mage_frost", {
        37, 37, 37, 37, 37, 1649, 1649, 1649, 73, 73,
        73, 73, 73, 38, 38, 38, 62, 62, 61, 61,
        61, 69, 63, 63, 63, 741, 741, 66, 66, 66,
        67, 67, 67, 67, 67, 1736, 1736, 1736, 72, 64,
        64, 64, 1737, 1737, 68, 68, 68, 68, 68, 71,
        1738, 1738, 1738, 1738, 1738, 1740, 1740, 1740, 1740, 1740,
        1741
    }},
    // mage_arcane - Arcane DPS
    { CLASS_MAGE, AFF_CASTER_ARCANE, 3, "mage_arcane", {
        76, 76, 76, 76, 76, 74, 74, 75, 75, 75,
        75, 75, 1650, 1650, 1650, 88, 88, 1142, 1142, 1142,
        86, 77, 77, 77, 77, 77, 421, 421, 421, 1725,
        1725, 1725, 87, 1826, 1826, 1728, 1728, 1728, 1728, 1728,
        1729, 26, 26, 26, 26, 26, 30, 30, 30, 30,
        30, 34, 34, 34, 34, 34, 28, 28, 27, 27,
        27
    }},
    // warlock_affliction - Affliction DPS
    { CLASS_WARLOCK, AFF_CASTER_AFFLICTION, 1, "warlock_affliction", {
        1003, 1003, 1003, 1003, 1003, 1005, 1005, 1005, 1005, 1005,
        1007, 1007, 1101, 1101, 1284, 1284, 1001, 1001, 1001, 1001,
        1001, 1061, 1021, 1021, 1002, 1002, 1764, 1764, 1764, 1041,
        1042, 1042, 1042, 1042, 1042, 1669, 1669, 1669, 1669, 1669,
        1670, 944, 944, 944, 944, 944, 941, 941, 941, 941,
        941, 943, 943, 943, 943, 943, 981, 981, 981, 981,
        981
    }},
    // warlock_demonology - Demonology DPS
    { CLASS_WARLOCK, AFF_CASTER_DEMONOLOGY, 2, "warlock_demonology", {
        1223, 1223, 1223, 1223, 1223, 1222, 1222, 1222, 1221, 1221,
        1242, 1242, 1242, 1225, 1225, 1225, 1226, 1241, 1241, 1241,
        1671, 1671, 1671, 1227, 1227, 1262, 1262, 1262, 1262, 1262,
        1281, 1261, 1261, 1244, 1244, 1244, 1244, 1244, 1282, 1263,
        1263, 1263, 1673, 1673, 1673, 1673, 1673, 1672, 1680, 1680,
        1680, 944, 944, 944, 944, 944, 941, 941, 941, 941,
        941
    }},
    // warlock_destruction - Destruction DPS
    { CLASS_WARLOCK, AFF_CASTER_DESTRUCTION, 0, "warlock_destruction", {
        944, 944, 944, 944, 944, 941, 941, 941, 941, 941,
        943, 943, 943, 943, 943, 982, 982, 982, 982, 982,
        981, 981, 981, 981, 981, 963, 985, 985, 964, 964,
        961, 961, 961, 961, 961, 967, 986, 986, 966, 966,
        966, 966, 966, 1679, 1679, 1679, 1817, 1817, 1817, 968,
        1678, 1678, 1678, 1677, 1677, 1677, 1677, 1677, 1676, 983,
        983
    }},
    // druid_balance - Balance DPS
    { CLASS_DRUID, AFF_CASTER_BALANCE, 2, "druid_balance", {
        762, 762, 762, 762, 762, 1822, 1822, 763, 763, 787,
        787, 787, 788, 764, 764, 792, 792, 792, 792, 792,
        784, 784, 784, 1782, 1782, 1782, 789, 783, 783, 783,
        790, 790, 790, 790, 790, 1783, 1783, 793, 1785, 1785,
        1785, 1786, 1786, 1786, 1786, 1786, 1787, 761, 821, 821,
        821, 821, 821, 824, 824, 824, 824, 824, 829, 829,
        829
    }},
    // druid_feral_cat - Feral cat DPS
    { CLASS_DRUID, AFF_FERAL_CAT, 1, "druid_feral_cat", {
        796, 796, 796, 796, 796, 795, 795, 795, 795, 795,
        799, 799, 799, 797, 797, 794, 794, 794, 807, 807,
        798, 798, 798, 802, 802, 803, 803, 803, 801, 801,
        805, 805, 1162, 808, 808, 808, 808, 808, 1794, 1794,
        1794, 1793, 1793, 1793, 809, 1798, 1798, 1795, 1795, 1795,
        1795, 1795, 1796, 804, 1792, 1792, 821, 821, 821, 821,
        821
    }},
    // druid_feral_bear - Guardian bear tank
    { CLASS_DRUID, AFF_TANK_BEAR, 3, "druid_feral_bear", {
        796, 796, 796, 796, 796, 799, 799, 799, 794, 794,
        794, 797, 797, 795, 795, 795, 795, 795, 798, 798,
        798, 807, 807, 804, 802, 802, 803, 803, 803, 801,
        801, 808, 808, 808, 808, 808, 1794, 1794, 1794, 1793,
        1793, 1793, 809, 1798, 1798, 1795, 1795, 1795, 1795, 1795,
        1796, 822, 822, 822, 822, 822, 821, 821, 821, 821,
        821
    }},
    // druid_restoration - Restoration healer
    { CLASS_DRUID, AFF_HEAL_RESTO, 0, "druid_restoration", {
        821, 821, 821, 821, 821, 824, 824, 824, 824, 824,
        822, 822, 822, 822, 822, 823, 823, 823, 823, 823,
        829, 829, 829, 841, 841, 841, 827, 843, 843, 843,
        843, 843, 830, 830, 830, 831, 828, 828, 828, 828,
        828, 1788, 1788, 825, 825, 825, 825, 825, 1797, 1797,
        1797, 844, 1790, 1790, 1790, 1789, 1789, 1789, 1789, 1789,
        1791
    }},
};
static const uint32 s_botTalentBuildCount = sizeof(s_botTalentBuilds) / sizeof(s_botTalentBuilds[0]);

// Keystone / signature-skill talents highlighted in the PVE talent path table
static const uint32 s_botTalentKeystones[] = {
    29, 36, 69, 71, 86, 87, 135, 148, 153, 167, 205, 322,
    521, 573, 590, 591, 681, 793, 809, 844, 901, 968, 1282, 1345,
    1361, 1386, 1430, 1481, 1502, 1659, 1666, 1670, 1672, 1676, 1687, 1693,
    1698, 1714, 1719, 1735, 1741, 1754, 1774, 1779, 1787, 1791, 1796, 1803,
    1808, 1812, 1814, 1815, 1823,
};
static const uint32 s_botTalentKeystoneCount = sizeof(s_botTalentKeystones) / sizeof(s_botTalentKeystones[0]);

struct BotTalentGearSignals
{
    int items;
    bool shield;
    bool twoHand;
    bool dualWield;
    bool dagger;
    bool staff;
    bool rangedWeapon;
    bool wand;
    int plate, mail, leather, cloth;
    int str, agi, intel, spi, sta;
    int defense, dodge, parry, block;
    int crit, hit, haste;
    BotTalentGearSignals() : items(0), shield(false), twoHand(false), dualWield(false),
        dagger(false), staff(false), rangedWeapon(false), wand(false),
        plate(0), mail(0), leather(0), cloth(0), str(0), agi(0), intel(0), spi(0), sta(0),
        defense(0), dodge(0), parry(0), block(0), crit(0), hit(0), haste(0) {}
};

struct BotTalentPlan
{
    const BotTalentBuildData* data;
    std::map<uint32, int> final;
    std::map<uint32, int> firstStep;
    int mainTab;
    int spentTab[3];
    std::vector<uint32> priority;   // keystones + prereq chains first, then remaining steps
    BotTalentPlan() : data(NULL), mainTab(0) { spentTab[0] = spentTab[1] = spentTab[2] = 0; }
};

typedef std::map<uint32, TalentEntry const*> BotTalentLookup;

static TalentEntry const* BotFindTalent(BotTalentLookup const& lookup, uint32 id)
{
    BotTalentLookup::const_iterator it = lookup.find(id);
    return it == lookup.end() ? NULL : it->second;
}

static int BotTabOrder(TalentTabEntry const* tab)
{
    return tab ? (int)tab->OrderIndex : -1;
}

static bool BotIsKeystone(uint32 talentId)
{
    for (uint32 i = 0; i < s_botTalentKeystoneCount; ++i)
        if (s_botTalentKeystones[i] == talentId)
            return true;
    return false;
}

static int BotLearnedRank(Player* bot, TalentEntry const* t)
{
    if (!t)
        return 0;
    for (int r = MAX_TALENT_RANK - 1; r >= 0; --r)
        if (t->SpellRank[r] && bot->HasSpell(t->SpellRank[r]))
            return r + 1;
    return 0;
}

static bool BotCanLearnStep(BotTalentLookup const& lookup, Player* bot,
    uint32 talentId, std::map<uint32, int> const& cur, int const spentTab[3])
{
    TalentEntry const* t = BotFindTalent(lookup, talentId);
    if (!t)
        return false;
    TalentTabEntry const* tab = sTalentTabStore.LookupEntry(t->TalentTab);
    int order = BotTabOrder(tab);
    if (order < 0 || order > 2)
        return false;
    // tier gate: spent in this tree >= tier * 5 (TierID is 0-based)
    if (spentTab[order] < (int)(t->TierID * MAX_TALENT_RANK))
        return false;
    if (t->PrereqTalent_0)
    {
        std::map<uint32, int>::const_iterator pit = cur.find(t->PrereqTalent_0);
        int hasRank = pit == cur.end() ? 0 : pit->second;
        if (hasRank < (int)t->PrereqRank_0 + 1)
            return false;
    }
    if (t->RequiredSpellID && !bot->HasSpell(t->RequiredSpellID))
        return false;
    return true;
}

static void BotBuildPlan(BotTalentLookup const& lookup, BotTalentPlan& plan)
{
    for (int i = 0; i < 61; ++i)
    {
        uint32 id = plan.data->steps[i];
        ++plan.final[id];
        if (!plan.firstStep.count(id))
            plan.firstStep[id] = i;
        TalentEntry const* t = BotFindTalent(lookup, id);
        int order = BotTabOrder(sTalentTabStore.LookupEntry(t ? t->TalentTab : 0));
        if (order >= 0 && order <= 2)
            ++plan.spentTab[order];
    }
    int best = -1;
    for (int t = 0; t < 3; ++t)
        if (plan.spentTab[t] > best)
        {
            best = plan.spentTab[t];
            plan.mainTab = t;
        }
    std::set<uint32> critical;
    // prerequisite chain closure for every keystone in this build
    for (int i = 0; i < 61; ++i)
    {
        uint32 id = plan.data->steps[i];
        if (!BotIsKeystone(id) || !plan.final.count(id))
            continue;
        uint32 curId = id;
        int guard = 0;
        while (curId && plan.final.count(curId) && guard++ < 16)
        {
            critical.insert(curId);
            TalentEntry const* t = BotFindTalent(lookup, curId);
            curId = t ? t->PrereqTalent_0 : 0;
        }
    }
    std::set<uint32> emitted;
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i < 61; ++i)
        {
            uint32 id = plan.data->steps[i];
            if (emitted.count(id))
                continue;
            if ((pass == 0) != (critical.count(id) != 0))
                continue;
            plan.priority.push_back(id);
            emitted.insert(id);
        }
}

// Simulate spending available points along this build; return how many keystones
// remain reachable despite the bot's current (possibly drifted) talent distribution.
static int BotReachableKeystones(BotTalentLookup const& lookup, Player* bot,
    BotTalentPlan const& plan, std::map<uint32, int> cur, int const spentTabIn[3], uint32 freePoints)
{
    int spentTab[3] = {spentTabIn[0], spentTabIn[1], spentTabIn[2]};
    int keys = 0;
    std::set<uint32> counted;
    while (freePoints > 0)
    {
        bool progressed = false;
        for (size_t i = 0; i < plan.priority.size(); ++i)
        {
            uint32 id = plan.priority[i];
            std::map<uint32, int>::const_iterator fit = plan.final.find(id);
            if (fit == plan.final.end() || cur[id] >= fit->second)
                continue;
            if (!BotCanLearnStep(lookup, bot, id, cur, spentTab))
                continue;
            TalentEntry const* t = BotFindTalent(lookup, id);
            int order = BotTabOrder(sTalentTabStore.LookupEntry(t->TalentTab));
            ++cur[id];
            ++spentTab[order];
            --freePoints;
            if (BotIsKeystone(id) && !counted.count(id))
            {
                counted.insert(id);
                ++keys;
            }
            progressed = true;
            break;
        }
        if (!progressed)
            break;
    }
    return keys;
}

static BotTalentGearSignals BotCollectGearSignals(Player* bot)
{
    BotTalentGearSignals s;
    for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
    {
        Item* item = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
        if (!item)
            continue;
        ItemPrototype const* p = item->GetProto();
        if (!p || p->Class != ITEM_CLASS_ARMOR && p->Class != ITEM_CLASS_WEAPON)
            continue;
        ++s.items;
        if (p->Class == ITEM_CLASS_ARMOR)
        {
            switch (p->SubClass)
            {
                case ITEM_SUBCLASS_ARMOR_CLOTH:   ++s.cloth; break;
                case ITEM_SUBCLASS_ARMOR_LEATHER: ++s.leather; break;
                case ITEM_SUBCLASS_ARMOR_MAIL:    ++s.mail; break;
                case ITEM_SUBCLASS_ARMOR_PLATE:   ++s.plate; break;
                case ITEM_SUBCLASS_ARMOR_SHIELD:
                case ITEM_SUBCLASS_ARMOR_BUCKLER: s.shield = true; break;
            }
        }
        else
        {
            if (slot == EQUIPMENT_SLOT_MAINHAND)
            {
                if (p->InventoryType == INVTYPE_2HWEAPON ||
                    p->SubClass == ITEM_SUBCLASS_WEAPON_AXE2 ||
                    p->SubClass == ITEM_SUBCLASS_WEAPON_MACE2 ||
                    p->SubClass == ITEM_SUBCLASS_WEAPON_SWORD2 ||
                    p->SubClass == ITEM_SUBCLASS_WEAPON_POLEARM ||
                    p->SubClass == ITEM_SUBCLASS_WEAPON_STAFF)
                    s.twoHand = true;
                if (p->SubClass == ITEM_SUBCLASS_WEAPON_DAGGER)
                    s.dagger = true;
                if (p->SubClass == ITEM_SUBCLASS_WEAPON_STAFF)
                    s.staff = true;
            }
            else if (slot == EQUIPMENT_SLOT_OFFHAND)
            {
                if (p->InventoryType == INVTYPE_WEAPON ||
                    p->InventoryType == INVTYPE_WEAPONOFFHAND ||
                    p->InventoryType == INVTYPE_WEAPONMAINHAND)
                {
                    s.dualWield = true;
                    if (p->SubClass == ITEM_SUBCLASS_WEAPON_DAGGER)
                        s.dagger = true;
                }
            }
            else if (slot == EQUIPMENT_SLOT_RANGED)
            {
                s.rangedWeapon = true;
                if (p->SubClass == ITEM_SUBCLASS_WEAPON_WAND)
                    s.wand = true;
            }
        }
        for (int i = 0; i < MAX_ITEM_PROTO_STATS; ++i)
        {
            int v = (int)p->ItemStat[i].ItemStatValue;
            if (v == 0)
                continue;
            switch (p->ItemStat[i].ItemStatType)
            {
                case ITEM_MOD_STRENGTH:            s.str += v; break;
                case ITEM_MOD_AGILITY:             s.agi += v; break;
                case ITEM_MOD_INTELLECT:           s.intel += v; break;
                case ITEM_MOD_SPIRIT:              s.spi += v; break;
                case ITEM_MOD_STAMINA:             s.sta += v; break;
                case ITEM_MOD_DEFENSE_SKILL_RATING:s.defense += v; break;
                case ITEM_MOD_DODGE_RATING:        s.dodge += v; break;
                case ITEM_MOD_PARRY_RATING:        s.parry += v; break;
                case ITEM_MOD_BLOCK_RATING:        s.block += v; break;
                case ITEM_MOD_CRIT_RATING:
                case ITEM_MOD_CRIT_MELEE_RATING:
                case ITEM_MOD_CRIT_RANGED_RATING:
                case ITEM_MOD_CRIT_SPELL_RATING:   s.crit += v; break;
                case ITEM_MOD_HIT_RATING:
                case ITEM_MOD_HIT_MELEE_RATING:
                case ITEM_MOD_HIT_RANGED_RATING:
                case ITEM_MOD_HIT_SPELL_RATING:    s.hit += v; break;
                case ITEM_MOD_HASTE_RATING:
                case ITEM_MOD_HASTE_MELEE_RATING:
                case ITEM_MOD_HASTE_RANGED_RATING:
                case ITEM_MOD_HASTE_SPELL_RATING:  s.haste += v; break;
            }
        }
    }
    return s;
}

// Returns > 0 when equipment clearly points at this affinity; 0 = undecided.
static float BotScoreGear(BotTalentGearSignals const& s, uint8 affinity)
{
    if (s.items < 2)
        return 0.0f;
    float x = 0.0f;
    switch (affinity)
    {
        case AFF_TANK_PLATE:
            x = s.plate * 3.0f + (s.shield ? 18.0f : -12.0f) + s.sta * 0.16f +
                s.defense * 0.10f + (s.dodge + s.parry + s.block) * 0.12f + s.str * 0.06f;
            if (s.twoHand || s.dualWield) x -= 14.0f;
            break;
        case AFF_TANK_BEAR:
            x = s.leather * 3.0f + s.sta * 0.22f + s.defense * 0.10f +
                (s.dodge + s.parry) * 0.12f + s.agi * 0.10f + s.str * 0.05f;
            if (s.shield || s.plate) x -= 8.0f;
            break;
        case AFF_HEAL_HOLY:
            x = (s.cloth * 3.0f + s.mail * 2.0f + s.leather * 2.0f) +
                s.intel * 0.16f + s.spi * 0.22f + s.sta * 0.04f + s.crit * 0.06f;
            if (s.shield) x += 4.0f;
            break;
        case AFF_HEAL_DISC:
            x = s.cloth * 3.0f + s.intel * 0.20f + s.spi * 0.12f +
                s.sta * 0.08f + s.crit * 0.10f + s.wand * 3.0f;
            break;
        case AFF_HEAL_RESTO:
            x = s.mail * 3.5f + s.intel * 0.18f + s.spi * 0.16f +
                s.sta * 0.06f + s.crit * 0.06f;
            if (s.shield) x += 4.0f;
            break;
        case AFF_WARRIOR_ARMS:
            x = s.plate * 3.0f + s.str * 0.22f + s.crit * 0.12f + s.hit * 0.08f +
                (s.twoHand ? 16.0f : 0.0f) + (s.shield ? -12.0f : 4.0f);
            if (s.dualWield) x -= 5.0f;
            break;
        case AFF_WARRIOR_FURY:
            x = s.plate * 3.0f + s.str * 0.22f + s.agi * 0.06f + s.crit * 0.12f +
                (s.dualWield ? 18.0f : -8.0f) + (s.shield ? -14.0f : 2.0f);
            if (s.twoHand) x -= 8.0f;
            break;
        case AFF_PALADIN_RET:
            x = s.plate * 3.0f + s.str * 0.24f + s.agi * 0.06f + s.crit * 0.12f +
                (s.twoHand ? 14.0f : 2.0f) + (s.shield ? -10.0f : 3.0f);
            break;
        case AFF_ENHANCEMENT:
            x = s.mail * 3.5f + s.str * 0.16f + s.agi * 0.18f + s.crit * 0.12f +
                (s.dualWield ? 12.0f : 0.0f) + (s.intel > s.str + s.agi ? -8.0f : 0.0f);
            break;
        case AFF_ROGUE_COMBAT:
            x = s.leather * 3.5f + s.agi * 0.24f + s.str * 0.10f + s.crit * 0.12f +
                (s.dualWield ? 8.0f : 0.0f) + (s.dagger ? -6.0f : 6.0f) + s.hit * 0.06f;
            break;
        case AFF_ROGUE_ASSASSINATION:
            x = s.leather * 3.5f + s.agi * 0.22f + s.crit * 0.12f +
                (s.dagger ? 14.0f : -5.0f) + s.hit * 0.06f;
            break;
        case AFF_ROGUE_SUBTLETY:
            x = s.leather * 3.5f + s.agi * 0.24f + s.sta * 0.08f + s.crit * 0.10f +
                (s.dagger ? 4.0f : 2.0f) + s.haste * 0.05f;
            break;
        case AFF_FERAL_CAT:
            x = s.leather * 3.5f + s.agi * 0.24f + s.str * 0.10f + s.crit * 0.12f +
                (s.twoHand ? 4.0f : 0.0f) + s.sta * 0.04f;
            break;
        case AFF_HUNTER_BM:
            x = (s.rangedWeapon ? 14.0f : 0.0f) + s.mail * 3.0f + s.agi * 0.22f +
                s.sta * 0.10f + s.crit * 0.08f;
            break;
        case AFF_HUNTER_MM:
            x = (s.rangedWeapon ? 14.0f : 0.0f) + s.mail * 3.0f + s.agi * 0.24f +
                s.crit * 0.16f + s.hit * 0.10f;
            break;
        case AFF_HUNTER_SV:
            x = (s.rangedWeapon ? 14.0f : 0.0f) + s.mail * 3.0f + s.agi * 0.20f +
                s.sta * 0.16f + s.hit * 0.08f;
            break;
        case AFF_CASTER_SHADOW:
            x = s.cloth * 3.5f + s.intel * 0.20f + s.spi * 0.10f +
                s.crit * 0.14f + s.hit * 0.08f + (s.wand ? 3.0f : 0.0f);
            break;
        case AFF_CASTER_FIRE:
            x = s.cloth * 3.5f + s.intel * 0.18f + s.crit * 0.22f + s.haste * 0.10f +
                (s.wand ? 2.0f : 0.0f);
            break;
        case AFF_CASTER_FROST:
            x = s.cloth * 3.5f + s.intel * 0.22f + s.sta * 0.10f + s.crit * 0.08f +
                (s.wand ? 2.0f : 0.0f);
            break;
        case AFF_CASTER_ARCANE:
            x = s.cloth * 3.5f + s.intel * 0.24f + s.sta * 0.06f + s.crit * 0.10f;
            break;
        case AFF_CASTER_AFFLICTION:
            x = s.cloth * 3.5f + s.sta * 0.16f + s.intel * 0.14f + s.spi * 0.10f +
                (s.wand ? 4.0f : 0.0f);
            break;
        case AFF_CASTER_DEMONOLOGY:
            x = s.cloth * 3.5f + s.intel * 0.22f + s.sta * 0.10f + s.spi * 0.06f;
            break;
        case AFF_CASTER_DESTRUCTION:
            x = s.cloth * 3.5f + s.intel * 0.16f + s.crit * 0.22f + s.haste * 0.10f;
            break;
        case AFF_CASTER_ELEMENTAL:
            x = s.mail * 3.5f + s.intel * 0.22f + s.crit * 0.16f + s.hit * 0.08f;
            break;
        case AFF_CASTER_BALANCE:
            x = s.leather * 3.5f + s.intel * 0.22f + s.spi * 0.10f + s.crit * 0.14f +
                (s.staff ? 4.0f : 0.0f);
            break;
    }
    return x;
}

static int BotDefaultBuildForClass(uint8 cls)
{
    for (uint32 i = 0; i < s_botTalentBuildCount; ++i)
        if (s_botTalentBuilds[i].cls == cls && s_botTalentBuilds[i].defaultOrder == 0)
            return (int)i;
    return -1;
}
} // anonymous namespace

/**
 * Spend unallocated talent points for a player bot along the verified PVE/Raid build table.
 *
 * Decision order:
 *   1. No free points / not a bot / below level 10 -> no-op.
 *   2. Talents already spent -> score every build of this class by overlap with learned
 *      talents, keystone hits, main-tree focus and reachable keystones under the current drift.
 *   3. No talents yet -> score builds by equipped gear (weapon/armor/stats/shield); if gear
 *      gives no clear signal, fall back to the class default PVE raid build.
 *   4. Spend points keystone-priority-first (keystones + their prereq chains before the rest),
 *      never learning anything outside the chosen build and never wiping existing points.
 */
void AutoAssignBotTalents(Player* bot)
{
    if (!bot || !bot->GetPlayerbotAI() || bot->getLevel() < 10)
        return;
    bot->UpdateFreeTalentPoints(false);
    if (bot->GetFreeTalentPoints() == 0)
        return;

    BotTalentLookup lookup;
    for (uint32 i = 0; i < sTalentStore.GetNumRows(); ++i)
    {
        TalentEntry const* t = sTalentStore.LookupEntry(i);
        if (t)
            lookup[t->ID] = t;
    }
    uint8 cls = bot->getClass();
    uint32 freePoints = bot->GetFreeTalentPoints();

    // Current talent distribution (only talents valid for this class)
    std::map<uint32, int> cur;
    int spentTab[3] = {0, 0, 0};
    int spentTotal = 0;
    for (BotTalentLookup::const_iterator it = lookup.begin(); it != lookup.end(); ++it)
    {
        TalentTabEntry const* tab = sTalentTabStore.LookupEntry(it->second->TalentTab);
        if (!tab || (tab->ClassMask & bot->getClassMask()) == 0)
            continue;
        int r = BotLearnedRank(bot, it->second);
        if (r <= 0)
            continue;
        cur[it->first] = r;
        spentTotal += r;
        int order = BotTabOrder(tab);
        if (order >= 0 && order <= 2)
            spentTab[order] += r;
    }

    // Build all plans for this class
    std::vector<BotTalentPlan> plans;
    int chosen = -1;
    float bestScore = -1e9f;
    const char* reason = "class-default";
    for (uint32 i = 0; i < s_botTalentBuildCount; ++i)
    {
        if (s_botTalentBuilds[i].cls != cls)
            continue;
        BotTalentPlan p;
        p.data = &s_botTalentBuilds[i];
        BotBuildPlan(lookup, p);
        int idx = (int)plans.size();
        plans.push_back(p);

        if (spentTotal > 0)
        {
            float score = -1000.0f;
            for (std::map<uint32, int>::const_iterator cit = cur.begin(); cit != cur.end(); ++cit)
            {
                std::map<uint32, int>::const_iterator fit = p.final.find(cit->first);
                if (fit != p.final.end())
                {
                    int inBuild = std::min(cit->second, fit->second);
                    int offBuild = cit->second - inBuild;
                    score += inBuild * 3.0f - offBuild * 1000.0f;
                    if (BotIsKeystone(cit->first))
                        score += inBuild * 6.0f;
                    std::map<uint32, int>::const_iterator sit = p.firstStep.find(cit->first);
                    if (sit != p.firstStep.end())
                        score += (61 - sit->second) / 200.0f;
                }
                else
                    score -= cit->second * 1000.0f;
            }
            int bestTab = 0;
            for (int t = 1; t < 3; ++t)
                if (spentTab[t] > spentTab[bestTab])
                    bestTab = t;
            if (bestTab == p.mainTab)
                score += 6.0f;
            // drift handling: prefer the build that still reaches the most keystones
            score += BotReachableKeystones(lookup, bot, p, cur, spentTab, freePoints) * 5.0f;
            score -= p.data->defaultOrder * 0.5f;
            if (chosen < 0 || score > bestScore)
            {
                bestScore = score;
                chosen = idx;
                reason = "talents";
            }
        }
    }

    if (spentTotal == 0)
    {
        BotTalentGearSignals gear = BotCollectGearSignals(bot);
        float bestGear = 0.0f;
        for (size_t i = 0; i < plans.size(); ++i)
        {
            float score = BotScoreGear(gear, plans[i].data->affinity);
            if (score > bestGear + 0.01f)
            {
                bestGear = score;
                chosen = (int)i;
                reason = "gear";
            }
        }
        if (chosen < 0 || bestGear < 8.0f)
        {
            chosen = BotDefaultBuildForClass(cls);
            reason = "class-default-raid";
        }
    }

    if (chosen < 0 || (size_t)chosen >= plans.size())
        return;
    BotTalentPlan const& plan = plans[chosen];

    int learned = 0;
    while (bot->GetFreeTalentPoints() > 0)
    {
        bool progressed = false;
        for (size_t i = 0; i < plan.priority.size(); ++i)
        {
            uint32 id = plan.priority[i];
            std::map<uint32, int>::const_iterator fit = plan.final.find(id);
            if (fit == plan.final.end() || cur[id] >= fit->second)
                continue;
            TalentEntry const* t = BotFindTalent(lookup, id);
            if (t && t->RequiredSpellID && !bot->HasSpell(t->RequiredSpellID))
                bot->learnSpell(t->RequiredSpellID, false);
            if (!BotCanLearnStep(lookup, bot, id, cur, spentTab))
                continue;
            uint32 rank = (uint32)cur[id];
            if (!t->SpellRank[rank])
                continue;
            uint32 before = bot->GetFreeTalentPoints();
            bot->LearnTalent(id, rank);
            if (bot->GetFreeTalentPoints() < before)
            {
                int order = BotTabOrder(sTalentTabStore.LookupEntry(t->TalentTab));
                ++cur[id];
                ++spentTab[order];
                ++learned;
                progressed = true;
                break;
            }
        }
        if (!progressed)
            break;
    }

    if (learned > 0)
        sLog.outString("[BotTalent] %s (L%u cls=%u) source=%s build=%s +%d pts free=%u",
            bot->GetName(), bot->getLevel(), (uint32)cls, reason, plan.data->key,
            learned, bot->GetFreeTalentPoints());
}
