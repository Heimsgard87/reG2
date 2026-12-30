#pragma once
#include <string>

namespace net::engine::gangwarfare
{
namespace downtown { struct Offer; }
std::string RecruitFromCoin(int slot, const downtown::Offer& item);
void ResetGangRecruitmentRosters();
} // namespace net::engine::gangwarfare
