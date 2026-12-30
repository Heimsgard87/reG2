#pragma once
#include <string>

class Object;
struct STexture;

namespace net::engine::gangwarfare
{
bool IsShopDisplay(const Object* object);
bool IsShopDisplay(int model, int ammo, int x, int y, int z);
STexture* ShopDisplayTexture(const Object* object);
void MaintainShop(const std::string& map);
std::string VisitShop(int slot, bool eligible, const std::string& faction);
}
