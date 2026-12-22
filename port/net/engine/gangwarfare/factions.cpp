// Faction affiliation, configuration and diagnostics.
#include "generators.hpp"
#include "phones.hpp"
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

int net::engine::GangMenuIndex(const char* gangName)
{
    if (!gangName || !gGangPool_CA8)
    {
        return 0;
    }

    Gang* gang = gGangPool_CA8->FindGangByName(
        reinterpret_cast<const char_type*>(gangName));

    return gang && gang->mUsed ? GangIdx(gang) : 0;
}

int net::engine::GangCombatOwnerSlot(Ped* ped)
{
    if (!ped)
    {
        return -1;
    }

    Ped* owner = ped;

    if (!ped->is_player())
    {
        if (!ped->mPedGroup)
        {
            return -1;
        }

        owner = ped->mPedGroup->mPedLeader;

        if (!owner || owner->mPedGroup != ped->mPedGroup)
        {
            return -1;
        }
    }

    if (!owner->is_player() || !owner->mPlayer)
    {
        return -1;
    }

    const int slot = owner->mPlayer->get_idx();

    if (slot < 0 || slot >= MAX_PLAYERS ||
        !SlotInGame(slot) ||
        GetPlayer(slot)->mPlayerPed != owner)
    {
        return -1;
    }

    return slot;
}
bool net::engine::SetPlayerFaction(int slot, int remap, const char* gangName)
{
    Gang* gang = nullptr;

    if (gangName)
    {
        if (!gGangPool_CA8)
        {
            return false;
        }

        gang = gGangPool_CA8->FindGangByName(
            reinterpret_cast<const char_type*>(gangName));

        if (!gang || !gang->mUsed)
        {
            return false;
        }
    }
    if (slot < 0 || slot >= MAX_PLAYERS || !SlotInGame(slot))
    {
        return false;
    }

    Ped* ped = GetPlayer(slot)->mPlayerPed;

    if (ped->mGameObject && !ped->mCar && !ped->isDead() &&
        !GetPlayer(slot)->mWastedOrBusted &&
        remap >= 0 && remap <= 15 &&
        ped->mpGang == gang &&
        (u8)ped->mRemap == (u8)remap)
    {
        return true;
    }
    if (!SetPlayerRemap(slot, remap))
    {
        return false;
    }

    Player* p = GetPlayer(slot);
    p->mPlayerPed->mpGang = gang;

    printf("gang: player %d engine faction: %.4s\n",
           slot,
           gang ? reinterpret_cast<const char*>(gang->mName) : "none");

    return true;
}
bool net::engine::ConfigureGang(const char* gangName, int remap, int streetWeapon)
{
    if (!gangName || !gGangPool_CA8 || remap < 0 || remap > 14)
    {
        return false;
    }

    Gang* gang = gGangPool_CA8->FindGangByName(
        reinterpret_cast<const char_type*>(gangName));

    if (!gang || !gang->mUsed)
    {
        return false;
    }

    printf("gang: %.4s territorial remap %d -> %d\n",
           gangName, (int)gang->mRemap, remap);

    gang->SetRemap((char_type)remap);
    gang->SetAngryWeapon(streetWeapon);
    printf("gang info phone: %.4s pos=(%.2f, %.2f, %.2f)\n",
       gangName,
       gang->mInfoPhoneX.mValue / 16384.0,
       gang->mInfoPhoneY.mValue / 16384.0,
       gang->mInfoPhoneZ.mValue / 16384.0);

    printf("gang: %.4s street weapon set to %d\n",
       gangName, streetWeapon);
    printf("gang: %.4s weapons: basic=%u, angry=%u, hate=%u\n",
       gangName,
       (unsigned)gang->mBasicWeapon,
       (unsigned)gang->mAngryWeapon,
       (unsigned)gang->mHateWeapon);

    gangwarfare::ConfigureGangPhones(gangName);
    gangwarfare::ConfigureGangGenerators(gangName);
return true;
}
std::string net::engine::GangSurveyPosition(int slot)
{
    if (slot < 0 || slot >= MAX_PLAYERS || !SlotInGame(slot))
    {
        return "Position unavailable.";
    }

    Player* p = GetPlayer(slot);
    Ped* ped = p->mPlayerPed;

    if (ped->isDead() ||
        p->mWastedOrBusted ||
        ped->mCar ||
        InCarTransition(ped) ||
        !ped->mGameObject)
    {
        return "Stand on foot to survey a position.";
    }

    Fix16 x, y, z;
    p->get_pos(&x, &y, &z);

    char position[128];

    snprintf(position, sizeof(position),
             "Position: X=%.2f Y=%.2f Z=%.2f",
             x.ToFloat(), y.ToFloat(), z.ToFloat());

    return position;
}
void net::engine::LogGangRestartZones()
{
    if (!gMap_0x370)
    {
        return;
    }

    std::vector<gmp_map_zone*> restartZones;

    for (gmp_map_zone* zone = gMap_0x370->GetFirstZoneOfType(Restart_16);
         zone != nullptr;
         zone = gMap_0x370->GetNextZone())
    {
        restartZones.push_back(zone);
    }

    printf("gang: found %zu restart zones\n", restartZones.size());

    for (size_t i = 0; i < restartZones.size(); i++)
    {
        gmp_map_zone* zone = restartZones[i];

        const int x = zone->mX + zone->mW / 2;
        const int y = zone->mY + zone->mH / 2;

        gmp_map_zone* territory =
            gMap_0x370->GetZoneAtPosOfType(x, y, Gang_14);

        printf("gang: restart %zu at (%d,%d), size %dx%d, territory: %.*s\n",
               i,
               x,
               y,
               (int)zone->mW,
               (int)zone->mH,
               territory ? (int)territory->mNameLength : 7,
               territory
                   ? reinterpret_cast<const char*>(territory->mName)
                   : "neutral");
    }
}
