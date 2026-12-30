// port/net (port/docs/netcode.md, "The server"): a server's ambient traffic and peds for every player, not the first: the game's
// limits times the players (up to 3 players' worth), and every player's view, the same on both ends.
#include "internal.hpp"
#include "dev/dev.hpp"
#include "port/src/rand/owner.hpp"
#include "port/src/net_hooks.hpp"
#include "port/src/rand/state.hpp"
#include "Source/Camera.hpp"
#include "Source/Car.hpp"
#include "Source/Char_Pool.hpp"
#include "Source/Game.hpp"
#include "Source/GameSession.hpp"
#include "Source/Object_3C.hpp"
#include "Source/Ped.hpp"
#include "Source/Player.hpp"
#include "Source/TrafficLights.hpp"
#include "Source/Weapon.hpp"
#include "Source/char.hpp"
#include "Source/network_data.hpp"
#include "Source/rng.hpp"
#include "Source/sprite.hpp"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <string>

EXTERN_GLOBAL(u8, gNumDummyChars);

namespace
{
int gSpawnLead[MAX_PLAYERS];

// Give the last few free slots to sparse streets. At the default six-player
// limit of 48, the last 12, 6 and 3 slots favour areas below 8, 4 and 2 cars.
// Count cars around the current position, so nearby players share the supply
// and a driver leaving a busy street can immediately qualify again.
bool AllowCivilianTraffic(Player* player)
{
    const int limit = PortTrafficLimit();
    const int remaining = limit - gCarManager_6C->mRecycledCars - gCarManager_6C->mProtoRecycledCars;
    if (gPortSpawnPlayers < 2 || remaining > limit / 4 || !player)
    {
        return true;
    }

    float x, y;
    if (!net::engine::PlayerPosition(player->get_idx(), &x, &y))
    {
        return true;
    }
    const int target = remaining <= limit / 16 ? 2 : remaining <= limit / 8 ? 4 : 8;
    int nearby = 0;
    for (Car* car = gCar_BC_Pool->mPool.mpPrev; car; car = car->mpNext)
    {
        if ((car->GetCarKind() != car_kind::recycled_1 && car->GetCarKind() != car_kind::proto_recycled_2) ||
            !car->mCarSprite || !net::engine::IsSpareDriver(car->mDriver) || net::engine::IsWrecked(car) ||
            car->IsDespawning() || car->IsMarkedForDespawn())
        {
            continue;
        }
        const float dx = car->mCarSprite->mXy.x.ToFloat() - x;
        const float dy = car->mCarSprite->mXy.y.ToFloat() - y;
        if (dx * dx + dy * dy <= 16 * 16 && ++nearby >= target)
        {
            return false;
        }
    }
    return true;
}

// The network view (16:9 at the server's zoom step, ReadScreenSettings, PortCameraZoom) of a camera of another size: a
// client's own (its window), the others' (640x480). Only the bounds: a client's own still draws at its window's size
void NetworkBounds(Camera* c)
{
    if (c->mScreenPxWidth == 1920 && c->mScreenPxHeight == 1080)
    {
        return;
    }
    Camera view = *c;
    view.SetScreenSize(1920, 1080);
    view.UpdateBoundaries();
    c->mViewBounds = view.mViewBounds;
    c->mPaddedViewBounds = view.mPaddedViewBounds;
}

// What the game counts as on screen (a ped's AI, a car's route, spawning) is every player's view on both ends: its
// cameras at the network view, their bounds out to where its client already shows it, grown ahead as the camera moves
// (its last tick's step) by that client's lead, which the snapshots carry. So the traffic and peds spawn and go out of
// sight of what that player sees, not of where the server has it (Car.cpp, TrafficSpawner::MakeTrafficForCurrCamera;
// Char_Pool.cpp; Car::ManageDespawning)
void NetworkViews()
{
    for (int i = 0; i < MAX_PLAYERS; i++)
    {
        Player* p = net::engine::GetPlayer(i);
        if (!p)
        {
            continue;
        }
        if (!gPortNetFrameLoop)
        {
            // A server or a replay, whose view nobody sees: all its cameras at that view (PlayerViewRadius reads their size)
            Camera* views[3] = {&p->mGameCamera, &p->mAuxGameCamera, &p->mViewCamera};
            for (Camera* c : views)
            {
                if (c->mScreenPxWidth != 1920 || c->mScreenPxHeight != 1080)
                {
                    c->SetScreenSize(1920, 1080);
                }
            }
        }
        if (!p->mInUse)
        {
            continue;
        }
        Camera* cams[2] = {&p->mGameCamera, &p->mAuxGameCamera};
        for (Camera* c : cams)
        {
            NetworkBounds(c);
            const s32 stepX = c->mCurPos.mX.mValue - c->mPrevPos.mX.mValue;
            const s32 stepY = c->mCurPos.mY.mValue - c->mPrevPos.mY.mValue;
            if (!gSpawnLead[i] || abs(stepX) > 1 << 14 || abs(stepY) > 1 << 14)
            {
                continue; // a jump (a respawn), not a move
            }
            const s32 dx = stepX * gSpawnLead[i], dy = stepY * gSpawnLead[i];
            // Its leading edges only: the others are where the client shows them too (moved, a spawn behind or beside the
            // player came in its sight)
            (dx < 0 ? c->mViewBounds.mLeft : c->mViewBounds.mRight).mValue += dx;
            (dy < 0 ? c->mViewBounds.mTop : c->mViewBounds.mBottom).mValue += dy;
        }
    }
}
} // namespace

// Up to 3 players' worth. A server's traffic cars have drivers of their own, and with 6 players' worth (96
// of them, 120 ambient peds and the police) the ped pool (200) ran out: a crash in the game's AI. More wants bigger pools
void net::engine::SetSpawnPlayers(int players)
{
    gPortSpawnPlayers = players < 1 ? 1 : players > 3 ? 3 : players;
}

void net::engine::SetSpawnLead(int player, int ticks)
{
    if (player >= 0 && player < MAX_PLAYERS)
    {
        gSpawnLead[player] = ticks < 0 ? 0 : ticks > 30 ? 30 : ticks;
    }
}

std::string net::engine::SpawnStats()
{
    char line[300];
    int sprites = 0, shapes = 0, unheld = 0;
    ShapeUse(&sprites, &shapes, &unheld);
    const int dummies = gPedManager ? gPedManager->mMaxDummyChars * gPortSpawnPlayers : 0;
    snprintf(line, sizeof(line), "traffic %d of %d, ambient peds %d of %d, moving objects %u of 385; pools: peds %d of 200, chars %d of 400, cars %d of 306, sprite shapes %d of 5031 (%d unheld)",
             gCarManager_6C->mRecycledCars + gCarManager_6C->mProtoRecycledCars, PortTrafficLimit(), (int)gNumDummyChars,
             dummies < 80 ? dummies : 80, (unsigned)gObj3C_live_count, 200 - gPedPool->mPool.PortFree(),
             400 - gChar_B4_Pool->mPool.PortFree(), 306 - gCar_BC_Pool->mPool.PortFree(), shapes, unheld);
    return line;
}

void net::engine::InstallNetworkViews(bool on)
{
    gPortAllowCivilianTraffic = on && !gPortNetFrameLoop && GangWarfareEnabled() ? AllowCivilianTraffic : nullptr;
    gPortAfterPlayersHook = on ? NetworkViews : NULL;
    memset(gSpawnLead, 0, sizeof(gSpawnLead));
}

int net::engine::SpawnLead(int player)
{
    return player >= 0 && player < MAX_PLAYERS ? gSpawnLead[player] : 0;
}

float net::engine::PlayerViewRadius(int player)
{
    // How far its camera shows, centre to corner, at ground level (the inverse of Camera::ProjectWorldToScreen_4B90E0;
    // the camera rises as the player drives faster)
    Player* p = GetPlayer(player);
    if (!p)
    {
        return 0;
    }
    const Camera& c = p->mGameCamera;
    const float scale = c.mScreenScale.x.ToFloat();
    if (scale <= 0)
    {
        return 0;
    }
    const float depth = 8.0f + c.mCurPos.mZ.ToFloat(); // (8 - z) + camera z, at z 0
    const float hw = c.mScreenPxCenterX * depth / scale, hh = c.mScreenPxCenterY * depth / scale;
    return sqrtf(hw * hw + hh * hh);
}
