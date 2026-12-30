// port/net engine: the statistics in the session's periodic log lines: pool use, the replicas, the drivers.
#include "internal.hpp"
#include "Source/Car.hpp"
#include "Source/Char_Pool.hpp"
#include "Source/Ped.hpp"
#include "Source/Player.hpp"
#include <stdio.h>
#include "Source/sprite.hpp"
#include <math.h>
#include <set>
#include <vector>

namespace
{
using namespace net::engine;
using net::EntityState;
using net::Snapshot;
} // namespace

void net::engine::PoolUse(int* pCars, int* pPeds, int* pChars)
{
    *pCars = *pPeds = *pChars = 0;
    for (Car* c = gCar_BC_Pool->mPool.mpPrev; c; c = c->mpNext)
    {
        ++*pCars;
    }
    for (Ped* p = gPedPool->mPool.mpPrev; p; p = p->mpNext)
    {
        ++*pPeds;
    }
    *pChars = (int)(sizeof(gChar_B4_Pool->mPool.mPool) / sizeof(gChar_B4_Pool->mPool.mPool[0]));
    for (Char* c = gChar_B4_Pool->mPool.mpHead; c; c = c->mpNext)
    {
        --*pChars;
    }
}

void net::engine::ShapeUse(int* pSprites, int* pShapes, int* pUnheld)
{
    const int n = (int)(sizeof(gSpritePool->mPool.mPool) / sizeof(gSpritePool->mPool.mPool[0]));
    std::vector<char> free(n);
    for (Sprite* s = gSpritePool->mPool.mpHead; s; s = s->mpNext)
    {
        free[s - gSpritePool->mPool.mPool] = 1;
    }
    int held = 0;
    *pSprites = 0;
    for (int i = 0; i < n; i++)
    {
        const Sprite* s = &gSpritePool->mPool.mPool[i];
        if (!free[i])
        {
            ++*pSprites;
            held += (s->mpCollisionShape != NULL) + (s->mpVisualShape != NULL);
        }
    }
    *pShapes = 5031 - gSpriteShapePool->mPool.PortFree();
    *pUnheld = *pShapes - held;
}

void net::engine::ReplicaStats(const Snapshot& snap, int* pCars, int* pPeds, float* pMaxDrift)
{
    std::set<Car*> liveCars;
    std::set<Ped*> livePeds;
    LiveEntities(liveCars, livePeds);
    *pCars = (int)ReplicaCars().size();
    *pPeds = (int)ReplicaPeds().size();
    float drift = 0;
    for (const EntityState& e : snap.entities)
    {
        Sprite* s = NULL;
        if (e.type == kEntityCar)
        {
            Car* c = ReplicaCar(e.id);
            s = c && liveCars.count(c) ? c->mCarSprite : NULL;
        }
        else if (e.type == kEntityPed)
        {
            Ped* p = ReplicaPed(e.id);
            s = p && livePeds.count(p) ? CharSprite(p) : NULL;
        }
        if (s)
        {
            const float dx = (s->mXy.x.mValue - e.f[0]) / 16384.0f, dy = (s->mXy.y.mValue - e.f[1]) / 16384.0f;
            const float d = dx * dx + dy * dy;
            drift = d > drift ? d : drift;
        }
    }
    *pMaxDrift = sqrtf(drift);
}

void net::engine::DriverStats(const Snapshot& snap, int* pSent, int* pDriven, int* pSame)
{
    *pSent = *pDriven = *pSame = 0;
    std::set<Car*> liveCars;
    std::set<Ped*> livePeds;
    LiveEntities(liveCars, livePeds);
    for (const EntityState& e : snap.entities)
    {
        if (e.type != kEntityPed || !e.f[kPedCar])
        {
            continue;
        }
        ++*pSent;
        Car* car = RefCar(e.f[kPedCar]);
        if (car && liveCars.count(car) && car->mDriver)
        {
            ++*pDriven;
            *pSame += ReplicaPed(e.id) == car->mDriver;
        }
    }
}

// Sample the server's live cars once. Distances are horizontal blocks, independent of zoom.
// A car can serve several players, but counts only once in the city totals.
void net::engine::LogCivilianTraffic(uint32_t tick, const std::vector<TrafficObserver>& observers)
{
    struct Sample
    {
        TrafficObserver observer;
        float x, y;
        int counter, threshold;
        int near8 = 0, near16 = 0, shared8 = 0;
        float nearest2 = -1;
        bool close = false;
    };
    std::vector<Sample> samples;
    for (const auto& o : observers)
    {
        Player* p = GetPlayer(o.slot);
        float x, y;
        if (p && PlayerPosition(o.slot, &x, &y))
        {
            samples.push_back({o, x, y, p->mTrafficSpawnCounter, p->mTrafficSpawnThreshold});
        }
    }
    int pool = 0, civilians = 0, covered = 0, shared = 0;
    for (Car* c = gCar_BC_Pool->mPool.mpPrev; c; c = c->mpNext)
    {
        if (c->GetCarKind() != car_kind::recycled_1 && c->GetCarKind() != car_kind::proto_recycled_2)
        {
            continue;
        }
        ++pool;
        if (!c->mCarSprite || !IsSpareDriver(c->mDriver) || IsWrecked(c) ||
            c->IsDespawning() || c->IsMarkedForDespawn())
        {
            continue;
        }
        ++civilians;
        int viewers = 0;
        for (auto& s : samples)
        {
            const float dx = c->mCarSprite->mXy.x.ToFloat() - s.x;
            const float dy = c->mCarSprite->mXy.y.ToFloat() - s.y;
            const float d2 = dx * dx + dy * dy;
            if (s.nearest2 < 0 || d2 < s.nearest2)
            {
                s.nearest2 = d2;
            }
            s.close = d2 <= 8 * 8;
            s.near8 += s.close;
            s.near16 += d2 <= 16 * 16;
            viewers += s.close;
        }
        covered += viewers > 0;
        if (viewers > 1)
        {
            ++shared;
            for (auto& s : samples)
            {
                s.shared8 += s.close;
            }
        }
    }
    printf("GW_TRAFFIC tick=%u pool=%d civilian=%d covered8=%d shared8=%d\n", tick, pool, civilians, covered, shared);
    for (const auto& s : samples)
    {
        printf("GW_TRAFFIC tick=%u slot=%d type=%s x=%.2f y=%.2f near8=%d shared8=%d near16=%d nearest=%.2f counter=%d threshold=%d\n",
               tick, s.observer.slot, s.observer.bot ? "bot" : "human", s.x, s.y, s.near8, s.shared8, s.near16,
               s.nearest2 < 0 ? -1.0f : sqrtf(s.nearest2), s.counter, s.threshold);
    }
}

void net::engine::TrafficDriverStats(const Snapshot& snap, int* pSent, int* pSame)
{
    *pSent = *pSame = 0;
    for (const EntityState& e : snap.entities)
    {
        if (e.type == kEntityCar && e.f[kCarDriver] == kDriverTraffic)
        {
            ++*pSent;
            Car* car = ReplicaCar(e.id);
            *pSame += car && IsSpareDriver(car->mDriver);
        }
    }
}

void net::engine::LiveEntities(std::set<Car*>& cars, std::set<Ped*>& peds)
{
    for (Car* c = gCar_BC_Pool->mPool.mpPrev; c; c = c->mpNext)
    {
        cars.insert(c);
    }
    std::vector<Car*> carriages; // a train's wagons aren't in the pool's list
    TrainCars(carriages);
    cars.insert(carriages.begin(), carriages.end());
    for (Ped* p = gPedPool->mPool.mpPrev; p; p = p->mpNext)
    {
        peds.insert(p);
    }
}
