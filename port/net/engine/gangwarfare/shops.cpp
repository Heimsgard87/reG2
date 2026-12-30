#include "shops.hpp"
#include "recruitment.hpp"
#include "downtown_shops.hpp"
#include "../internal.hpp"
#include "Source/Object_5C.hpp"
#include "Source/Ped.hpp"
#include "Source/Player.hpp"
#include "Source/Weapon.hpp"
#include "Source/WeaponManager.hpp"
#include "Source/sprite.hpp"
#include "Source/gtx_0x106C.hpp"
#include "Source/TextureCache.hpp"
#include "Source/gbh_graphics.hpp"
#include <cmath>
#include <cstring>
#include <cctype>
#include <cstdio>

namespace net::engine::gangwarfare
{
namespace
{
using downtown::offers;
constexpr int count = sizeof(offers) / sizeof(offers[0]);
// Keep the walkable strip beside the recruitment coins wider than at the armoury.
constexpr float BuyRadiusSquared(const downtown::Offer& item)
{
    return item.recruitGang ? 0.32f * 0.32f : 0.40f * 0.40f;
}

constexpr float resetRadius = 0.75f;
constexpr float hintRadius = 0.85f;

int Fixed(float blocks)
{
    return int(blocks * 16384 + 0.5f);
}

struct Display
{
    Object* object = nullptr;
    int id = -1;
    int retry = 0;
};

struct Visit
{
    bool inside[count] = {};
    int hint = -1;
};

struct ShopState
{
    int generation = -1;
    Display displays[count];
    Visit visits[MAX_PLAYERS];
};
ShopState shop;
}

// The existing pickup snapshot carries the zero-ammo tag to clients.
// Ordinary weapon drops beside a display retain their own ammo.
static const downtown::Offer* FindDisplay(int model, int ammo, int x, int y, int z)
{
    if (ammo != 0 || !GangWarfareEnabled())
    {
        return nullptr;
    }
    for (const auto& item : offers)
    {
        if (model == item.model() && std::abs(x - Fixed(item.x)) <= 16 &&
            std::abs(y - Fixed(item.y)) <= 16 && std::abs(z - Fixed(item.z)) <= 16)
        {
            return &item;
        }
    }
    return nullptr;
}

static const downtown::Offer* FindDisplay(const Object* object)
{
    if (!object || !object->mSprite)
    {
        return nullptr;
    }
    const Sprite* sp = object->mSprite;
    return FindDisplay(object->mModel, object->GetAmmo(), sp->mXy.x.mValue, sp->mXy.y.mValue, sp->mZpos.mValue);
}

bool IsShopDisplay(int model, int ammo, int x, int y, int z)
{
    return FindDisplay(model, ammo, x, y, z) != nullptr;
}

bool IsShopDisplay(const Object* object)
{
    return FindDisplay(object) != nullptr;
}

// Keep each display's original shading and transparent pixels.
static u32 ShopShade(u32 pixel, int tintIndex)
{
    const unsigned r = (pixel >> 16) & 255, g = (pixel >> 8) & 255, b = pixel & 255;
    const unsigned light = (3 * r + 5 * g + 2 * b + 5) / 10;
    // A gentle lift in the midtones, with room left for highlights.
    const unsigned value = light + light * (255 - light) / 512;
    static constexpr unsigned tint[][3] = {
        {89, 219, 128}, // green
        {229, 182, 74}, // amber
        {222, 89, 75},  // red
        {99, 229, 133}, // Loonies green
        {99, 165, 246}, // Yakuza blue
        {204, 213, 222} // Zaibatsu steel
    };
    const auto channel = [=](int i) { return (value * tint[tintIndex][i] + 127) / 255; };
    return (pixel & 0xff000000u) | (channel(0) << 16) | (channel(1) << 8) | channel(2);
}

STexture* ShopDisplayTexture(const Object* object)
{
    if (!GangWarfareEnabled() || !object || !object->mDefinition || !object->mSprite ||
        object->mSprite->GetType() != sprite_types_enum::code_obj1_4)
    {
        return nullptr;
    }
    const auto* item = FindDisplay(object);
    if (!item)
    {
        return nullptr;
    }
    // The weapon selects the artwork. Only the guard coins use it for colour.
    int gang = -1;
    if (!item->recruitGang)
    {
        if (std::strcmp(item->faction, "loonies") == 0)
            gang = 0;
        else if (std::strcmp(item->faction, "yakuza") == 0)
            gang = 1;
        else if (std::strcmp(item->faction, "zaibatsu") == 0)
            gang = 2;
        else
            return nullptr;
    }
    int variant;
    switch (item->weapon)
    {
        case weapon_type::shotgun:     variant = 0; break;
        case weapon_type::smg:
        case weapon_type::silence_smg: variant = 1; break;
        case weapon_type::molotov:
        case weapon_type::grenade:     variant = 2; break;
        default: return nullptr;
    }

    const int index = object->mSprite->mTypeSpriteIdx;
    const int frame = index - object->mDefinition->mBaseSpriteIdx;
    const int frames = object->mDefinition->mNumFrames;
    if (frame < 0 || frame >= frames)
    {
        return nullptr;
    }
    // Style-owned like the port's custom arrows. Build each frame once.
    auto& cache = *gTextureCache_15D8;
    if (cache.mShopPaletteBase < 0 || frames * 3 > cache.kShopSetSize)
    {
        return nullptr;
    }
    auto& set = item->recruitGang ? cache.mRecruitmentCoins : cache.mShopWeapons[gang];
    if (!set.mpTextures)
    {
        set.Alloc(frames, 3, sprite_types_enum::code_obj1_4, palette_types_enum::sprites_2);
    }
    const int slot = frame * 3 + variant;
    if (!set.mpTextures || slot >= set.mTextureCount)
    {
        return nullptr;
    }
    STexture*& texture = set.mpTextures[slot];
    if (texture)
    {
        return texture;
    }

    const auto sprite = gGtx_0x106C->GetSpriteTrueIndex(sprite_types_enum::code_obj1_4, index);
    const auto* data = gGtx_0x106C->get_sprite_index(sprite);
    const auto pal = gGtx_0x106C->GetTruePalette(palette_types_enum::sprites_2, sprite);
    const auto* src = reinterpret_cast<const u32*>(gGtx_0x106C->GetPalData(gGtx_0x106C->get_phys_pal(pal)));
    // The renderer reads one column of a 64-column palette. Index zero stays transparent.
    DWORD* colours = new DWORD[256 * 64]();
    const int tintIndex = item->recruitGang ? variant : 3 + gang;
    for (int i = 1; i < 256; ++i)
    {
        colours[i * 64] = ShopShade(src[i * 64], tintIndex);
    }
    // Never grow the game palette range after the frontend has claimed its IDs.
    const int palette = cache.mShopPaletteBase + (gang + 1) * cache.kShopSetSize + slot;
    pgbh_RegisterPalette(palette, colours);
    delete[] colours;
    texture = pgbh_RegisterTexture(data->mWidth, data->mHeight, data->mpData, palette, 1);
    if (!texture)
    {
        pgbh_FreePalette(palette);
    }
    return texture;
}

void MaintainShop(const std::string& map)
{
    if (shop.generation != GameGeneration())
    {
        shop = {};
        shop.generation = GameGeneration();
    }
    if (!GangWarfareEnabled() || map != downtown::map || !gObject_5C)
    {
        return;
    }
    for (int i = 0; i < count; ++i)
    {
        const auto& item = offers[i];
        Display& display = shop.displays[i];
        Object* obj = display.object;
        if (obj && obj->mId == display.id && !obj->mRemovalState && obj->mModel == item.model() && obj->mSprite)
        {
            if (IsShopDisplay(obj))
            {
                continue;
            }
            obj->Dealloc();
        }
        display.object = nullptr;
        if (display.retry > 0)
        {
            --display.retry;
            continue;
        }
        display.retry = 30;
        if (item.recruitGang && !ObjectModelUsable(item.model()))
        {
            printf("gang shop: missing recruitment model %d\n", item.model());
            continue;
        }
        obj = gObject_5C->NewPhysicsObj(item.model(), Raw(Fixed(item.x)), Raw(Fixed(item.y)), Raw(Fixed(item.z)), Ang16(0));
        if (obj)
        {
            obj->SetParam(0);
            display.object = obj;
            display.id = obj->mId;
        }
        printf("gang shop: %s %s %s at (%.2f, %.2f, %.2f) $%d for %d\n",
               item.faction, item.name, obj ? "created" : "failed", item.x, item.y, item.z, item.price, item.recruitGang ? 1 : item.ammo);
    }
}

std::string VisitShop(int slot, bool eligible, const std::string& faction)
{
    if (slot < 0 || slot >= MAX_PLAYERS)
    {
        return {};
    }
    Visit& visit = shop.visits[slot];
    Ped* ped = eligible && shop.generation == GameGeneration() ? InGamePed(slot) : nullptr;
    Player* player = ped ? GetPlayer(slot) : nullptr;
    if (!player || !ped->mGameObject || ped->isDead() || player->mWastedOrBusted)
    {
        visit = {};
        return {};
    }
    const float x = ped->get_cam_x().ToFloat();
    const float y = ped->get_cam_y().ToFloat();
    const float z = ped->get_cam_z().ToFloat();
    int nearest = -1;
    float best = hintRadius * hintRadius;
    float previous = 100.f;
    for (int i = 0; i < count; ++i)
    {
        const auto& item = offers[i];
        const float dx = x - item.x, dy = y - item.y;
        const float dz = std::abs(z - item.z);
        const float d2 = dx * dx + dy * dy;
        if (d2 > resetRadius * resetRadius || dz > 0.5f)
        {
            visit.inside[i] = false;
        }
        if (!shop.displays[i].object || dz > 0.30f)
        {
            continue;
        }
        if (visit.hint == i)
        {
            previous = d2;
        }
        if (d2 <= best && (faction == item.faction || d2 <= BuyRadiusSquared(item)))
        {
            nearest = i;
            best = d2;
        }
    }
    if (previous > 1.0f)
    {
        visit.hint = -1;
    }
    if (nearest < 0 || visit.inside[nearest] || ped->mCar || InCarTransition(ped))
    {
        return {};
    }
    const auto& item = offers[nearest];
    if (best > BuyRadiusSquared(item))
    {
        // Suppress price flicker at the midpoint. Never delay a real purchase.
        if (visit.hint == nearest || best + 0.08f > previous)
        {
            return {};
        }
        visit.hint = nearest;
        return std::string(item.name) + " $" + std::to_string(item.price);
    }
    visit.hint = nearest;
    visit.inside[nearest] = true;
    if (faction != item.faction)
    {
        std::string owner = item.faction;
        for (char& c : owner)
        {
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        }
        return owner + " ONLY";
    }
    if (player->GetScore() < item.price)
    {
        return "NEED $" + std::to_string(item.price);
    }
    if (item.recruitGang)
    {
        return RecruitFromCoin(slot, item);
    }
    Weapon* gun = player->mWeapons[item.weapon];
    if (!gun || gun->is_infinite_ammo() || gun->get_ammo_clips() + item.ammo > max_ammo_capacity[item.weapon] ||
        !player->AddWeaponWithAmmo(item.weapon, item.ammo))
    {
        return "NOT ENOUGH ROOM";
    }
    player->mScores.SetMoney(player->GetScore() - item.price);
    printf("gang shop: slot %d %s +%d cost %d balance %d\n", slot, item.name, item.ammo, item.price, player->GetScore());
    return std::string(item.name) + " +" + std::to_string(item.ammo);
}
}
