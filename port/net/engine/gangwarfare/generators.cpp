// Faction power generation, protection and restoration.
#include "generators.hpp"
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

namespace
{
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
} // namespace

int net::engine::gangwarfare::GangGeneratorsRemaining(const char* gangName)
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

void net::engine::gangwarfare::ConfigureGangGenerators(const char* gangName)
{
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

    return gangwarfare::GangGeneratorsRemaining(
        reinterpret_cast<const char*>(ped->mpGang->mName));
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
                    gangwarfare::GangGeneratorsRemaining(generator.gangName);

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
            gangwarfare::GangGeneratorsRemaining(generator.gangName);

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
