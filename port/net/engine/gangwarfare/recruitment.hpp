#pragma once
#include <string>

namespace net::engine::gangwarfare
{
namespace downtown { struct Offer; }
std::string RecruitFromCoin(int slot, const downtown::Offer& item);
bool WaitForHunterCrew(int slot, unsigned tick, unsigned tickMs, bool leaving);
void UpdateHunterCrew(int slot, const char* gangName);
void ReleaseFollowerCrew(int slot, bool leaving);
void MaintainFollowers(int slot, unsigned tick, unsigned tickMs);
void ResetGangRecruitmentRosters();
} // namespace net::engine::gangwarfare
