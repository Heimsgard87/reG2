// Faction follower recruitment and roster management.
#include "recruitment.hpp"
#include "downtown_shops.hpp"
#include "generators.hpp"
#include "../internal.hpp"
#include "port/src/net_hooks.hpp"
#include "Source/Char_Pool.hpp"
#include "Source/Game.hpp"
#include "Source/Ped.hpp"
#include "Source/PedGroup.hpp"
#include "Source/Player.hpp"
#include "Source/Weapon.hpp"
#include "Source/sprite.hpp"
#include "Source/Car.hpp"
#include "Source/map_0x370.hpp"
#include <string.h>
#include <stdlib.h>
#include "Gang.hpp"
#include "Object_5C.hpp"
#include "Source/SpriteGrid.hpp"
#include "Source/Fix16_Rect.hpp"

namespace
{
constexpr int kGangStreetLimit = 3;
constexpr int kGangCoinLimit = 4;
constexpr int kGangFollowerLimit = kGangStreetLimit + kGangCoinLimit;

struct Boarding
{
    int carId = -1;
    unsigned start = 0;
    bool waiting = false;
    int damage = 0;
    int health = 0;
};

struct HunterCrew
{
    Boarding boarding;
    int lastCar = -1;
    int lastAboard = 0;
    bool entering = false;
    unsigned lives = 0;
    bool attempted = false;
    bool deployed = false;
};

HunterCrew gHunterCrews[MAX_PLAYERS] = {};

struct GangCoinRoster
{
    int leaderId = 0;
    int followerIds[kGangCoinLimit] = {};
};

GangCoinRoster gGangCoinRosters[MAX_PLAYERS] = {};

int CountGangCoinFollowers(int slot, Ped* leader)
{
    GangCoinRoster& roster = gGangCoinRosters[slot];

    if (roster.leaderId != leader->get_id())
    {
        roster = {};
        roster.leaderId = leader->get_id();
    }

    int count = 0;
    PedGroup* group = leader->mPedGroup;

    for (int& id : roster.followerIds)
    {
        if (!id)
        {
            continue;
        }

        bool found = false;

        if (group && group->mPedLeader == leader)
        {
            for (int i = 0; i < group->mCount34; ++i)
            {
                Ped* member = group->mPedList[i];

                if (member && !member->isDead() && member->get_id() == id)
                {
                    found = true;
                    break;
                }
            }
        }

        if (found)
        {
            ++count;
        }
        else
        {
            id = 0;
        }
    }

    return count;
}

void RecordGangCoinFollower(int slot, Ped* recruit)
{
    for (int& id : gGangCoinRosters[slot].followerIds)
    {
        if (!id)
        {
            id = recruit->get_id();
            return;
        }
    }
}
// Match SpawnPedGroupFollowers(0), but handle a full native group pool
// before spawning a paid ped or starting the street recruitment search.
bool EnsureRecruitmentGroup(Ped* leader)
{
    if (leader->mPedGroup)
    {
        return leader->mPedGroup->mPedLeader == leader;
    }
    PedGroup* group = PedGroup::New();
    if (!group)
    {
        return false;
    }
    group->add_ped_leader(leader);
    group->SetCounts(0);
    return true;
}

bool GangRecruitSpawnClear(Fix16 x, Fix16 y, Fix16 z)
{
    if (!gMap_0x370 || !gSpriteGrid_1)
    {
        return false;
    }

    if (gMap_0x370->FindGroundZForCoord(x, y) != z)
    {
        return false;
    }

    const Fix16 radius = Fix16(1) / Fix16(4);

    Fix16_Rect rect;

    rect.mLeft = x - radius;
    rect.mRight = x + radius;
    rect.mTop = y - radius;
    rect.mBottom = y + radius;
    rect.mLowZ = z - radius;
    rect.mHighZ = z + radius;

    if (gSpriteGrid_1->CheckRectForCollisions(&rect, false, sprite_types_enum::none_0, nullptr))
    {
        return false;
    }

    if (gSpriteGrid_2 && gSpriteGrid_2->CheckRectForCollisions(&rect, false, sprite_types_enum::none_0, nullptr))
    {
        return false;
    }

    return true;
}
} // namespace

void net::engine::gangwarfare::ResetGangRecruitmentRosters()
{
    for (HunterCrew& crew : gHunterCrews)
    {
        crew = {};
    }
    for (GangCoinRoster& roster : gGangCoinRosters)
    {
        roster = {};
    }
}

// A slot can change teams mid-life or be handed to a human.
void net::engine::gangwarfare::ReleaseHunterCrew(int slot, bool leaving)
{
    if (slot < 0 || slot >= MAX_PLAYERS)
    {
        return;
    }
    HunterCrew& crew = gHunterCrews[slot];
    if (crew.deployed && SlotInGame(slot))
    {
        Ped* leader = GetPlayer(slot)->mPlayerPed;
        if (leader->mPedGroup && leader->mPedGroup->mPedLeader == leader)
        {
            leader->mPedGroup->DisbandGroup();
        }
    }
    crew.boarding = {};
    crew.deployed = false;
    if (leaving)
    {
        crew = {};
    }
}

namespace
{
bool WithinBoardingRange(Ped* ped, Car* car, float radius)
{
    Sprite* sprite = net::engine::PedSprite(ped);
    if (!sprite)
        return false;
    const float dx = (sprite->mXy.x - car->mCarSprite->mXy.x).ToFloat();
    const float dy = (sprite->mXy.y - car->mCarSprite->mXy.y).ToFloat();
    const float dz = (sprite->mZpos - car->mCarSprite->mZpos).ToFloat();
    return dx * dx + dy * dy <= radius * radius && dz * dz <= 1.0f;
}

bool NeedsPickup(Ped* leader, Car* car)
{
    using namespace net::engine;
    PedGroup* group = leader->mPedGroup;
    if (!group || group->mPedLeader != leader || !leader->mpGang || !car->mCarSprite ||
        car->mExploderTimer || car->mDamageLevel >= 3 || FireLevel(car->mDamage) ||
        IsWrecked(car) || car->GetVelocity() > Fix16(0x147, 0))
        return false;

    int free = car->GetMaxPassengers();
    for (PedListNode* n = car->mPassengersList.mpFirstPed; n; n = n->mpNext)
        if (n->mCharPed && n->mCharPed != leader)
            --free;
    if (free <= 0)
        return false;

    bool nearby = false;
    for (int i = 0; i < group->mCount34; ++i)
    {
        Ped* p = group->mPedList[i];
        if (p && p != leader && !p->isDead() && p->get_health() > 0 && !p->IsOnFire() &&
            (!p->mCar || (p->mCar == car && !IsPassengerOf(p, car))) &&
            WithinBoardingRange(p, car, 6.0f))
            nearby = true;
    }
    if (!nearby || !gPedPool)
        return false;

    // Include mounted rivals. FleetFootThreat deliberately ignores those.
    for (Ped* p = gPedPool->mPool.mpPrev; p; p = p->mpNext)
    {
        if (p == leader || p->isDead() || p->get_health() <= 0 || p->mPedGroup == group)
            continue;
        if (p->mpGang == leader->mpGang || (!p->is_player() && (!p->mpGang || !p->mpGang->mUsed)))
            continue;
        if (WithinBoardingRange(p, car, 8.0f))
            return false;
    }
    return true;
}
} // namespace

// Called once per Hunter input. The first seated tick is the only chance
// to start a wait. Danger, a full car or a departure ends it for this ride.
bool net::engine::gangwarfare::WaitForHunterCrew(int slot, unsigned tick, unsigned tickMs, bool leaving)
{
    if (slot < 0 || slot >= MAX_PLAYERS)
        return false;
    Boarding& b = gHunterCrews[slot].boarding;
    Ped* leader = InGamePed(slot);
    Car* car = leader ? leader->mCar : nullptr;
    if (!car || car->mDriver != leader || leader->isDead() || GetPlayer(slot)->mWastedOrBusted)
    {
        b = {};
        return false;
    }
    if (b.carId != (int)car->mCarId)
    {
        if (leader->mPedState1 != ped_state_1::in_car_10 || InCarTransition(leader))
            return false;
        b = {(int)car->mCarId, tick, true, (int)car->mDamage, (int)leader->get_health()};
    }
    if (!b.waiting)
        return false;
    const unsigned elapsed = tick - b.start;
    b.waiting = !leaving && !InCarTransition(leader) && !leader->IsOnFire() &&
                elapsed < 3000u / (tickMs ? tickMs : 33u) &&
                car->mDamage <= b.damage && leader->get_health() >= b.health &&
                NeedsPickup(leader, car);
    static const bool trace = [] {
        const char* value = getenv("REG2_GW_HUNTER_CARS");
        return value && !strcmp(value, "1");
    }();
    if (trace && ((!elapsed && b.waiting) || (elapsed && !b.waiting)))
        printf("GW pickup: slot=%d car=%d %s ticks=%u\n", slot, b.carId,
               b.waiting ? "wait" : "go", elapsed);
    return b.waiting;
}

void net::engine::gangwarfare::UpdateHunterCrew(int slot, const char* gangName)
{
    if (slot < 0 || slot >= MAX_PLAYERS || !SlotInGame(slot) || !gangName)
    {
        return;
    }
    HunterCrew& crew = gHunterCrews[slot];
    Player* player = GetPlayer(slot);
    Ped* leader = player->mPlayerPed;
    if (player->mWastedOrBusted || leader->isDead())
    {
        // Native death handling owns the group. Only rearm the next spawn.
        crew.boarding = {};
        crew.lastCar = -1;
        crew.lastAboard = 0;
        crew.entering = false;
        crew.attempted = false;
        crew.deployed = false;
        return;
    }
    static const bool trace = [] {
        const char* value = getenv("REG2_GW_HUNTER_CARS");
        return value && !strcmp(value, "1");
    }();
    if (trace)
    {
        Car* car = leader->mCar;
        const int driving = car && car->mDriver == leader ? (int)car->mCarId : -1;
        const bool entering = driving < 0 && leader->mPedState1 == ped_state_1::entering_car_3;
        int aboard = 0;
        PedGroup* group = leader->mPedGroup;
        if (driving >= 0 && group && group->mPedLeader == leader)
        {
            for (int i = 0; i < group->mCount34; ++i)
            {
                Ped* member = group->mPedList[i];
                if (member && !member->isDead() && member->mCar == car && IsPassengerOf(member, car))
                    ++aboard;
            }
        }
        if (crew.lastCar != driving || crew.lastAboard != aboard || crew.entering != entering)
        {
            printf("GW Hunter car: slot=%d entering=%d driverCar=%d guardsAboard=%d\n",
                   slot, (int)entering, driving, aboard);
            crew.lastCar = driving;
            crew.lastAboard = aboard;
            crew.entering = entering;
        }
    }
    if (crew.attempted || !leader->mpGang || memcmp(leader->mpGang->mName, gangName, 4) != 0)
    {
        return;
    }

    // Alternate lives, staggered by slot. Never replenish casualties mid-fight.
    crew.attempted = true;
    if (((crew.lives++ + slot) & 1u) || leader->mCar || InCarTransition(leader) ||
        !leader->mGameObject || !gPedManager || !gObject_5C || !gObject_5C->mCollisionProbeSprite ||
        GangGeneratorsRemaining(gangName) == 0 ||
        (leader->mPedGroup && (leader->mPedGroup->mPedLeader != leader || leader->mPedGroup->mCount34)))
    {
        return;
    }

    const Fix16 cx = leader->get_cam_x(), cy = leader->get_cam_y(), z = leader->get_cam_z();
    const Fix16 quarter = Fix16(1) / Fix16(4);
    const int offsets[][2] = {{-3,0}, {3,0}, {0,-3}, {0,3}, {-2,-2}, {2,2}, {-2,2}, {2,-2}};
    int count = 0;
    for (const auto& offset : offsets)
    {
        const Fix16 x = cx + Fix16(offset[0]) * quarter;
        const Fix16 y = cy + Fix16(offset[1]) * quarter;
        if (x < Fix16(1) || y < Fix16(1) || x >= Fix16(255) || y >= Fix16(255) ||
            !GangRecruitSpawnClear(x, y, z) ||
            !gMap_0x370->IsProbePathClear(quarter, quarter, Fix16(256, 0), cx, cy, z, x, y, z))
        {
            continue;
        }
        const bool newGroup = !leader->mPedGroup;
        if (!PortRoomForPeds(1, true, "a Hunter follower") || !EnsureRecruitmentGroup(leader))
        {
            break;
        }
        Ped* recruit = gPedManager->SpawnPedAt(x, y, z, (u8)leader->mRemap, Ang16(0));
        if (!recruit)
        {
            if (newGroup)
            {
                leader->mPedGroup->ClearGroupData();
            }
            break;
        }
        leader->mPedGroup->add_ped_to_end_of_list(recruit);
        recruit->SetupFollower(leader, count ? weapon_type::smg : weapon_type::shotgun);
        crew.deployed = true;
        if (++count == 2)
        {
            break;
        }
    }
    printf("gang: Hunter slot %d %.4s life %u followers %d\n", slot, gangName, crew.lives, count);
}

std::string net::engine::gangwarfare::RecruitFromCoin(int slot, const downtown::Offer& item)
{
    if (!item.recruitGang || !GangWarfareEnabled() || slot < 0 || slot >= MAX_PLAYERS || !SlotInGame(slot))
    {
        return {};
    }
    const char* gangName = item.recruitGang;
    const int price = item.price;
    Player* p = GetPlayer(slot);
    Ped* ped = p ? p->mPlayerPed : nullptr;

    if (!ped || ped->isDead() || p->mWastedOrBusted || InCarTransition(ped) || ped->mCar || !ped->mGameObject)
    {
        return {};
    }

    if (!ped->mpGang || memcmp(ped->mpGang->mName, gangName, 4) != 0)
    {
        return "Wrong neighbourhood, pal.";
    }
    if (gangwarfare::GangGeneratorsRemaining(gangName) == 0)
    {
        return "RECRUITMENT OFFLINE";
    }

    if (ped->mPedGroup && ped->mPedGroup->mPedLeader != ped)
    {
        return "You must lead your own squad.";
    }

    const int coinCount = CountGangCoinFollowers(slot, ped);

    const int totalCount = ped->mPedGroup ? ped->mPedGroup->mCount34 : 0;

    if (coinCount >= kGangCoinLimit || totalCount >= kGangFollowerLimit)
    {
        return "SQUAD FULL";
    }

    if (p->GetScore() < price)
    {
        return "Come back when you've got the cash.";
    }

    const auto* points = item.points;
    const int positions = points ? item.pointCount : 4;
    for (int position = 0; position < positions; ++position)
    {
        // Use the surveyed Loonies elevations or try each quarter of the spawn tile.
        const Fix16 x = points ? Fix16(points[position].x) : Fix16(item.spawnX) + Fix16((position & 1) ? 3 : 1) / Fix16(4);
        const Fix16 y = points ? Fix16(points[position].y) : Fix16(item.spawnY) + Fix16((position & 2) ? 3 : 1) / Fix16(4);
        const Fix16 z = points ? Fix16(points[position].z) : Fix16(static_cast<int>(item.z));

        if (!GangRecruitSpawnClear(x, y, z))
        {
            continue;
        }

        const bool newGroup = !ped->mPedGroup;
        if (!EnsureRecruitmentGroup(ped))
        {
            return "NO SQUADS AVAILABLE";
        }

        Ped* recruit = gPedManager->SpawnPedAt(x, y, z, (u8)ped->mRemap, Ang16(0));

        if (!recruit)
        {
            if (newGroup)
            {
                ped->mPedGroup->ClearGroupData();
            }
            break;
        }

        ped->mPedGroup->add_ped_to_end_of_list(recruit);
        recruit->SetupFollower(ped, item.weapon);
        RecordGangCoinFollower(slot, recruit);

        // Charge only after successful recruitment.
        p->mScores.SetMoney(p->GetScore() - price);

        printf("gang coin: %.4s slot %d hired follower %d weapon %d cost %d balance %d\n",
               gangName, slot, (int)recruit->get_id(), item.weapon, price, p->GetScore());
        return std::string(item.name) + " HIRED";
    }
    return "SPAWN BLOCKED";
}

bool net::engine::RecruitPlayerGang(int slot)
{
    if (slot < 0 || slot >= MAX_PLAYERS || !SlotInGame(slot))
    {
        return false;
    }

    Player* p = GetPlayer(slot);
    Ped* ped = p ? p->mPlayerPed : nullptr;

    if (!ped || ped->isDead() || p->mWastedOrBusted || InCarTransition(ped))
    {
        return false;
    }

    if (ped->mCar)
    {
        if (ped->mCar->mDriver != ped || !ped->mCar->mCarSprite)
        {
            return false;
        }
    }
    else if (!ped->mGameObject)
    {
        return false;
    }

    const bool newGroup = !ped->mPedGroup;
    if (!EnsureRecruitmentGroup(ped))
    {
        return false;
    }

    const int coinCount = CountGangCoinFollowers(slot, ped);

    ped->RecruitNearbyPedsWithWeapon(kGangStreetLimit + coinCount, Fix16(4), weapon_type::pistol);
    if (newGroup && ped->mPedGroup && !ped->mPedGroup->mCount34)
    {
        // An empty search must not occupy one of the shared group slots.
        ped->mPedGroup->ClearGroupData();
    }

    return true;
}
