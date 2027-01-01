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
#include "Gang.hpp"
#include "Object_5C.hpp"
#include "Source/SpriteGrid.hpp"
#include "Source/Fix16_Rect.hpp"

namespace
{
constexpr int kGangStreetLimit = 3;
constexpr int kGangCoinLimit = 4;
constexpr int kGangFollowerLimit = kGangStreetLimit + kGangCoinLimit;

struct HunterCrew
{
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
    crew.deployed = false;
    if (leaving)
    {
        crew = {};
    }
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
        crew.attempted = false;
        crew.deployed = false;
        return;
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
