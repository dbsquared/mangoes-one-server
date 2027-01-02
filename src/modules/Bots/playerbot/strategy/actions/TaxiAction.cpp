#include "botpch.h"
#include "../../playerbot.h"
#include "TaxiAction.h"
#include "../values/LastMovementValue.h"

using namespace ai;

namespace
{
    // Resolve a flight master by guid without the interaction distance check:
    // the master is the one talking to the NPC while the bot only follows him.
    Creature* FindFlightMasterByGuid(Player* bot, ObjectGuid guid)
    {
        if (!guid || !bot->IsInWorld() || !bot->GetMap())
        {
            return NULL;
        }

        Creature* npc = bot->GetMap()->GetAnyTypeCreature(guid);
        if (!npc || !npc->HasFlag(UNIT_NPC_FLAGS, UNIT_NPC_FLAG_FLIGHTMASTER))
        {
            return NULL;
        }

        return npc;
    }

    uint32 GetTaxiNodeForNpc(Player* bot, Creature* npc)
    {
        return sObjectMgr.GetNearestTaxiNode(npc->Where().X(), npc->Where().Y(), npc->Where().Z(), npc->GetMapId(), bot->GetTeam());
    }

    void ReportNewTaxiNode(PlayerbotAI* ai, uint32 node)
    {
        TaxiNodesEntry const* entry = sTaxiNodesStore.LookupEntry(node);
        char const* name = entry ? entry->Name_lang[sWorld.GetDefaultDbcLocale()] : NULL;

        ostringstream out;
        if (name && *name)
        {
            out << "I discovered flight point " << name << " (" << node << ")";
        }
        else
        {
            out << "I discovered flight point " << node;
        }
        ai->TellMaster(out);
    }

    // Learn the flight point served by npc and whisper the master only when it
    // is genuinely new, so repeated clicks on the same flight master stay quiet.
    bool LearnTaxiNodeFromNpc(PlayerbotAI* ai, Creature* npc)
    {
        Player* bot = ai->GetBot();
        uint32 node = GetTaxiNodeForNpc(bot, npc);
        bool wasKnown = node && bot->m_taxi.IsTaximaskNodeKnown(node);

        bot->GetSession()->SendLearnNewTaxiNode(npc);

        if (node && !wasKnown && bot->m_taxi.IsTaximaskNodeKnown(node))
        {
            ReportNewTaxiNode(ai, node);
        }

        return true;
    }

    bool LearnTaxiNodeByGuid(PlayerbotAI* ai, ObjectGuid guid)
    {
        Creature* npc = FindFlightMasterByGuid(ai->GetBot(), guid);
        if (!npc)
        {
            return false;
        }

        return LearnTaxiNodeFromNpc(ai, npc);
    }
}

bool TaxiAction::Execute(Event event)
{
    WorldPacket& p = event.getPacket();

    // TBC clients open a flight master with CMSG_GOSSIP_HELLO; the server
    // learns the flight point while preparing the master's gossip menu
    // (GOSSIP_OPTION_TAXIVENDOR -> SendLearnNewTaxiNode). Mirror that for the
    // bot, resolving the clicked flight master by guid so the following bots
    // do not need to be within interaction distance.
    if (!p.empty() && (p.GetOpcode() == CMSG_GOSSIP_HELLO || p.GetOpcode() == CMSG_QUESTGIVER_HELLO))
    {
        ObjectGuid guid;
        p.rpos(0);
        p >> guid;

        return LearnTaxiNodeByGuid(ai, guid);
    }

    // Opening a flight master's menu is the real "learn flight point" moment:
    // the client sends CMSG_TAXIQUERYAVAILABLENODES and the server calls
    // SendLearnNewTaxiNode() in HandleTaxiQueryAvailableNodes(). Mirror it so
    // the bot unlocks the same node as the master.
    if (!p.empty() && p.GetOpcode() == CMSG_TAXIQUERYAVAILABLENODES)
    {
        ObjectGuid guid;
        p.rpos(0);
        p >> guid;

        if (!LearnTaxiNodeByGuid(ai, guid))
        {
            list<ObjectGuid> units = *context->GetValue<list<ObjectGuid> >("nearest npcs");
            for (list<ObjectGuid>::iterator i = units.begin(); i != units.end(); ++i)
            {
                if (LearnTaxiNodeByGuid(ai, *i))
                {
                    break;
                }
            }
        }

        return true;
    }

    ai->RemoveShapeshift();

    LastMovement& movement = context->GetValue<LastMovement&>("last taxi")->Get();

    // The taxi activation packet also carries the source flight master guid.
    if (!p.empty() && (p.GetOpcode() == CMSG_ACTIVATETAXI || p.GetOpcode() == CMSG_ACTIVATETAXIEXPRESS))
    {
        ObjectGuid guid;
        p.rpos(0);
        p >> guid;
        LearnTaxiNodeByGuid(ai, guid);
    }

    if (!p.empty() && p.GetOpcode() == CMSG_MOVE_SPLINE_DONE)
    {
        WorldPacket p1(p);
        p1.rpos(0);
        bot->GetSession()->HandleMoveSplineDoneOpcode(p1);

        // Landing at the destination unlocks that flight point too.
        uint32 node = sObjectMgr.GetNearestTaxiNode(bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), bot->GetMapId(), bot->GetTeam());
        if (node && !bot->m_taxi.IsTaximaskNodeKnown(node))
        {
            bot->m_taxi.SetTaximaskNode(node);
            ReportNewTaxiNode(ai, node);
        }

        movement.taxiNodes.clear();
        movement.Set(NULL);
        return true;
    }

    list<ObjectGuid> units = *context->GetValue<list<ObjectGuid> >("nearest npcs");
    for (list<ObjectGuid>::iterator i = units.begin(); i != units.end(); i++)
    {
        Creature *npc = bot->GetNPCIfCanInteractWith(*i, UNIT_NPC_FLAG_FLIGHTMASTER);
        if (!npc)
        {
            continue;
        }

        // Learning a flight point happens on the flight master interaction
        // (CMSG_TAXIQUERYAVAILABLENODES / GOSSIP_OPTION_TAXIVENDOR), which a
        // bot never sends. Mirror it here so the bot actually unlocks the
        // node instead of only hitching a ride on the master's taxi path.
        LearnTaxiNodeFromNpc(ai, npc);

        if (movement.taxiNodes.empty())
        {
            ostringstream out;
            out << "I will order the taxi from " << npc->GetName() << ". Please start flying, then instruct me again";
            ai->TellMaster(out);
            return true;
        }

        if (!bot->ActivateTaxiPathTo(movement.taxiNodes, npc))
        {
            ai->TellMaster("I can't fly with you");
            return false;
        }

        return true;
    }

    ai->TellMaster("Cannot find any flightmaster to talk");
    return false;
}
