#pragma once
#include "Source/enums.hpp"

namespace net::engine::gangwarfare::downtown
{
constexpr char map[] = "wil-multi.gmp";
struct SpawnPoint
{
    float x, y, z;
};

constexpr SpawnPoint loonieSpawns[] = {
    {69.51f, 18.53f, 3.00f},
    {65.41f, 18.57f, 2.00f},
};

struct Offer
{
    const char* faction;
    const char* name;
    int weapon, ammo, price;
    float x, y, z;
    // Paid followers use the native Instant Gang pickup (228 + InstantGang_12).
    const char* recruitGang = nullptr;
    int spawnX = 0, spawnY = 0;
    const SpawnPoint* points = nullptr;
    int pointCount = 0;
    constexpr int model() const { return recruitGang ? 240 : 200 + weapon; }
};

// Rows run north from the shotgun coin. Keep spacing identical across factions.
constexpr float coinSpacing = 0.75f;
constexpr int loonieSpawnCount = sizeof(loonieSpawns) / sizeof(loonieSpawns[0]);
constexpr Offer offers[] = {
    {"loonies", "SHOTGUN",  weapon_type::shotgun,     15, 200, 64.20f, 21.49f, 2.00f},
    {"loonies", "S-UZI",    weapon_type::silence_smg, 20, 300, 65.05f, 21.19f, 2.00f},
    {"loonies", "GRENADES", weapon_type::grenade,      5, 400, 65.70f, 20.53f, 2.00f},

    // Matching corners with the S-Uzi at the bend and 1.15 blocks per side.
    {"yakuza", "GRENADES", weapon_type::grenade,      5, 400, 49.60f, 179.45f, 2.00f},
    {"yakuza", "S-UZI",    weapon_type::silence_smg, 20, 300, 48.45f, 179.45f, 2.00f},
    {"yakuza", "SHOTGUN",  weapon_type::shotgun,     15, 200, 48.45f, 178.30f, 2.00f},

    {"zaibatsu", "SHOTGUN",  weapon_type::shotgun,     15, 200, 215.44f, 73.37f, 3.00f},
    {"zaibatsu", "S-UZI",    weapon_type::silence_smg, 20, 300, 215.44f, 74.52f, 3.00f},
    {"zaibatsu", "GRENADES", weapon_type::grenade,      5, 400, 216.59f, 74.52f, 3.00f},

    {"loonies", "SHOTGUN GUARD", weapon_type::shotgun,  0, 300, 68.66f, 20.65f,                    3.00f, "loon", 0, 0, loonieSpawns, loonieSpawnCount},
    {"loonies", "SMG GUARD",     weapon_type::smg,      0, 500, 68.66f, 20.65f - coinSpacing,      3.00f, "loon", 0, 0, loonieSpawns, loonieSpawnCount},
    {"loonies", "MOLOTOV GUARD", weapon_type::molotov,  0, 700, 68.66f, 20.65f - 2 * coinSpacing,  3.00f, "loon", 0, 0, loonieSpawns, loonieSpawnCount},

    {"yakuza", "SHOTGUN GUARD", weapon_type::shotgun,  0, 300, 50.49f, 181.87f,                   2.00f, "yaku", 51, 182},
    {"yakuza", "SMG GUARD",     weapon_type::smg,      0, 500, 50.49f, 181.87f - coinSpacing,     2.00f, "yaku", 51, 181},
    {"yakuza", "MOLOTOV GUARD", weapon_type::molotov,  0, 700, 50.49f, 181.87f - 2 * coinSpacing, 2.00f, "yaku", 51, 180},

    {"zaibatsu", "SHOTGUN GUARD", weapon_type::shotgun,  0, 300, 215.45f, 72.47f,                    3.00f, "zaib", 216, 72},
    {"zaibatsu", "SMG GUARD",     weapon_type::smg,      0, 500, 215.45f, 72.47f - coinSpacing,      3.00f, "zaib", 216, 71},
    {"zaibatsu", "MOLOTOV GUARD", weapon_type::molotov,  0, 700, 215.45f, 72.47f - 2 * coinSpacing,  3.00f, "zaib", 216, 70},
};
}
