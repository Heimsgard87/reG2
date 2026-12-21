// port/net (port/docs/netcode.md, "The server"): player slots coming into and going out of a running network game. A slot
// without a client is out of the game the way the game handles a player who left (Player::Disconnect:
// its ped walks on as a pedestrian). A slot that gets a client gets a new player ped at the next restart zone,
// as the map script's PLAYER_PED makes one (ScriptThread::Handle_PLAYER_PED) and Player::InitPlayerPed
// sets it up, but with the slot's own weapons kept: InitPlayerPed would allocate a new set each time.
#include "internal.hpp"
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
// A slot's look + 1 (0: not known yet), from the ped the map script gave it, this game's (gRemapGame)
u8 gRemap[MAX_PLAYERS];
int gRemapGame = -1;
struct GangRecruitmentPhone
{
    const char* gangName;
    const char* displayName;

    int x, y, z;
    int spawnX, spawnY, spawnZ;

    int rotationDegrees;
    int objectId;
};

GangRecruitmentPhone gGangPhones[] =
{
    {"zaib", "Zaibatsu", 221, 71,  3, 220, 70,  3,   0, -1},
    {"yaku", "Yakuza",    50, 176, 2,  51, 176, 2, 180, -1},
    {"loon", "Loonies",   42, 47,  2,  41, 47,  2,   0, -1}
};

int gGangPhoneGeneration = -1;
struct GangPowerGenerator
{
    const char* gangName;
    const char* displayName;
    const char* siteName;

    float x;
    float y;
    int z;

    bool attempted = false;
    bool created = false;
    bool destroyed = false;
    long long restoreAtUs = 0;
};

GangPowerGenerator gGangGenerators[] =
{
    // Zaibatsu power compound.
    {"zaib", "Zaibatsu", "West",    209.43f, 56.44f, 3},
    {"zaib", "Zaibatsu", "East",    219.45f, 56.47f, 3},
    {"zaib", "Zaibatsu", "Central", 214.53f, 59.49f, 5},

    // Yakuza power compound.
    {"yaku", "Yakuza", "Northeast", 43.59f, 163.45f, 2},
    {"yaku", "Yakuza", "Southwest", 35.70f, 168.49f, 2},
    {"yaku", "Yakuza", "Northwest", 35.76f, 164.26f, 2},

    // Loonies power compound.
    {"loon", "Loonies", "West",    55.45f, 9.48f, 2},
    {"loon", "Loonies", "Central", 59.50f, 5.54f, 2},
    {"loon", "Loonies", "East",    63.43f, 9.47f, 2}
};

int gGangGeneratorGeneration = -1;
// Direct weapon explosions and their originating factions.
std::unordered_map<Object*, std::string> gGangWeaponBlasts;

constexpr int kGangGeneratorsPerFaction = 3;
constexpr long long kGangGeneratorRepairUs = 120LL * 1000000LL;

int GangGeneratorsRemaining(const char* gangName)
{
    if (gGangGeneratorGeneration !=
        net::engine::GameGeneration())
    {
        return -1;
    }

    int created = 0;
    int remaining = 0;

    for (const GangPowerGenerator& generator : gGangGenerators)
    {
        if (memcmp(generator.gangName, gangName, 4) != 0)
        {
            continue;
        }

        if (generator.created)
        {
            ++created;

            if (!generator.destroyed)
            {
                ++remaining;
            }
        }
    }

    if (created != kGangGeneratorsPerFaction)
    {
        return -1;
    }

    return remaining;
}
constexpr int kGangStreetLimit = 3;
constexpr int kGangPhoneLimit = 4;
constexpr int kGangFollowerLimit =
    kGangStreetLimit + kGangPhoneLimit;

constexpr int kGangPhoneRecruitCost = 500;

struct GangPhoneRoster
{
    int leaderId = 0;
    int followerIds[kGangPhoneLimit] = {};
};

GangPhoneRoster gGangPhoneRosters[MAX_PLAYERS] = {};

struct GangPhoneTouch
{
    int pedId = 0;
    int phoneId = -1;
};

GangPhoneTouch gGangPhoneTouched[MAX_PLAYERS] = {};
GangPhoneTouch gGangPhonePrevious[MAX_PLAYERS] = {};

const GangRecruitmentPhone* FindGangPhone(int phoneId)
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

                if (member && !member->isDead() &&
                    member->get_id() == id)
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

    if (gSpriteGrid_1->CheckRectForCollisions(
            &rect, false, sprite_types_enum::none_0, nullptr))
    {
        return false;
    }

    if (gSpriteGrid_2 &&
        gSpriteGrid_2->CheckRectForCollisions(
            &rect, false, sprite_types_enum::none_0, nullptr))
    {
        return false;
    }

    return true;
}
void ForgetLooksOfLastGame()
{
    if (gRemapGame != net::engine::GameGeneration())
    {
        gRemapGame = net::engine::GameGeneration();
        memset(gRemap, 0, sizeof(gRemap));
    }
}
} // namespace

bool net::engine::SlotInGame(int slot)
{
    Player* p = GetPlayer(slot);
    return p && p->mInUse && p->mPlayerPed;
}
bool net::engine::SetPlayerRemap(int slot, int remap)
{
    if (slot < 0 || slot >= MAX_PLAYERS || !SlotInGame(slot))
    {
        return false;
    }

    if (remap < -1 || remap > 15)
    {
        return false;
    }

    Player* p = GetPlayer(slot);
    Ped* ped = p->mPlayerPed;

    if (!ped->mGameObject || ped->mCar || ped->isDead() || p->mWastedOrBusted)
    {
        return false;
    }

    ForgetLooksOfLastGame();

    if (!gRemap[slot])
    {
        const u8 original = (u8)ped->mRemap;

        if (original == 0xFF)
        {
            return false;
        }

        gRemap[slot] = (u8)(original + 1);
    }

    const u8 appearance = remap == -1
        ? (u8)(gRemap[slot] - 1)
        : (u8)remap;

    ped->mRemap = (char_type)appearance;
    ped->SetRemap(appearance);

    return true;
}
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
void net::engine::ForgetGangWeaponBlast(Object* blast)
{
    if (GangWarfareEnabled() && blast)
    {
        gGangWeaponBlasts.erase(blast);
    }
}

void net::engine::TagGangWeaponBlast(
    Object* blast, int pedId)
{
    if (!GangWarfareEnabled() ||
        !blast ||
        pedId <= 0 ||
        gGangGeneratorGeneration != GameGeneration())
    {
        return;
    }

    Ped* attacker = gPedManager->PedById(pedId);

    const int slot = GangCombatOwnerSlot(attacker);

    if (slot < 0)
    {
        return;
    }

    Player* player = GetPlayer(slot);
    Ped* owner = player->mPlayerPed;

    if (!owner->mpGang || !owner->mpGang->mUsed)
    {
        return;
    }

    gGangWeaponBlasts[blast] = std::string(
        reinterpret_cast<const char*>(owner->mpGang->mName),
        4);
}

bool net::engine::ProtectGangGenerator(
    Object* target, Object* blast)
{
    if (!GangWarfareEnabled() ||
    !target ||
    !target->mSprite ||
    target->mModel != objects::power_generator_281)
{
    return false;
}

// Clients receive generator destruction from the server.
// Never predict the destruction locally.
if (gPortServerDespawns)
{
    return true;
}

if (gGangGeneratorGeneration != GameGeneration())
{
    return false;
}

    const auto it = gGangWeaponBlasts.find(blast);

    if (it == gGangWeaponBlasts.end())
    {
        return false;
    }

    const s32 tolerance = 8192;

    for (const GangPowerGenerator& generator : gGangGenerators)
    {
        if (!generator.created ||
            generator.destroyed ||
            memcmp(generator.gangName, it->second.data(), 4) != 0)
        {
            continue;
        }

        const s32 dx = target->mSprite->mXy.x.mValue -
                       Fix16(generator.x).mValue;

        const s32 dy = target->mSprite->mXy.y.mValue -
                       Fix16(generator.y).mValue;

        const s32 dz = target->mSprite->mZpos.mValue -
                       Fix16(generator.z).mValue;

        if (dx >= -tolerance && dx <= tolerance &&
            dy >= -tolerance && dy <= tolerance &&
            dz >= -tolerance && dz <= tolerance)
        {
            return true;
        }
    }

    return false;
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
int net::engine::GangPowerForSlot(int slot)
{
    if (!GangWarfareEnabled() ||
        slot < 0 || slot >= MAX_PLAYERS ||
        !SlotInGame(slot))
    {
        return -1;
    }

    Player* p = GetPlayer(slot);
    Ped* ped = p->mPlayerPed;

    if (!ped->mpGang || !ped->mpGang->mUsed)
    {
        return -1;
    }

    return GangGeneratorsRemaining(
        reinterpret_cast<const char*>(ped->mpGang->mName));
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
            gGangPhoneRosters[i] = {};
        }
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
        // Initialize the faction power grid.
if (gGangGeneratorGeneration != GameGeneration())
{
    gGangGeneratorGeneration = GameGeneration();
    gGangWeaponBlasts.clear();

    for (GangPowerGenerator& generator : gGangGenerators)
    {
        generator.attempted = false;
        generator.created = false;
        generator.destroyed = false;
        generator.restoreAtUs = 0;
    }
}

if (GangWarfareEnabled() && gObject_5C)
{
    for (GangPowerGenerator& generator : gGangGenerators)
    {
        if (memcmp(generator.gangName, gangName, 4) != 0 ||
            generator.attempted)
        {
            continue;
        }

        generator.attempted = true;

        const Fix16 x(generator.x);
        const Fix16 y(generator.y);
        const Fix16 z(generator.z);

        Object* object = nullptr;

        if (ObjectModelUsable(objects::power_generator_281))
        {
            object = gObject_5C->NewPhysicsObjUnlessBlocked(
                objects::power_generator_281,
                x, y, z, Ang16(0));
        }

        generator.created = object != nullptr;

        printf("gang power: %s %s generator %s at (%.2f, %.2f, %.2f)\n",
               generator.displayName,
               generator.siteName,
               generator.created ? "created" : "FAILED",
               x.ToFloat(), y.ToFloat(), z.ToFloat());
    }
}
return true;
}
std::vector<std::string> net::engine::DetectGangGeneratorDestruction(
    const Snapshot& world)
{
    std::vector<std::string> notices;

    if (!GangWarfareEnabled() ||
        gGangGeneratorGeneration != GameGeneration())
    {
        return notices;
    }

    const s32 tolerance = 8192; // Half a map block.

    for (GangPowerGenerator& generator : gGangGenerators)
    {
        if (!generator.created || generator.destroyed)
        {
            continue;
        }

        const s32 x = Fix16(generator.x).mValue;
        const s32 y = Fix16(generator.y).mValue;
        const s32 z = Fix16(generator.z).mValue;

        for (const EntityState& e : world.entities)
        {
            if (e.type == kEntityObject &&
                e.f[kObjModel] == objects::destroyed_powergen_282 &&
                e.f[kObjX] >= x - tolerance &&
                e.f[kObjX] <= x + tolerance &&
                e.f[kObjY] >= y - tolerance &&
                e.f[kObjY] <= y + tolerance &&
                e.f[kObjZ] >= z - tolerance &&
                e.f[kObjZ] <= z + tolerance)
            {
                generator.destroyed = true;
                generator.restoreAtUs = GameNowUs() + kGangGeneratorRepairUs;

                std::string message =
                    std::string(generator.displayName) + " " +
                    generator.siteName +
                    " power generator destroyed!";

                const int remaining =
                    GangGeneratorsRemaining(generator.gangName);

                if (remaining >= 0)
                {
                    message += " (" +
                        std::to_string(remaining) +
                        "/3 online)";
                }

                printf("gang power: %s\n", message.c_str());

                notices.push_back(message);
                break;
            }
        }
    }

    return notices;
}
std::vector<std::string> net::engine::RestoreGangGenerators()
{
    std::vector<std::string> notices;

    if (!GangWarfareEnabled() ||
        gGangGeneratorGeneration != GameGeneration() ||
        !gObject_5C ||
        !gObject_2C_Pool ||
        !gSpriteGrid_1)
    {
        return notices;
    }

    const long long nowUs = GameNowUs();

    if (!ObjectModelUsable(objects::power_generator_281))
    {
        return notices;
    }

    for (GangPowerGenerator& generator : gGangGenerators)
    {
        if (!generator.created ||
            !generator.destroyed ||
            nowUs < generator.restoreAtUs)
        {
            continue;
        }

        // Retry at most once per second if the site is obstructed.
        generator.restoreAtUs = nowUs + 1000000LL;

        const Fix16 x = Fix16(generator.x);
        const Fix16 y = Fix16(generator.y);
        const Fix16 z = Fix16(generator.z);

        Object* wreck = nullptr;

        const s32 tolerance = 8192;

        // Locate the destroyed generator in the object pool.
        for (Object& object : gObject_2C_Pool->mPool)
        {
            if (!object.mSprite ||
                !object.mDefinition ||
                object.mRemovalState ||
                object.mModel != objects::destroyed_powergen_282)
            {
                continue;
            }

            const s32 dx = object.mSprite->mXy.x.mValue - x.mValue;
            const s32 dy = object.mSprite->mXy.y.mValue - y.mValue;
            const s32 dz = object.mSprite->mZpos.mValue - z.mValue;

            if (dx >= -tolerance && dx <= tolerance &&
                dy >= -tolerance && dy <= tolerance &&
                dz >= -tolerance && dz <= tolerance)
            {
                wreck = &object;
                break;
            }
        }

        // Check that the repair site is clear,
        // excluding the wreck itself.
        const Fix16 half = Fix16(1) / Fix16(2);

        Fix16_Rect rect;
        rect.SetBounds(x - half, x + half,
                       y - half, y + half);

        rect.SetHiLowZ(z - half, z + half);

        if (gSpriteGrid_1->CheckRectForCollisions(
                &rect,
                true,
                sprite_types_enum::none_0,
                wreck ? wreck->mSprite : nullptr))
        {
            continue;
        }

        // Remove the old generator before creating its replacement.
        const bool hadWreck = wreck != nullptr;

        if (wreck)
        {
            wreck->Dealloc();
        }

        Object* restored = gObject_5C->NewPhysicsObjUnlessBlocked(
            objects::power_generator_281,
            x, y, z, Ang16(0));

        if (!restored)
        {
            // Keep the wreck if we cannot complete the repair.
            if (hadWreck)
            {
                gObject_5C->NewPhysicsObjUnlessBlocked(
                    objects::destroyed_powergen_282,
                    x, y, z, Ang16(0));
            }

            continue;
        }

        generator.destroyed = false;
        generator.restoreAtUs = 0;

        const int remaining =
            GangGeneratorsRemaining(generator.gangName);

        std::string message =
            std::string(generator.displayName) + " " +
            generator.siteName +
            " power generator restored! (" +
            std::to_string(remaining) +
            "/3 online)";

        printf("gang power: %s\n", message.c_str());

        notices.push_back(message);
    }

    return notices;
}
namespace
{
constexpr int kGangTestMaxPassengers = 4;

struct GangTestPassenger
{
    int id = 0;
    bool exitOrdered = false;
    bool deployed = false;
};

struct GangTestCarRecord
{
    int generation = -1;
    int driverId = 0;
    u32 carId = 0;

    GangTestPassenger passengers[kGangTestMaxPassengers];
};

constexpr int kGangTestFactionCount = 3;
constexpr int kGangTestVansPerFaction = 2;
constexpr int kGangTestPatrolsPerFaction = 2;

constexpr int kGangTestCarsPerFaction =
    kGangTestVansPerFaction +
    kGangTestPatrolsPerFaction;

constexpr int kGangTestFleetSize =
    kGangTestFactionCount * kGangTestCarsPerFaction;

const char* const kGangTestFactions[kGangTestFactionCount] =
{
    "zaib",
    "loon",
    "yaku"
};

GangTestCarRecord gGangTestCarRecords[kGangTestFleetSize];

struct GangTestCarSelection
{
    int generation = -1;
    int index = -1;
};

GangTestCarSelection gGangTestCarSelections[MAX_PLAYERS];
}
std::string net::engine::SpawnGangTestCar(
    int slot,
    int* spawnedCrew,
    GangVehicleKind kind)
{
    if (spawnedCrew)
    {
        *spawnedCrew = 0;
    }
    if (!GangWarfareEnabled() ||
        slot < 0 || slot >= MAX_PLAYERS ||
        !SlotInGame(slot))
    {
        return "Vehicle reinforcements unavailable.";
    }

    Player* player = GetPlayer(slot);
    Ped* caller = player->mPlayerPed;

    if (!caller || caller->isDead() ||
        player->mWastedOrBusted)
    {
        return "You cannot request reinforcements right now.";
    }

    Gang* gang = caller->mpGang;

    if (!gang || !gang->mUsed)
    {
        return "Join a gang before requesting reinforcements.";
    }

        // Experimental faction fleet allocation.
    int factionIndex = -1;

    for (int i = 0; i < kGangTestFactionCount; ++i)
    {
        if (memcmp(gang->mName, kGangTestFactions[i], 4) == 0)
        {
            factionIndex = i;
            break;
        }
    }

    if (factionIndex < 0)
    {
        return "This faction has no vehicle service.";
    }

    const bool patrolCar =
    kind == GangVehicleKind::PatrolCar;

const int requestedPassengers =
    patrolCar ? 1 : kGangTestMaxPassengers;

const int firstRecord =
    factionIndex * kGangTestCarsPerFaction +
    (patrolCar ? kGangTestVansPerFaction : 0);

const int recordCount =
    patrolCar
        ? kGangTestPatrolsPerFaction
        : kGangTestVansPerFaction;

    int recordIndex = -1;

    for (int i = 0; i < recordCount; ++i)
    {
        const int index = firstRecord + i;

        if (gGangTestCarRecords[index].generation !=
            GameGeneration())
        {
            recordIndex = index;
            break;
        }
    }

    if (recordIndex < 0)
    {
        return patrolCar
    ? "Your faction has reached its patrol car limit."
    : "Your faction has reached its van limit.";
    }

    GangTestCarRecord& record =
        gGangTestCarRecords[recordIndex];

    if (!PortRoomForPeds(1 + requestedPassengers,
                    false, "a gang vehicle crew"))
    {
        return "No room for additional gang members.";
    }

    if (!gCarManager_6C->CanAllocateCarOfKind(
            car_kind::mission_car_8))
    {
        return "No vehicles available.";
    }

    if (!gGtx_0x106C)
{
    return "Vehicle style unavailable.";
}

const int vanCandidates[] =
{
    memcmp(gang->mName, "loon", 4) == 0
        ? car_model_enum::ISETLIMO
        : -1,

    car_model_enum::VAN,
    car_model_enum::bank_van,
    car_model_enum::TVVAN,
    car_model_enum::SWATVAN
};

const int patrolCandidates[] =
{
    static_cast<int>(gang->mGangCarModel),
    car_model_enum::MERC,
    car_model_enum::BUICK
};

const int* candidates =
    patrolCar ? patrolCandidates : vanCandidates;

const int candidateCount =
    patrolCar
        ? sizeof(patrolCandidates) / sizeof(patrolCandidates[0])
        : sizeof(vanCandidates) / sizeof(vanCandidates[0]);

int model = -1;
int bestCapacity = 0;

for (int i = 0; i < candidateCount; ++i)
{
    const int candidate = candidates[i];

    if (candidate < 0 ||
        candidate > 255 ||
        !gGtx_0x106C->does_car_exist((u8)candidate))
    {
        continue;
    }

    const int capacity =
        gGtx_0x106C->get_car_info_5AA3B0(
            (u8)candidate)->passengers;

    printf("gang vehicle: model %d supports %d passengers\n",
           candidate, capacity);

    if (capacity > bestCapacity)
    {
        model = candidate;
        bestCapacity = capacity;
    }

    if (capacity >= requestedPassengers)
    {
        break;
    }
}

if (model < 0)
{
    return patrolCar
        ? "No suitable patrol car available."
        : "No suitable van available.";
}

    // Locate the road network near the requesting player.
    u8 x = caller->get_cam_x().ToUInt8();
    u8 y = caller->get_cam_y().ToUInt8();
    u8 z = caller->get_cam_z().ToUInt8();

    if (!gPathFinder->FindNearbyTileMatchingSlopeType(
            ROAD, &x, &y, &z, true) || z == 0)
    {
        return "No suitable road nearby.";
    }

    if (!gMap_0x370->GetBlock(x, y, z - 1))
    {
        return "No valid road block nearby.";
    }

    Car* car = gCarManager_6C->SpawnCarAtRoadDirection(
        model, x, y, z);

    if (!car)
    {
        return "No clear route for reinforcements.";
    }

    car->IncrementCarStats(car_kind::mission_car_8);

    record = GangTestCarRecord{};
    record.generation = GameGeneration();
    record.carId = (u32)car->mCarId;

    gGangTestCarSelections[slot] =
    {
        GameGeneration(),
        recordIndex
    };

    // Common faction configuration for independent crew.
    auto configureCrew = [gang](Ped* ped)
    {
        ped->SetPedType(ped_type::special_ped_4);
        ped->SetPedClass(ped_class::gang_member_1);

        ped->mpGang = gang;
        ped->set_remap(gang->mRemap);
        ped->mGraphicType = ped_graphic_type::character_1;

        ped->set_health(100);
        ped->ForceWeapon(weapon_type::smg);

        ped->mThreatSearch =
            threat_search_enum::line_of_sight_1;

        ped->mThreatReaction =
            threat_reaction_enum::react_as_normal_2;
    };

    // Independent driver.
    Ped* driver = gPedManager->AllocatePed();

    if (!driver)
    {
        return "Unable to allocate gang driver.";
    }

    configureCrew(driver);

    driver->set_occupation(
        ped_ocupation_enum::gang_driver_42);

        driver->SpawnPedInCar(car);
        record.driverId = (int)driver->get_id();

    driver->SetObjective(
        objectives_enum::patrol_in_car_43);

    // Independent passengers.
int crewCount = 1;

const int capacity = car->GetMaxPassengers();

for (int i = 0;
     i < capacity && i < requestedPassengers;
     ++i)
{
    Ped* passenger = gPedManager->AllocatePed();

    if (!passenger)
    {
        break;
    }

    configureCrew(passenger);

    passenger->set_occupation(
        ped_ocupation_enum::armed_gang_member_19);

    passenger->SetObjective(
        objectives_enum::no_obj_0);

    passenger->EnterCarAsPassenger(car);

        record.passengers[i].id =
        (int)passenger->get_id();

    ++crewCount;

    printf("gang vehicle: passenger %d assigned to car %u\n",
           (int)passenger->get_id(),
           (unsigned)car->mCarId);
}


    car->AttachGangIcon(gang->mArrowColour);

    if (gang->mGangCarRemap > -1)
    {
        car->SetCarRemap(gang->mGangCarRemap);
    }

    printf("gang vehicle: %.4s dispatched with %d crew "
           "at (%.2f, %.2f, %.2f)\n",
           gang->mName,
           crewCount,
           car->mCarSprite->mXy.x.ToFloat(),
           car->mCarSprite->mXy.y.ToFloat(),
           car->mCarSprite->mZpos.ToFloat());

           if (spawnedCrew)
    {
        *spawnedCrew = crewCount;
    }
    return "Gang vehicle dispatched. Crew: " +
           std::to_string(crewCount);
}
    std::string net::engine::GangTestCarStatus(
        int slot, GangCarAction action)
{
    if (slot < 0 || slot >= MAX_PLAYERS ||
        !SlotInGame(slot))
    {
        return "Invalid player slot.";
    }

        // Report the entire experimental fleet.
    if (action == GangCarAction::Locate)
    {
        for (int i = 0; i < kGangTestFleetSize; ++i)
        {
            const GangTestCarRecord& unit =
                gGangTestCarRecords[i];

            if (unit.generation != GameGeneration())
            {
                continue;
            }

            int alive = 0;
            int aboard = 0;

            auto countCrew = [&](int id)
            {
                if (!id)
                {
                    return;
                }

                Ped* member = gPedManager->PedById(id);

                if (member && !member->isDead())
                {
                    ++alive;

                    if (member->mCar &&
                        (u32)member->mCar->mCarId == unit.carId)
                    {
                        ++aboard;
                    }
                }
            };

            countCrew(unit.driverId);

            for (const GangTestPassenger& seat : unit.passengers)
            {
                countCrew(seat.id);
            }

            printf("gang fleet: %.4s unit %d, car %u, "
                   "crew alive=%d, aboard=%d\n",
                   kGangTestFactions[i / kGangTestCarsPerFaction],
                   (i % kGangTestCarsPerFaction) + 1,
                   (unsigned)unit.carId,
                   alive,
                   aboard);
        }
    }

    // Individual tracking and control use the last dispatch.
    const GangTestCarSelection& selection =
        gGangTestCarSelections[slot];

    if (selection.generation != GameGeneration() ||
        selection.index < 0 ||
        selection.index >= kGangTestFleetSize)
    {
        return "No test vehicle dispatched.";
    }

    const GangTestCarRecord& record =
        gGangTestCarRecords[selection.index];

    if (record.generation != GameGeneration())
    {
        return "No test vehicle dispatched.";
    }
    for (const GangTestPassenger& seat : record.passengers)
{
    if (!seat.id)
    {
        continue;
    }

    Ped* passenger = gPedManager->PedById(seat.id);

    if (passenger)
    {
        printf("gang passenger: ID %d, dead=%d, car=%u\n",
               seat.id,
               (int)passenger->isDead(),
               passenger->mCar
                   ? (unsigned)passenger->mCar->mCarId
                   : 0u);
    }
    else
    {
        printf("gang passenger: ID %d no longer present\n",
               seat.id);
    }
}
    Ped* driver = gPedManager->PedById(record.driverId);

    if (!driver)
    {
        return "Gang driver no longer exists.";
    }

    if (driver->isDead())
    {
        return "Gang driver is dead.";
    }

    if (!driver->mCar)
    {
        return "Gang driver is on foot.";
    }

    Car* car = driver->mCar;

    if ((u32)car->mCarId != record.carId ||
        car->mDriver != driver)
    {
        return "Gang driver has left the original vehicle.";
    }

    if (!car->mCarSprite)
    {
        return "Gang vehicle has no active sprite.";
    }

    if (action == GangCarAction::Park)
{
    driver->SetObjective(
        objectives_enum::wait_in_car_27);

    printf("gang vehicle: patrol paused\n");
}
else if (action == GangCarAction::Resume)
{
    driver->SetObjective(
        objectives_enum::patrol_in_car_43);

    car->ClearAIHalted();

    printf("gang vehicle: patrol resumed\n");
}
    const float x = car->mCarSprite->mXy.x.ToFloat();
    const float y = car->mCarSprite->mXy.y.ToFloat();
    const float z = car->mCarSprite->mZpos.ToFloat();

    Ped* caller = GetPlayer(slot)->mPlayerPed;

    const float dx = x - caller->get_cam_x().ToFloat();
    const float dy = y - caller->get_cam_y().ToFloat();

    char message[180];

    snprintf(message, sizeof(message),
             "Car %u at (%.2f, %.2f, %.2f). "
             "Offset from you: (%+.1f, %+.1f)",
             (unsigned)record.carId,
             x, y, z, dx, dy);

    printf("gang vehicle tracking: %s\n", message);

    return message;
}
void net::engine::MaintainGangTestCars()
{
    if (!GangWarfareEnabled() || !gPedManager)
    {
        return;
    }

    for (GangTestCarRecord& record : gGangTestCarRecords)
    {
        if (record.generation != GameGeneration())
        {
            continue;
        }

        for (GangTestPassenger& seat : record.passengers)
        {
            if (!seat.id || seat.deployed)
            {
                continue;
            }
    // Look for rival gang members while patrolling.
    Ped* patrolDriver =
        gPedManager->PedById(record.driverId);

    if (patrolDriver &&
        !patrolDriver->isDead() &&
        patrolDriver->mpGang &&
        patrolDriver->mpGang->mUsed &&
        patrolDriver->mCar &&
        !InCarTransition(patrolDriver) &&
        patrolDriver->mCar->mDriver == patrolDriver &&
        (u32)patrolDriver->mCar->mCarId == record.carId &&
        !patrolDriver->mCar->IsDespawning() &&
        patrolDriver->mCar->mAI &&
        patrolDriver->get_objective() ==
            objectives_enum::patrol_in_car_43)
    {
            Ped* target =
                patrolDriver->FindGangPatrolTarget();

        if (target &&
            target != patrolDriver &&
            !target->isDead() &&
            target->mpGang &&
            target->mpGang->mUsed &&
            target->mCar != patrolDriver->mCar &&
            memcmp(target->mpGang->mName,
                   patrolDriver->mpGang->mName, 4) != 0)
        {
            patrolDriver->SetObjective2(
                objectives_enum::no_obj_0);

            patrolDriver->SetObjective(
                objectives_enum::kill_char_any_means_19);

            patrolDriver->set_objective_target_ped(target);

            printf("gang vehicle: driver %d pursuing rival %d\n",
                   record.driverId,
                   (int)target->get_id());
        }
    }

            Ped* passenger =
                gPedManager->PedById(seat.id);

            if (!passenger || passenger->isDead())
            {
                seat.deployed = true;
                continue;
            }

            // Wait for the previous exit to finish.
            if (seat.exitOrdered)
            {
                if (!passenger->mCar &&
                    passenger->mGameObject &&
                    !InCarTransition(passenger))
                {
                    if (passenger->get_objective() ==
                        objectives_enum::leave_car_36)
                    {
                        passenger->SetObjective(
                            objectives_enum::no_obj_0);
                    }

                    seat.deployed = true;

                    printf("gang vehicle: passenger %d deployed\n",
                           seat.id);

                    continue;
                }

                break;
            }

            Car* car = passenger->mCar;

            if (!car ||
                (u32)car->mCarId != record.carId)
            {
                seat.deployed = true;
                continue;
            }

            if (car->IsDespawning() ||
                InCarTransition(passenger))
            {
                break;
            }

            Ped* driver =
                gPedManager->PedById(record.driverId);

            // Remain aboard while the driver is driving.
            if (driver &&
                !driver->isDead() &&
                driver->mCar == car &&
                car->mDriver == driver)
            {
                break;
            }

            if (car->GetVelocity() != Fix16(0))
            {
                break;
            }

            StartLeaving(passenger);

            seat.exitOrdered = true;

            printf("gang vehicle: passenger %d ordered to disembark\n",
                   seat.id);

            // One passenger at a time.
            break;
        }
    }
}
void net::engine::ReportGangPhoneTouch(
    int slot, int pedId, int phoneId)
{
    if (!GangWarfareEnabled() ||
        slot < 0 || slot >= MAX_PLAYERS ||
        pedId <= 0 ||
        !FindGangPhone(phoneId))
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

    if (GangGeneratorsRemaining(station->gangName) <= 0)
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
        patrolCar ? 2 : 1 + kGangTestMaxPassengers;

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
           std::to_string(kGangPhoneRecruitCost) +
           " each, up to 2).";
}
std::string net::engine::RecruitPlayerGangFromPhone(
    int slot, int phoneId)
{
    if (!GangWarfareEnabled() ||
        slot < 0 || slot >= MAX_PLAYERS ||
        !SlotInGame(slot))
    {
        return {};
    }

    const GangRecruitmentPhone* station = FindGangPhone(phoneId);

    if (!station || station->spawnZ < 0)
    {
        return {};
    }

    Player* p = GetPlayer(slot);
    Ped* ped = p->mPlayerPed;

    if (ped->isDead() ||
        p->mWastedOrBusted ||
        InCarTransition(ped) ||
        ped->mCar ||
        !ped->mGameObject)
    {
        return {};
    }

    if (!ped->mpGang ||
        memcmp(ped->mpGang->mName, station->gangName, 4) != 0)
    {
        return "Wrong neighbourhood, pal.";
    }
    if (GangGeneratorsRemaining(station->gangName) == 0)
{
    return "Phone service offline. All generators destroyed!";
}

    if (ped->mPedGroup &&
        ped->mPedGroup->mPedLeader != ped)
    {
        return "You must lead your own squad.";
    }

    const int phoneCount = CountGangPhoneFollowers(slot, ped);

    const int totalCount =
        ped->mPedGroup ? ped->mPedGroup->mCount34 : 0;

    if (phoneCount >= kGangPhoneLimit ||
        totalCount >= kGangFollowerLimit)
    {
        return "You've got enough men already.";
    }

    if (p->GetScore() < kGangPhoneRecruitCost)
    {
        return "Come back when you've got the cash.";
    }

    int spawned = 0;

    const Fix16 z = Fix16(station->spawnZ);

    for (int position = 0; position < 4; ++position)
    {
        if (spawned >= 2 ||
            phoneCount + spawned >= kGangPhoneLimit ||
            totalCount + spawned >= kGangFollowerLimit ||
            p->GetScore() < kGangPhoneRecruitCost)
        {
            break;
        }

        const Fix16 x = Fix16(station->spawnX) +
            Fix16((position & 1) ? 3 : 1) / Fix16(4);

        const Fix16 y = Fix16(station->spawnY) +
            Fix16((position & 2) ? 3 : 1) / Fix16(4);

        if (!GangRecruitSpawnClear(x, y, z))
        {
            continue;
        }

        Ped* recruit = gPedManager->SpawnPedAt(
            x, y, z,
            (u8)ped->mRemap,
            Ang16(0));

        if (!recruit)
        {
            break;
        }

        if (!ped->mPedGroup)
        {
            ped->SpawnPedGroupFollowers(0);
        }

        ped->mPedGroup->add_ped_to_end_of_list(recruit);
        recruit->SetupFollower(ped, weapon_type::smg);
        RecordGangPhoneFollower(slot, recruit);

        // Charge only after successful recruitment.
        p->mScores.SetMoney(
            p->GetScore() - kGangPhoneRecruitCost);

        ++spawned;

        printf("gang phone: %s slot %d recruited SMG follower %d\n",
               station->displayName,
               slot, (int)recruit->get_id());
    }

    if (!spawned)
    {
        return "Reinforcements unavailable. Try again shortly.";
    }

    const int cost = spawned * kGangPhoneRecruitCost;

    return std::string(station->displayName) +
           " reinforcement dispatched. Paid $" +
           std::to_string(cost);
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

    if (ped->mPedGroup &&
    ped->mPedGroup->mPedLeader != ped)
{
    return false;
}

const int phoneCount = CountGangPhoneFollowers(slot, ped);

ped->RecruitNearbyPedsWithWeapon(
    kGangStreetLimit + phoneCount,
    Fix16(4),
    weapon_type::pistol);

    return true;
}
bool net::engine::PlayerHornActive(int slot)
{
    if (slot < 0 || slot >= MAX_PLAYERS || !SlotInGame(slot))
    {
        return false;
    }

    Player* p = GetPlayer(slot);
    Ped* ped = p->mPlayerPed;

    return p->mNowSpecial1Pressed &&
           !p->mWastedOrBusted &&
           !ped->isDead() &&
           !InCarTransition(ped) &&
           ped->mCar &&
           ped->mCar->mDriver == ped &&
           ped->mCar->IsEmittingHorn();
}
// (A slot out of the game keeps its last ped pointer, a pedestrian now, as after Player::Disconnect; only
// slots in the game count anywhere in the netcode)

void net::engine::TakeOutOfGame(int slot)
{
    Player* p = GetPlayer(slot);
    if (!p || !p->mInUse)
    {
        return;
    }
    ForgetLooksOfLastGame();
    if (p->mPlayerPed && slot < MAX_PLAYERS && !gRemap[slot])
    {
        gRemap[slot] = (u8)(p->mPlayerPed->mRemap + 1);
    }
    if (Ped* ped = p->mPlayerPed)
    {
        // Out of its car first: the ped walks on as a pedestrian, a local slot's camera follows it, and a car it sat in
        // can be despawned under it (the sound read the freed car through the camera)
        if (ped->mCar && !InCarTransition(ped))
        {
            ForceOutBesideCar(ped, ped->mCar);
        }
    }
    // The pedestrian it leaves keeps only weapons of its own, as its Deallocate frees them into the pool: not the slot's
    // (the slot keeps them, as Player.cpp clears a corpse clone's), nor a car's (a player ped's current weapon while it
    // drives a car that has one: still on the pool's list of used weapons, which loops once it is allocated again), nor
    // one freed already (its car's, emptied as it got out)
    for (Ped* ped : {p->mPlayerPed, p->mAuxPed})
    {
        for (Weapon** held : {ped ? &ped->mSelectedWeapon : NULL, ped ? &ped->mpWeapon : NULL})
        {
            if (!held || !*held)
            {
                continue;
            }
            bool own = (*held)->mpPed == ped && !(*held)->mCar;
            for (int w = 0; own && w < kPlayerWeapons; w++)
            {
                own = p->mWeapons[w] != *held;
            }
            if (!own)
            {
                *held = NULL;
            }
        }
    }
    if (gTagGame.mFugitive == p)
    {
        // "It" to the nearest player, as when "it" dies with no killer (TagGame::UpdateFugitive); else nobody stays
        // "it" for the rest of the round. Alone: the next player in the game's (TagGame::ExecuteGamemodeTick)
        gTagGame.UpdateFugitive(p, NULL);
        gTagGame.mFugitive = gTagGame.mFugitive == p ? NULL : gTagGame.mFugitive;
    }
    ForgetKillCams(slot); // a new player in the slot isn't the killer
    p->Disconnect(); // keeps its ped pointer, as the game does: the HUD and camera of a local slot use it
}

// No client in this slot at the game's start: the ped the map script made goes, not a pedestrian in a player's look
// standing at a spawn (PutInGame makes a new one). The slot keeps the pointer, as once a departed player's ped despawns:
// the HUD of the server's own slot reads it
void net::engine::NeverInGame(int slot)
{
    TakeOutOfGame(slot);
    Player* p = GetPlayer(slot);
    Ped* ped = p ? p->mPlayerPed : NULL;
    if (ped && ped->IsActive() && !ped->mCar)
    {
        ped->Deallocate();
    }
}

// A death's or an arrest's countdown over, the player's part, as Player::Wasted and Player::Busted end it: else one
// caught counting down stays "wasted" with its ped alive (it no longer dies, so the countdown never runs): it can't
// attack, its deaths no longer count, and its camera stays on the corpse it left
void net::engine::EndDeath(Player* p)
{
    if (!p->mWastedOrBusted && !p->mAuxPed)
    {
        return;
    }
    p->ClearKFWeapon();
    p->mCameraMode = 0;
    p->mGameCamera.SetSmoothFollow();
    if (p->mAuxPed)
    {
        p->mAuxPed->Deallocate();
        p->mAuxPed = NULL;
    }
    p->mAuxCamActive = false;
    p->mWastedOrBusted = false;
    p->mBusted = false;
    p->mAuxPedDying = false;
    p->mDeathCountdown = 0;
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
void net::engine::PutInGame(int slot, bool freshScore)
{
    Player* p = GetPlayer(slot);
gmp_map_zone* zone;

if (GangWarfareEnabled() && p && p->mInUse && p->mPlayerPed)
{
    zone = gMap_0x370->GetNextGangRestartZone(
        p->mPlayerPed->mpGang);
}
else
{
    zone = gMap_0x370->GetNextZoneOfTypeRoundRobin(0x10);
}
    if (!p || !zone)
    {
        return;
    }
    if (freshScore)
    {
        // A new player: nothing of the slot's last one, who may have left with a score, deaths, "it" time or armour
        FreshScores(slot);
        p->ClearPowerUps(); // the timers only: a fresh ped, or one the respawn's reset made plain
    }
    if (p->mInUse && p->mPlayerPed)
    {
        // Still in: a fresh start where the others respawn, as the game's death and respawn over at once. The game
        // respawns a ped no car holds (a car's blast kills its driver and clears it, Car::KillContainedPeds): a car
        // kept it as its driver. Only the car lets go: getting out already, it has its char (another would stay in
        // the collision grid). The reset its respawn ends with: else a ped falling or knocked down stays
        // immobilized for good, its walk and its death only stored (ChangeNextPedState1)
        Ped* ped = p->mPlayerPed;
        if (Car* car = ped->mCar)
        {
            if (car->mDriver == ped)
            {
                car->ClearDriver(); // its car weapons unloaded too
            }
            if (ped->mEnterCarAsPassenger)
            {
                car->mPassengersList.RemovePed_471240(ped);
            }
        }
        ped->RespawnPed(zone);
        if (ped->mGameObject)
        {
            ped->ResetForPlayerRespawn();
        }
        EndDeath(p);
        if (gPortSpawnKit)
        {
            gPortSpawnKit(p);
        }
        // Its camera there too, not panning over for seconds: until it sees the ped, the ped counts as off screen, and
        // a dead player ped off screen for 200 ticks is freed as a corpse (Ped::PoolUpdate), with the player still
        // pointing at it (a crash at its respawn, or once the memory is another ped)
        SnapCamera(p);
        return;
    }
    const Fix16 x = Fix16(zone->mX + zone->mW / 2), y = Fix16(zone->mY + zone->mH / 2);
    const Fix16 z = gMap_0x370->FindGroundZForCoord(x, y);
    ForgetLooksOfLastGame();
    const u8 remap = slot < MAX_PLAYERS && gRemap[slot] ? (u8)(gRemap[slot] - 1) : 0;
    Ped* ped = gPedManager->SpawnPedAt(x, y, z, remap, Ang16((s16)0, (u8)0));
    if (!ped)
    {
        return;
    }
    ped->SetPedType(ped_type::player_2);
    ped->set_health(100);
    // Player::InitPlayerPed, without new weapons
    p->mWastedOrBusted = 0;
    p->mBusted = 0;
    p->mAuxPedDying = 0;
    p->mDeathCountdown = 0;
    p->mPlayerPed = ped;
    p->mAuxPed = NULL;
    p->mTrafficSpawnCounter = 0;
    p->mTrafficSpawnThreshold = 1000;
    ped->SetPlayer(p, 0);
    p->mCameraMode = 0;
    p->mTurnSpeed = Ang16(0); // a jump's turn (Player::HandleControls): kAngZero_6FE754 and kJumpTurnAccel * 2 + kAng3
    p->mTurnAccel = Ang16(20);
    p->mMoveDirection = Fix16(0);
    p->mJumping = false; // as Player::InitializePlayerState: else a ped that left in the air turns as if jumping
    // Its own weapons; its car's weapons stay its car's, which may be gone by now (one that left getting out kept them)
    for (int w = 0; w < weapon_type::car_bomb; w++)
    {
        if (Weapon* weapon = p->mWeapons[w])
        {
            weapon->set_pPed(ped);
            weapon->mAmmo = freshScore ? 0 : weapon->mAmmo; // a player back after a drop keeps its ammo
        }
    }
    p->ClearCarWeapons();
    p->mCurrWeaponIdx = -1;
    p->mSavedPedWeaponIdx = -1;
    p->mSavedCarWeaponIdx = 27;
    ped->mGraphicType = ped_graphic_type::character_1;
    p->set_in_use(1);
    ped->RespawnPed(zone); // a free spot in the zone, health, a moment of invulnerability
    SnapCamera(p);
    // As Player::InitializePlayerState: else the aux camera of a death the slot left in stays on, following the old ped
    // (a pedestrian, or another ped once freed), and the traffic spawner reads that ped's car
    p->mAuxGameCamera.UpdateFollowPedCamera(ped);
    p->mAuxGameCamera.CommitPendingTarget();
    p->mAuxCamActive = false;
    if (gPortSpawnKit)
    {
        gPortSpawnKit(p);
    }
}

// For a slot that joins and every slot of a new game, not only at a round's start: else the server's players have
// the multiplier 0 through the warmup
void net::engine::ResetHudScores(Player* p)
{
    // Gang Warfare players begin each fresh round with recruitment funds.
    p->mScores.SetMoney(GangWarfareEnabled() ? 1000 : 0);
    p->mScores.mMultiplayerFrags.SetValueClamped(0);
    p->mMultipliers.SetValueClamped(1);
}

void net::engine::FreshScores(int slot)
{
    if (slot < MAX_PLAYERS) // the game session's tally outlives a game: the last round's frags otherwise
    {
        gGameSession.mFragsList[slot] = 0;
        gGameSession.mPointsList[slot] = 0;
        gTagGame.mItTimeSecs[slot] = 0; // a tag game's score
        ResetDeaths(slot);
    }
    if (Player* p = GetPlayer(slot))
    {
        ResetHudScores(p);
    }
}
