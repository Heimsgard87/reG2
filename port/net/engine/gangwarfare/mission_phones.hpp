#pragma once

namespace net::engine::gangwarfare
{
void ConfigureMissionPhone();
bool MissionPhoneNearby(int slot);
bool NearestPhoneNavigationTarget(
    int slot, int& x, int& y, int& z, bool& contracts);
}