#pragma once

#include <string>
#include <vector>

class Car;

namespace net::engine::gangwarfare
{
struct ContractNotice
{
    int slot;
    std::string text;
    std::string briefId;
};

std::string StartContract(int slot, bool* accepted = nullptr);
std::string ContractStatus(int slot);
std::string CancelContract(int slot);
std::vector<ContractNotice> MaintainContracts();

bool ContractNavigationTarget(int slot, int& x, int& y, int& z);
bool IsEvadingContractCar(const Car* car);
bool ShouldReverseContractCar(
    Car* car,
    int obstacleId,
    int obstacleSide,
    int& reverseSteer);

inline constexpr int kContractReward = 10000;
} // namespace net::engine::gangwarfare