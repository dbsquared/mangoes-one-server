#include "botpch.h"
#include "../../playerbot.h"
#include "../actions/GenericActions.h"
#include "HunterActions.h"
#include "../CCCheck.h"

using namespace ai;

bool CastSerpentStingAction::isUseful()
{
    return IsAllowedDotTarget(ai, GetTarget()) &&
        AI_VALUE2(uint8, "health", "current target") > 50;
}

bool CastViperStingAction::isUseful()
{
    return AI_VALUE2(uint8, "mana", "self target") < 50 && AI_VALUE2(uint8, "mana", "current target") >= 30;
}

bool CastAspectOfTheCheetahAction::isUseful()
{
    return !ai->HasAnyAuraOf(GetTarget(), "aspect of the cheetah", "aspect of the pack", NULL);
}

Value<Unit*>* CastFreezingTrap::GetTargetValue()
{
    return context->GetValue<Unit*>("cc target", "freezing trap");
}

namespace
{
    /// First living tank in the bot's group, or NULL.
    Player* FindGroupTank(Player* bot, PlayerbotAI* ai)
    {
        Group* group = bot->GetGroup();
        if (!group)
        {
            return NULL;
        }

        Group::MemberSlotList const& slots = group->GetMemberSlots();
        for (Group::member_citerator itr = slots.begin(); itr != slots.end(); ++itr)
        {
            Player* member = sObjectMgr.GetPlayer(itr->guid);
            if (!member || member == bot || !member->IsAlive())
            {
                continue;
            }

            if (ai->IsTank(member))
            {
                return member;
            }
        }

        return NULL;
    }
}

bool HunterBreakAwayAction::isUseful()
{
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target || !target->IsAlive())
    {
        return false;
    }

    return AI_VALUE2(float, "distance", "current target") < sPlayerbotAIConfig.minShootDistance;
}

bool HunterBreakAwayAction::Execute(Event event)
{
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target || !target->IsAlive())
    {
        return false;
    }

    Player* tank = FindGroupTank(bot, ai);
    bool chasingMe = (target->getVictim() == bot);

    if (chasingMe)
    {
        // Running away here would kite the mob through the group, so shed
        // threat instead. Order: misdirection -> feign death -> go to tank.
        if (tank && bot->HasSpell(34477) && !bot->HasSpellCooldown(34477))
        {
            if (ai->CastSpell(34477, tank))
            {
                ai->TellMaster("Misdirecting to the tank.");
                return true;
            }
        }

        if (bot->HasSpell(5384) && !bot->HasSpellCooldown(5384))
        {
            if (ai->CastSpell(5384, bot))
            {
                ai->TellMaster("Feigning death to drop aggro.");
                return true;
            }
        }

        // No misdirection and no feign death yet: walk to the tank so it can
        // pick the mob up, and let the master know once.
        if (tank)
        {
            ai->TellMaster("No way to shed aggro - falling back to the tank.");
            return MoveNear(tank, sPlayerbotAIConfig.followDistance);
        }

        // No tank in the group: the pet is the only taunt available.
        Pet* pet = bot->GetPet();
        if (pet && pet->IsAlive() && pet->HasSpell(2649) && !pet->HasSpellCooldown(2649))
        {
            pet->CastSpell(target, 2649, false);
            return true;
        }

        // Nothing else: step back to the minimum distance rather than stand
        // in melee. The min-distance gate in CastSpellAction stops the shot
        // until it is far enough away.
    }

    // Either the tank holds the target, or there is nothing to shed: back off
    // along the target->bot line to just outside the minimum distance.
    float angle = target->GetAngle(bot);
    float keep = sPlayerbotAIConfig.minShootDistance + 3.0f;
    float x = target->GetPositionX() + cos(angle) * keep;
    float y = target->GetPositionY() + sin(angle) * keep;
    float z = bot->GetPositionZ();

    return MoveTo(bot->GetMapId(), x, y, z);
}

// Prefer the largest benefit <= needed; if all candidates exceed needed, take the smallest.
static bool IsBetterPetFood(uint32 benefit, uint32 needed, Item* current, uint32 currentBenefit)
{
    if (!current)
    {
        return true;
    }
    if (benefit <= needed)
    {
        return currentBenefit > needed || benefit > currentBenefit;
    }
    return currentBenefit > needed && benefit < currentBenefit;
}

// Return the bag food whose happiness benefit best matches the pet's gap:
// largest benefit <= needed, or the smallest benefit when all exceed needed.
static Item* FindBestFitPetFood(Player* bot, Pet* pet, uint32 needed, bool& hasAnyFood)
{
    Item* bestFood = NULL;
    uint32 bestBenefit = 0;
    for (uint8 slot = INVENTORY_SLOT_ITEM_START; slot < INVENTORY_SLOT_ITEM_END; ++slot)
    {
        Item* item = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
        if (!item)
        {
            continue;
        }
        ItemPrototype const* proto = item->GetProto();
        if (!proto || !proto->FoodType)
        {
            continue;
        }
        hasAnyFood = true;
        if (!pet->HaveInDiet(proto))
        {
            continue;
        }
        uint32 benefit = pet->GetCurrentFoodBenefitLevel(proto->ItemLevel);
        if (!benefit || !IsBetterPetFood(benefit, needed, bestFood, bestBenefit))
        {
            continue;
        }
        bestFood = item;
        bestBenefit = benefit;
    }
    for (uint8 bag = INVENTORY_SLOT_BAG_START; bag < INVENTORY_SLOT_BAG_END; ++bag)
    {
        Bag* pBag = (Bag*)bot->GetItemByPos(INVENTORY_SLOT_BAG_0, bag);
        if (!pBag)
        {
            continue;
        }
        for (uint8 slot = 0; slot < pBag->GetBagSize(); ++slot)
        {
            Item* item = bot->GetItemByPos(bag, slot);
            if (!item)
            {
                continue;
            }
            ItemPrototype const* proto = item->GetProto();
            if (!proto || !proto->FoodType)
            {
                continue;
            }
            hasAnyFood = true;
            if (!pet->HaveInDiet(proto))
            {
                continue;
            }
            uint32 benefit = pet->GetCurrentFoodBenefitLevel(proto->ItemLevel);
            if (!benefit || !IsBetterPetFood(benefit, needed, bestFood, bestBenefit))
            {
                continue;
            }
            bestFood = item;
            bestBenefit = benefit;
        }
    }
    return bestFood;
}

// Per-bot throttle (seconds) for "no suitable pet food" master reports.
static std::map<uint32, time_t> sNoPetFoodReportTime;
// Minimum seconds between successful Feed Pet casts (6991 is instant with no cooldown).
static std::map<uint32, time_t> sLastPetFeedTime;

bool FeedPetAction::Execute(Event event)
{
    Pet* pet = bot->GetPet();
    if (!pet || pet->getPetType() != HUNTER_PET || !pet->IsAlive() || pet->IsInCombat() ||
        pet->GetHappinessState() == HAPPY)
    {
        return false;
    }

    // Never start another Feed Pet cast while a previous one is still in flight.
    if (bot->IsNonMeleeSpellCasted(false) || bot->GetCurrentSpell(CURRENT_GENERIC_SPELL))
    {
        return false;
    }

    // Feed Pet Effect (1539) is a 20s SPELL_AURA_PERIODIC_ENERGIZE aura on the
    // pet (10 ticks every 2s, POWER_HAPPINESS). Feeding again while it is active
    // only refreshes the aura and wastes the food item, so wait for it to end.
    if (pet->HasAura(1539))
    {
        return false;
    }

    // 6991 has 0 cast time and 0 cooldown, so WaitForSpellCast alone only delays
    // by reactDelay (100ms). Enforce a real gap between feeds.
    uint32 botKey = bot->GetGUIDLow();
    if (time(NULL) - sLastPetFeedTime[botKey] < 3)
    {
        return false;
    }

    SpellEntry const* spellInfo = sSpellStore.LookupEntry(6991); // Feed Pet
    if (!spellInfo || !bot->HasSpell(6991) || bot->HasSpellCooldown(6991))
    {
        return false;
    }

    // Aim for the HAPPY threshold and match food benefit to the missing happiness.
    uint32 currentHappiness = pet->GetPower(POWER_HAPPINESS);
    uint32 happyThreshold = HAPPINESS_LEVEL_SIZE * 2;
    uint32 needed = currentHappiness < happyThreshold ? happyThreshold - currentHappiness : 1;

    bool hasAnyFood = false;
    Item* bestFood = FindBestFitPetFood(bot, pet, needed, hasAnyFood);
    if (!bestFood)
    {
        uint32 key = bot->GetGUIDLow();
        time_t now = time(NULL);
        if (now - sNoPetFoodReportTime[key] >= 60)
        {
            sNoPetFoodReportTime[key] = now;
            ostringstream out;
            if (hasAnyFood)
            {
                out << "I have pet food, but none suitable for " << pet->GetName()
                    << " (wrong diet or level too low). Please bring appropriate food.";
            }
            else
            {
                out << "I have no pet food for " << pet->GetName() << ". Please bring some.";
            }
            ai->TellMaster(out);
        }
        return false;
    }

    Spell* spell = new Spell(bot, spellInfo, false);
    spell->m_CastItem = bestFood;
    SpellCastTargets targets;
    targets.setItemTarget(bestFood);
    spell->prepare(&targets);
    ai->WaitForSpellCast(spell);
    sLastPetFeedTime[botKey] = time(NULL);
    ai->SetNextCheckDelay(3000);
    return true;
}
