// port/net (port/docs/netcode.md, "Maps and players"): where a network game's players start. The map's script gives
// as many peds as it has PLAYER_PEDs; the players past them get one at the restart zones, as Handle_PLAYER_PED and
// Player::InitPlayerPed make one, in a look of their own. A ped starting at a restart zone (those, a join, a respawn)
// takes the block of it its slot picks (core/spawn_spots.hpp), at the zone farthest from the other living players.
#include "internal.hpp"
#include "../core/spawn_spots.hpp"
#include "Source/Char_Pool.hpp"
#include "Source/Game.hpp"
#include "Source/Ped.hpp"
#include "Source/Player.hpp"
#include "Source/map_0x370.hpp"
#include "Source/ped_graphic_type.hpp"
#include "Source/sprite.hpp"
#include "port/src/net_hooks.hpp"
#include <stdio.h>
#include <string>
#include "Source/Gang.hpp"
#include <cstring>

namespace
{
const u8 kRestartZone = 0x10;
const int kMostZones = 40; // as many as Map_0x370::GetNextZoneOfTypeRoundRobin turns through
uint32_t sArenaBotSpawnSlots = 0;

// The map's restart zones in order, without moving the game's turn (its round robin is the script's and the respawns')
std::vector<gmp_map_zone*> RestartZones()
{
    std::vector<gmp_map_zone*> zones;
    if (!gMap_0x370 || !gMap_0x370->mpZoneData || !gMap_0x370->mpZones)
    {
        return zones;
    }
    for (u16 i = 0; i < gMap_0x370->mpZones->mNumZones && (int)zones.size() < kMostZones; i++)
    {
        gmp_map_zone* z = gMap_0x370->GetZone(i);
        if (z->mZoneType == kRestartZone)
        {
            zones.push_back(z);
        }
    }
    return zones;
}

struct MapGround : net::SpawnWorld
{
    bool Ground(int x, int y, int* z) const override
    {
        s32 found = 0;
        if (x < 0 || x > 255 || y < 0 || y > 255 || !gMap_0x370->FindHighestBlockForCoord(x, y, &found))
        {
            return false;
        }
        *z = found;
        return true;
    }
};

bool SlotBlock(const std::vector<gmp_map_zone*>& zones, int first, int slot, s32* x, s32* y, s32* z)
{
    std::vector<net::SpawnZone> rects;
    for (gmp_map_zone* zone : zones)
    {
        rects.push_back(net::SpawnZone {zone->mX, zone->mY, zone->mW, zone->mH});
    }
    int bx = 0, by = 0, bz = 0;
    if (!net::SpawnBlock(rects, first, slot, MapGround(), &bx, &by, &bz))
    {
        return false;
    }
    *x = bx;
    *y = by;
    *z = bz;
    return true;
}

int SlotOf(const Player* player, const Ped* ped)
{
    for (s32 i = 0; gGame_0x40 && i < gGame_0x40->mNumPlayers; i++)
    {
        const Player* p = gGame_0x40->mPlayers[i];
        if (p && (p == player || (ped && p->mPlayerPed == ped)))
        {
            return i;
        }
    }
    return -1;
}

// Where the other living players are, but <slot>: a wasted one's ped waits at its restart zone already
std::vector<net::SpawnPlace> OtherPlayers(int slot)
{
    std::vector<net::SpawnPlace> others;
    for (s32 i = 0; gGame_0x40 && i < gGame_0x40->mNumPlayers; i++)
    {
        const Player* p = gGame_0x40->mPlayers[i];
        float px = 0, py = 0;
        if (i != slot && p && p->mInUse && p->mPlayerPed && (!p->mPlayerPed->isDead() || p->mWastedOrBusted) &&
            net::engine::PlayerPosition(i, &px, &py))
        {
            others.push_back(net::SpawnPlace {px, py});
        }
    }
    return others;
}

// Keep the usual slot block unless someone is nearby. Search only the
// same restart rectangle and level, preferring space around the nearest player.
bool ArenaGangBlock(const net::SpawnZone& zone, int slot, int* x, int* y, int* z)
{
    MapGround ground;
    if (!net::SpawnBlock({zone}, 0, slot, ground, x, y, z))
    {
        return false;
    }
    const auto others = OtherPlayers(slot);
    auto clearance = [&](int bx, int by) {
        float best = 16.0f; // four blocks is enough
        for (const auto& other : others)
        {
            const float dx = bx + 0.5f - other.x;
            const float dy = by + 0.5f - other.y;
            const float distance = dx * dx + dy * dy;
            if (distance < best)
                best = distance;
        }
        return best;
    };
    float best = clearance(*x, *y);
    for (int by = zone.y; best < 16.0f && by < zone.y + zone.h; ++by)
    {
        for (int bx = zone.x; bx < zone.x + zone.w; ++bx)
        {
            const float score = clearance(bx, by);
            int level = 0;
            if (score > best && ground.Ground(bx, by, &level) && level == *z)
            {
                best = score;
                *x = bx;
                *y = by;
            }
        }
    }
    return true;
}

// Ped::SpawnCharInZone: the player's block of the restart zone farthest from the other players (net::SafeZone, from
// <zone> in turn), and of the next ones
bool StartBlock(Ped* ped, gmp_map_zone* zone, s32* x, s32* y, s32* z)
{
    const int slot = SlotOf(NULL, ped);

    // Gang Warfare: respect the selected faction restart zone.
    if (net::engine::GangWarfareEnabled() && slot >= 0 && ped && ped->mpGang && zone)
    {
        const bool arena = slot < 32 && (sArenaBotSpawnSlots & (1u << slot));
        // Relocate the Downtown Loonies restart area.
        if (std::memcmp(ped->mpGang->mName, "loon", 4) == 0 && zone->ContainsPoint(40, 44))
        {
            // Alternative restart area for arena bots only.
            if (arena)
            {
                int bx = 0, by = 0, bz = 0;

                if (ArenaGangBlock({47, 26, 3, 3}, slot, &bx, &by, &bz) &&
                    bz == 1)
                {
                    *x = bx;
                    *y = by;
                    *z = bz;

                    printf("gang: arena bot %d Loonies restart at (%d,%d,%d)\n",
                           slot, bx, by, bz + 1);

                    return true;
                }
            }
            int bx = 0, by = 0, bz = 0;
            int groundZ = 0;

            if (MapGround().Ground(65, 18, &groundZ) && groundZ == 1 &&
                net::SpawnBlock({net::SpawnZone {64, 17, 3, 3}}, 0, slot, MapGround(), &bx, &by, &bz) && bz == 1)
            {
                *x = bx;
                *y = by;
                *z = bz;
                return true;
            }
        }
        else if (arena)
        {
            int bx = 0, by = 0, bz = 0;
            if (ArenaGangBlock({zone->mX, zone->mY, zone->mW, zone->mH}, slot, &bx, &by, &bz))
            {
                *x = bx;
                *y = by;
                *z = bz;
                printf("gang: arena bot %d %.4s restart at (%d,%d,%d)\n",
                       slot, (const char*)ped->mpGang->mName, bx, by, bz + 1);
                return true;
            }
        }
        if (SlotBlock({zone}, 0, slot, x, y, z))
        {
            return true;
        }
    }

    const std::vector<gmp_map_zone*> zones = RestartZones();
    for (size_t i = 0; slot >= 0 && i < zones.size(); i++)
    {
        if (zones[i] == zone)
        {
            std::vector<net::SpawnZone> rects;
            for (gmp_map_zone* r : zones)
            {
                rects.push_back(net::SpawnZone {r->mX, r->mY, r->mW, r->mH});
            }
            return SlotBlock(zones, net::SafeZone(rects, (int)i, OtherPlayers(slot)), slot, x, y, z);
        }
    }
    return false; // not a player's, or not a restart zone: the game's own spot
}

// Game::BootGame, after the script's PLAYER_PEDs: the k-th player without a ped at the k-th restart zone
void ExtraPlayerPeds()
{
    const std::vector<gmp_map_zone*> zones = RestartZones();
    uint32_t looks = 0;
    for (s32 i = 0; i < gGame_0x40->mNumPlayers; i++)
    {
        Player* p = gGame_0x40->mPlayers[i];
        if (p && p->mPlayerPed)
        {
            looks |= 1u << ((u8)p->mPlayerPed->mRemap & 31);
        }
    }
    int k = 0;
    while (Player* p = gGame_0x40->GetFirstPlayerWithoutPed())
    {
        s32 x = 0, y = 0, z = 0;
        Ped* ped = NULL;
        const u8 look = net::FreeLook(&looks);
        if (!zones.empty())
        {
            gmp_map_zone* zone = zones[k % zones.size()];
            if (!SlotBlock(zones, k % (int)zones.size(), SlotOf(p, NULL), &x, &y, &z))
            {
                x = zone->mX + (zone->mW >> 1); // no ground: the zone's centre, where the game would start it
                y = zone->mY + (zone->mH >> 1);
            }
            const Fix16 fx = Fix16(x) + net::engine::Raw(1 << 13), fy = Fix16(y) + net::engine::Raw(1 << 13); // the block's centre
            ped = gPedManager->SpawnPedAt(fx, fy, gMap_0x370->FindGroundZForCoord(fx, fy), look, Ang16((s16)0, (u8)0));
        }
        if (!ped)
        {
            printf("net: player %d has no ped on this map (no restart zone, or the peds are all taken)\n", (int)p->mPlayerIdx);
            p->Disconnect(); // out of the game, as a slot nobody takes
            continue;
        }
        ped->SetPedType(ped_type::player_2);
        ped->set_health(100);
        p->InitPlayerPed(ped);
        ped->mGraphicType = ped_graphic_type::character_1;
        ped->GetSprite()->ResolveCollisionWithCarPedOrObject();
        k++;
    }
    if (k)
    {
        std::string starts;
        for (s32 i = 0; i < gGame_0x40->mNumPlayers; i++)
        {
            const Ped* ped = gGame_0x40->mPlayers[i]->mPlayerPed;
            char one[48];
            snprintf(one,
                     sizeof(one),
                     " %d:%.1f,%.1f/%d",
                     (int)i,
                     ped ? ped->get_cam_x().ToFloat() : -1.0f,
                     ped ? ped->get_cam_y().ToFloat() : -1.0f,
                     ped ? (int)(u8)ped->mRemap : -1);
            starts += one;
        }
        printf("net: %d players past the script's start at its restart zones; player:x,y/look%s\n", k, starts.c_str());
    }
}
} // namespace

void net::engine::ZoneTurnBack()
{
    const int n = (int)RestartZones().size();
    if (n)
    {
        ZoneTurn() = (s16)(ZoneTurn() > 0 ? ZoneTurn() - 1 : n - 1);
    }
}

void net::engine::InstallStarts(bool on)
{
    gPortExtraPlayerPeds = on ? ExtraPlayerPeds : NULL;
    gPortSpawnBlock = on ? StartBlock : NULL;
}

void net::engine::SetArenaBotSpawnSlot(int slot, bool enabled)
{
    if (slot < 0 || slot >= 32)
    {
        return;
    }

    if (enabled)
    {
        sArenaBotSpawnSlots |= 1u << slot;
    }
    else
    {
        sArenaBotSpawnSlots &= ~(1u << slot);
    }
}