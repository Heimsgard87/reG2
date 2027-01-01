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

enum class ContractKind { Interception, Retrieval };
std::string StartContract(int slot, bool* accepted = nullptr, ContractKind kind = ContractKind::Interception);
std::string ContractStatus(int slot);
std::string CancelContract(int slot);
void ReleaseContractSlot(int slot);
void EndContractRound();
std::vector<ContractNotice> MaintainContracts();

bool ContractNavigationTarget(int slot, int& x, int& y, int& z);
bool IsEvadingContractCar(const Car* car);

// The server binds each job to one registered garage or the legacy road drop.
int FindDeliveryGarage(const std::string& faction, int& x, int& y);
bool RetrievalCanOpen(int garage, Car* car);
bool ParkedInDeliveryGarage(int garage, Car* car);

inline constexpr int kContractReward = 10000;
inline constexpr int kRetrievalReward = 15000;
} // namespace net::engine::gangwarfare