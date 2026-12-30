#pragma once
#include <string>

class Object;

namespace net::engine::gangwarfare
{
bool IsShopDisplay(const Object* object);
bool IsShopDisplay(int model, int ammo, int x, int y, int z);
void MaintainShop(const std::string& map);
std::string VisitShop(int slot, bool eligible, const std::string& faction);
}
