#pragma once
#include "Source/enums.hpp"

namespace net::engine::gangwarfare::downtown
{
constexpr char map[] = "wil-multi.gmp";
struct Offer
{
    const char* faction;
    const char* name;
    int weapon, ammo, price;
    float x, y, z;
    constexpr int model() const { return 200 + weapon; } // Ped::HandlePickupCollision
};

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
};
}
