#pragma once

#include <string>
#include <vector>

namespace net::engine::gangwarfare
{
struct ContractNotice
{
    int slot;
    std::string text;
};

std::string StartContract(int slot);
std::string ContractStatus(int slot);
std::string CancelContract(int slot);
std::vector<ContractNotice> MaintainContracts();
bool ContractNavigationTarget(int slot, int& x, int& y, int& z);
} // namespace net::engine::gangwarfare