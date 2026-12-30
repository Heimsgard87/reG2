// Faction follower recruitment and roster management.
#include "recruitment.hpp"
#include "downtown_shops.hpp"
#include "phones.hpp"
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
#include "Source/SpriteGrid.hpp"
#include "Source/Fix16_Rect.hpp"

namespace
{
using net::engine::gangwarfare::kGangPhoneRecruitCost;
constexpr int kGangStreetLimit = 3;
constexpr int kGangPhoneLimit = 4;
constexpr int kGangFollowerLimit = kGangStreetLimit + kGangPhoneLimit;

struct GangPhoneRoster
{
    int leaderId = 0;
    int followerIds[kGangPhoneLimit] = {};
};

GangPhoneRoster gGangPhoneRosters[MAX_PLAYERS] = {};

int CountGangPhoneFollowers(int slot, Ped* leader)
{
    GangPhoneRoster& roster = gGangPhoneRosters[slot];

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

void RecordGangPhoneFollower(int slot, Ped* recruit)
{
    for (int& id : gGangPhoneRosters[slot].followerIds)
    {
        if (!id)
        {
            id = recruit->get_id();
            return;
        }
    }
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
    for (GangPhoneRoster& roster : gGangPhoneRosters)
    {
        roster = {};
    }
}

namespace net::engine
{
// Both services share the paid roster, safe spawn checks and per-follower charge.
static std::string HireFollowers(int slot, const char* gangName, const char* displayName,
                                 int spawnX, int spawnY, int spawnZ, int weapon, int price,
                                 int quantity, const gangwarfare::downtown::Offer* coin, bool* purchased)
{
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
        return coin ? "RECRUITMENT OFFLINE" : "Phone service offline. All generators destroyed!";
    }

    if (ped->mPedGroup && ped->mPedGroup->mPedLeader != ped)
    {
        return "You must lead your own squad.";
    }

    const int phoneCount = CountGangPhoneFollowers(slot, ped);

    const int totalCount = ped->mPedGroup ? ped->mPedGroup->mCount34 : 0;

    if (phoneCount >= kGangPhoneLimit || totalCount >= kGangFollowerLimit)
    {
        return coin ? "SQUAD FULL" : "You've got enough men already.";
    }

    if (p->GetScore() < price)
    {
        return "Come back when you've got the cash.";
    }

    int spawned = 0;

    const auto* points = coin ? coin->points : nullptr;
    const int positions = points ? coin->pointCount : 4;
    for (int position = 0; position < positions; ++position)
    {
        if (spawned >= quantity || phoneCount + spawned >= kGangPhoneLimit || totalCount + spawned >= kGangFollowerLimit ||
            p->GetScore() < price)
        {
            break;
        }

        // Surveyed points carry their own elevation. Other services use their existing tile.
        const Fix16 x = points ? Fix16(points[position].x) : Fix16(spawnX) + Fix16((position & 1) ? 3 : 1) / Fix16(4);
        const Fix16 y = points ? Fix16(points[position].y) : Fix16(spawnY) + Fix16((position & 2) ? 3 : 1) / Fix16(4);
        const Fix16 z = points ? Fix16(points[position].z) : Fix16(spawnZ);

        if (!GangRecruitSpawnClear(x, y, z))
        {
            continue;
        }

        Ped* recruit = gPedManager->SpawnPedAt(x, y, z, (u8)ped->mRemap, Ang16(0));

        if (!recruit)
        {
            break;
        }

        if (!ped->mPedGroup)
        {
            ped->SpawnPedGroupFollowers(0);
        }

        ped->mPedGroup->add_ped_to_end_of_list(recruit);
        recruit->SetupFollower(ped, weapon);
        RecordGangPhoneFollower(slot, recruit);

        // Charge only after successful recruitment.
        p->mScores.SetMoney(p->GetScore() - price);

        ++spawned;

        if (coin)
        {
            printf("gang coin: %.4s slot %d hired follower %d weapon %d cost %d balance %d\n",
                   gangName, slot, (int)recruit->get_id(), weapon, price, p->GetScore());
        }
        else
        {
            printf("gang phone: %s slot %d recruited SMG follower %d\n", displayName, slot, (int)recruit->get_id());
        }
    }

    if (!spawned)
    {
        return coin ? "SPAWN BLOCKED" : "Reinforcements unavailable. Try again shortly.";
    }

    if (purchased)
    {
        *purchased = true;
    }
    if (coin)
    {
        return std::string(displayName) + " HIRED";
    }
    return std::string(displayName) + " reinforcement dispatched. Paid $" + std::to_string(spawned * price);
}
} // namespace net::engine

std::string net::engine::gangwarfare::RecruitFromCoin(int slot, const downtown::Offer& item)
{
    if (!item.recruitGang || !GangWarfareEnabled() || slot < 0 || slot >= MAX_PLAYERS || !SlotInGame(slot))
    {
        return {};
    }
    return HireFollowers(slot, item.recruitGang, item.name, item.spawnX, item.spawnY, static_cast<int>(item.z),
                         item.weapon, item.price, 1, &item, nullptr);
}

std::string net::engine::RecruitPlayerGangFromPhone(
    int slot, int phoneId, bool* purchased)
{
    if (purchased)
    {
        *purchased = false;
    }

    if (!GangWarfareEnabled() || slot < 0 || slot >= MAX_PLAYERS || !SlotInGame(slot))
    {
        return {};
    }

    const gangwarfare::GangRecruitmentPhone* station = gangwarfare::FindGangPhone(phoneId);

    if (!station || station->spawnZ < 0)
    {
        return {};
    }

    return HireFollowers(slot, station->gangName, station->displayName, station->spawnX, station->spawnY,
                         station->spawnZ, weapon_type::smg, kGangPhoneRecruitCost, 2, nullptr, purchased);
}

bool net::engine::RecruitPlayerGang(int slot)
{
    if (slot < 0 || slot >= MAX_PLAYERS || !SlotInGame(slot))
    {
        return false;
    }

    Player* p = GetPlayer(slot);
    Ped* ped = p->mPlayerPed;

    if (ped->isDead() || p->mWastedOrBusted || InCarTransition(ped))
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

    if (ped->mPedGroup && ped->mPedGroup->mPedLeader != ped)
    {
        return false;
    }

    const int phoneCount = CountGangPhoneFollowers(slot, ped);

    ped->RecruitNearbyPedsWithWeapon(kGangStreetLimit + phoneCount, Fix16(4), weapon_type::pistol);

    return true;
}
