#pragma once

namespace net::engine::gangwarfare
{
void ConfigureMissionPhone();
bool MissionPhoneNearby(int slot);
bool NearestPhoneNavigationTarget(
    int slot, float& x, float& y, int& z, bool& contracts);
}