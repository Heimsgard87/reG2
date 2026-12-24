#include "mission_phones.hpp"
#include "../internal.hpp"
#include "Source/Game.hpp"
#include "Source/Gang.hpp"
#include "Source/Ped.hpp"
#include "Source/Player.hpp"
#include "Source/map_0x370.hpp"
#include "Object_5C.hpp"
#include "Source/ObjectPool.hpp"

#include <cstdio>
#include <cstring>

namespace net::engine::gangwarfare
{
namespace
{

struct MissionPhone
{
    const char* faction;
    int x;
    int y;
    int z;
    int objectId = -1;
};

MissionPhone gMissionPhones[] = {{"zaib", 234, 63, 3}, {"yaku", 47, 158, 2}, {"loon", 48, 23, 2}};

int gMissionPhoneGeneration = -1;

const MissionPhone* FindMissionPhone(const Ped* ped)
{
    if (!ped || !ped->mpGang || !ped->mpGang->mUsed)
    {
        return nullptr;
    }

    for (const MissionPhone& phone : gMissionPhones)
    {
        if (std::memcmp(ped->mpGang->mName, phone.faction, 4) == 0)
        {
            return &phone;
        }
    }

    return nullptr;
}

} // namespace

void ConfigureMissionPhone()
{
    if (!GangWarfareEnabled() || !gMap_0x370 || !gObject_5C || gMissionPhoneGeneration == GameGeneration())
    {
        return;
    }

    gMissionPhoneGeneration = GameGeneration();

    for (MissionPhone& station : gMissionPhones)
    {
        station.objectId = -1;

        const Fix16 x = Fix16(station.x) + Fix16(1) / Fix16(2);
        const Fix16 y = Fix16(station.y) + Fix16(1) / Fix16(2);
        const Fix16 z = Fix16(station.z);

        Object* phone = gObject_5C->NewPhysicsObjUnlessBlocked(objects::yellow_phone_179, x, y, z, Ang16(0));

        if (phone)
        {
            station.objectId = (int)phone->mId;
        }

        printf("gang mission phone: %s %s at (%.2f, %.2f, %.2f)\n",
               phone ? "created" : "failed",
               station.faction,
               station.x + 0.5f,
               station.y + 0.5f,
               (float)station.z);
    }
}

bool MissionPhoneNearby(int slot)
{
    if (!GangWarfareEnabled() || slot < 0 || slot >= MAX_PLAYERS || !SlotInGame(slot))
    {
        return false;
    }

    Player* player = GetPlayer(slot);
    Ped* ped = InGamePed(slot);

    if (!player || !ped || ped->isDead() || player->mWastedOrBusted || ped->mCar || InCarTransition(ped))
    {
        return false;
    }

    const MissionPhone* phone = FindMissionPhone(ped);

    if (!phone ||
    phone->objectId < 0 ||
    gMissionPhoneGeneration != GameGeneration())
    {
    return false;
    }

    const float dx = ped->get_cam_x().ToFloat() - (phone->x + 0.5f);
    const float dy = ped->get_cam_y().ToFloat() - (phone->y + 0.5f);
    const float dz = ped->get_cam_z().ToFloat() - phone->z;

    return dx * dx + dy * dy <= 0.65f * 0.65f && dz >= -0.75f && dz <= 0.75f;
}

bool NearestPhoneNavigationTarget(int slot, int& x, int& y, int& z, bool& contracts)
{
    if (!GangWarfareEnabled() || slot < 0 || slot >= MAX_PLAYERS || !SlotInGame(slot))
    {
        return false;
    }

    Player* player = GetPlayer(slot);
    Ped* ped = InGamePed(slot);

    if (!player || !ped || ped->isDead() || player->mWastedOrBusted)
    {
        return false;
    }

    Fix16 px, py, pz;
    player->get_pos(&px, &py, &pz);

    const auto distanceSquared = [&](float tx, float ty)
    {
        const float dx = px.ToFloat() - tx;
        const float dy = py.ToFloat() - ty;
        return dx * dx + dy * dy;
    };

    const bool hasServices = GangPhoneNavigationTarget(slot, x, y, z);

    const MissionPhone* phone = FindMissionPhone(ped);

    contracts = phone && (!hasServices || distanceSquared(phone->x + 0.5f, phone->y + 0.5f) < distanceSquared(x + 0.5f, y + 0.5f));

    if (contracts)
    {
        x = phone->x;
        y = phone->y;
        z = phone->z;
    }

    return contracts || hasServices;
}

} // namespace net::engine::gangwarfare