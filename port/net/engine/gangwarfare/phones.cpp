// Faction phone stations and service dispatch.
#include "phones.hpp"
#include "recruitment.hpp"
#include "generators.hpp"
#include "vehicles.hpp"
#include "../internal.hpp"
#include "port/src/net_hooks.hpp"
#include "Source/Char_Pool.hpp"
#include "Source/Game.hpp"
#include "Source/GameSession.hpp"
#include "Source/Ped.hpp"
#include "Source/PedGroup.hpp"
#include "Source/Player.hpp"
#include "Source/TagGame.hpp"
#include "Source/Weapon.hpp"
#include "Source/sprite.hpp"
#include "Source/Car.hpp"
#include "Source/map_0x370.hpp"
#include "Source/ped_graphic_type.hpp"
#include <string.h>
#include "Gang.hpp"
#include "Object_5C.hpp"
#include "Source/SpriteGrid.hpp"
#include "Source/Fix16_Rect.hpp"
#include <unordered_map>
#include "Source/ObjectPool.hpp"
#include "Source/PathFinder.hpp"
#include "Source/gtx_0x106C.hpp"
#include "Source/ped_class.hpp"

namespace
{
using net::engine::gangwarfare::GangRecruitmentPhone;
GangRecruitmentPhone gGangPhones[] =
{
    {"zaib", "Zaibatsu", 221, 71,  3, 220, 70,  3,   0, -1},
    {"yaku", "Yakuza",    50, 176, 2,  51, 176, 2, 180, -1},
    {"loon", "Loonies",   42, 47,  2,  41, 47,  2,   0, -1}
};

int gGangPhoneGeneration = -1;
struct GangPhoneTouch
{
    int pedId = 0;
    int phoneId = -1;
};

GangPhoneTouch gGangPhoneTouched[MAX_PLAYERS] = {};
GangPhoneTouch gGangPhonePrevious[MAX_PLAYERS] = {};

} // namespace

const net::engine::gangwarfare::GangRecruitmentPhone*
net::engine::gangwarfare::FindGangPhone(int phoneId)
{
    if (phoneId < 0 ||
        gGangPhoneGeneration != net::engine::GameGeneration())
    {
        return nullptr;
    }

    for (const GangRecruitmentPhone& station : gGangPhones)
    {
        if (station.objectId == phoneId)
        {
            return &station;
        }
    }

    return nullptr;
}


void net::engine::gangwarfare::ConfigureGangPhones(const char* gangName)
{
    // Initialize recruitment phones for this map.
    if (gGangPhoneGeneration != GameGeneration())
    {
        gGangPhoneGeneration = GameGeneration();

        for (GangRecruitmentPhone& station : gGangPhones)
        {
            station.objectId = -1;
        }

                for (int i = 0; i < MAX_PLAYERS; ++i)
        {
            gGangPhoneTouched[i] = {};
            gGangPhonePrevious[i] = {};
        }
        ResetGangRecruitmentRosters();
    }

    if (GangWarfareEnabled() && gMap_0x370 && gObject_5C)
    {
        for (GangRecruitmentPhone& station : gGangPhones)
        {
            if (memcmp(gangName, station.gangName, 4) != 0 ||
                station.objectId >= 0)
            {
                continue;
            }

            Fix16 x = Fix16(station.x) + Fix16(1) / Fix16(2);
            Fix16 y = Fix16(station.y) + Fix16(1) / Fix16(2);

            Fix16 z = station.z < 0
                ? gMap_0x370->FindGroundZForCoord(x, y)
                : Fix16(station.z);

            Object* phone = gObject_5C->NewPhysicsObjUnlessBlocked(
                objects::blue_phone_164,
                x, y, z,
                Ang16(station.rotationDegrees * 4));

            station.objectId = phone ? (int)phone->mId : -1;

            printf("gang phone: %s %s at (%.2f, %.2f, %.2f)\n",
                   station.displayName,
                   phone ? "created" : "failed",
                   x.mValue / 16384.0,
                   y.mValue / 16384.0,
                   z.mValue / 16384.0);
        }
    }
}

void net::engine::ReportGangPhoneTouch(
    int slot, int pedId, int phoneId)
{
    if (!GangWarfareEnabled() ||
        slot < 0 || slot >= MAX_PLAYERS ||
        pedId <= 0 ||
        !gangwarfare::FindGangPhone(phoneId))
    {
        return;
    }

    gGangPhoneTouched[slot] = {pedId, phoneId};
}

int net::engine::ConsumeGangPhoneTouch(int slot)
{
    if (slot < 0 || slot >= MAX_PLAYERS ||
        gGangPhoneGeneration != GameGeneration())
    {
        return -1;
    }

    const GangPhoneTouch touch = gGangPhoneTouched[slot];
    const GangPhoneTouch previous = gGangPhonePrevious[slot];

    gGangPhoneTouched[slot] = {};
    gGangPhonePrevious[slot] = touch;

    if (!touch.pedId ||
        (touch.pedId == previous.pedId &&
         touch.phoneId == previous.phoneId) ||
        !SlotInGame(slot) ||
        GetPlayer(slot)->mPlayerPed->get_id() != touch.pedId)
    {
        return -1;
    }

    return touch.phoneId;
}

std::string net::engine::UseGangPhone(
    int slot, GangPhoneAction action,
    bool* available)
{
    if (available)
    {
        *available = false;
    }
    if (!GangWarfareEnabled() ||
        slot < 0 || slot >= MAX_PLAYERS ||
        !SlotInGame(slot) ||
        gGangPhoneGeneration != GameGeneration())
    {
        return "Phone service unavailable.";
    }

    Player* player = GetPlayer(slot);
    Ped* ped = player ? player->mPlayerPed : nullptr;

    if (!ped ||
        ped->isDead() ||
        player->mWastedOrBusted ||
        InCarTransition(ped) ||
        ped->mCar ||
        !ped->mGameObject)
    {
        return "You must be alive and on foot.";
    }

    const GangRecruitmentPhone* station = nullptr;

    for (const GangRecruitmentPhone& phone : gGangPhones)
    {
        if (phone.objectId < 0 || phone.spawnZ < 0)
        {
            continue;
        }

        const float dx = ped->get_cam_x().ToFloat()
                         - (phone.x + 0.5f);

        const float dy = ped->get_cam_y().ToFloat()
                         - (phone.y + 0.5f);

        const float dz = ped->get_cam_z().ToFloat()
                         - phone.z;

        if (dx * dx + dy * dy <= 2.25f &&
            dz >= -0.75f && dz <= 0.75f)
        {
            station = &phone;
            break;
        }
    }

    if (!station)
    {
        return "Stand beside a gang phone.";
    }

    if (!ped->mpGang ||
        memcmp(ped->mpGang->mName, station->gangName, 4) != 0)
    {
        return "Wrong neighbourhood, pal.";
    }

    if (gangwarfare::GangGeneratorsRemaining(station->gangName) <= 0)
    {
        return "Phone service offline.";
    }

    if (available)
    {
        *available = true;
    }
    if (action == GangPhoneAction::Recruit)
    {
        return RecruitPlayerGangFromPhone(
            slot, station->objectId);
    }
    if (action == GangPhoneAction::DispatchVan ||
    action == GangPhoneAction::DispatchPatrolCar)
{
    const bool patrolCar =
        action == GangPhoneAction::DispatchPatrolCar;

    const int fullCost =
        patrolCar
            ? kGangPhonePatrolCost
            : kGangPhoneVanCost;

    const int expectedCrew =
        patrolCar ? 2 : 1 + gangwarfare::kGangTestMaxPassengers;

    if (player->GetScore() < fullCost)
    {
        return "You need $" +
               std::to_string(fullCost) +
               " to dispatch this vehicle.";
    }

    int crewCount = 0;

    const GangVehicleKind kind =
        patrolCar
            ? GangVehicleKind::PatrolCar
            : GangVehicleKind::Van;

    const std::string result =
        SpawnGangTestCar(slot, &crewCount, kind);

    if (crewCount <= 0)
    {
        return result;
    }

    const int cost =
        fullCost * crewCount / expectedCrew;

    player->mScores.SetMoney(
        player->GetScore() - cost);

    printf("gang phone: %s slot %d dispatched %s, "
           "crew %d, paid $%d\n",
           station->displayName,
           slot,
           patrolCar ? "patrol car" : "van",
           crewCount,
           cost);

    return result + ". Paid $" +
           std::to_string(cost);
}

    return std::string(station->displayName) +
           " services: /phone recruit ($" +
           std::to_string(gangwarfare::kGangPhoneRecruitCost) +
           " each, up to 2).";
}
bool net::engine::GangPhoneNavigationTarget(
    int slot, int& x, int& y, int& z)
{
    if (!GangWarfareEnabled() ||
        slot < 0 || slot >= MAX_PLAYERS ||
        !SlotInGame(slot))
    {
        return false;
    }

    Player* p = GetPlayer(slot);
    Ped* ped = p->mPlayerPed;

    if (ped->isDead() ||
        p->mWastedOrBusted ||
        !ped->mpGang ||
        !ped->mpGang->mUsed)
    {
        return false;
    }

    for (const GangRecruitmentPhone& station : gGangPhones)
    {
        if (memcmp(ped->mpGang->mName, station.gangName, 4) == 0)
        {
            x = station.x;
            y = station.y;
            z = station.z;
            return true;
        }
    }

    return false;
}
