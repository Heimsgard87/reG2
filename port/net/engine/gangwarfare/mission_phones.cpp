#include "mission_phones.hpp"
#include "../internal.hpp"
#include "Source/Game.hpp"
#include "Source/Ped.hpp"
#include "Source/Player.hpp"
#include "Source/map_0x370.hpp"
#include "Object_5C.hpp"
#include "Source/ObjectPool.hpp"

#include <cstdio>

namespace net::engine::gangwarfare
{
namespace
{
constexpr int kPhoneBlockX = 234;
constexpr int kPhoneBlockY = 63;
constexpr int kPhoneBlockZ = 3;

constexpr float kPhoneX = kPhoneBlockX + 0.5f;
constexpr float kPhoneY = kPhoneBlockY + 0.5f;
constexpr float kPhoneZ = kPhoneBlockZ;

int gMissionPhoneGeneration = -1;
int gMissionPhoneId = -1;
}

void ConfigureMissionPhone()
{
    if (!GangWarfareEnabled() ||
        !gMap_0x370 || !gObject_5C ||
        gMissionPhoneGeneration == GameGeneration())
    {
        return;
    }

    gMissionPhoneGeneration = GameGeneration();
    gMissionPhoneId = -1;

    const Fix16 x = Fix16(kPhoneBlockX) + Fix16(1) / Fix16(2);
    const Fix16 y = Fix16(kPhoneBlockY) + Fix16(1) / Fix16(2);
    const Fix16 z = Fix16(kPhoneBlockZ);

    Object* phone = gObject_5C->NewPhysicsObjUnlessBlocked(
        objects::yellow_phone_179,
        x, y, z, Ang16(0));

    if (phone)
    {
        gMissionPhoneId = (int)phone->mId;
    }

    printf("gang mission phone: %s at (%.2f, %.2f, %.2f)\n",
           phone ? "created" : "failed",
           kPhoneX, kPhoneY, kPhoneZ);
}

bool MissionPhoneNearby(int slot)
{
    if (!GangWarfareEnabled() ||
        slot < 0 || slot >= MAX_PLAYERS ||
        !SlotInGame(slot) ||
        gMissionPhoneGeneration != GameGeneration() ||
        gMissionPhoneId < 0)
    {
        return false;
    }

    Player* player = GetPlayer(slot);
    Ped* ped = InGamePed(slot);

    if (!player || !ped || ped->isDead() ||
        player->mWastedOrBusted ||
        ped->mCar || InCarTransition(ped))
    {
        return false;
    }

    const float dx = ped->get_cam_x().ToFloat() - kPhoneX;
    const float dy = ped->get_cam_y().ToFloat() - kPhoneY;
    const float dz = ped->get_cam_z().ToFloat() - kPhoneZ;

    return dx * dx + dy * dy <= 0.65f * 0.65f &&
           dz >= -0.75f && dz <= 0.75f;
}
bool NearestPhoneNavigationTarget(
    int slot, int& x, int& y, int& z, bool& contracts)
{
    if (!GangWarfareEnabled() ||
        slot < 0 || slot >= MAX_PLAYERS ||
        !SlotInGame(slot))
    {
        return false;
    }

    Player* player = GetPlayer(slot);
    Ped* ped = InGamePed(slot);

    if (!player || !ped ||
        ped->isDead() || player->mWastedOrBusted)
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

    const bool hasServices =
        GangPhoneNavigationTarget(slot, x, y, z);

    contracts = !hasServices ||
        distanceSquared(kPhoneX, kPhoneY) <
        distanceSquared(x + 0.5f, y + 0.5f);

    if (contracts)
    {
        x = static_cast<int>(kPhoneX);
        y = static_cast<int>(kPhoneY);
        z = static_cast<int>(kPhoneZ);
    }

    return true;
}

} // namespace net::engine::gangwarfare