#include "missions.hpp"
#include "../internal.hpp"
#include "port/src/net_hooks.hpp"
#include "Source/Car.hpp"
#include "Source/Char_Pool.hpp"
#include "Source/Game.hpp"
#include "Source/Ped.hpp"
#include "Source/Player.hpp"
#include "Source/PathFinder.hpp"
#include "Source/map_0x370.hpp"
#include "Source/gtx_0x106C.hpp"
#include "Source/ped_graphic_type.hpp"
#include "Source/sprite.hpp"

#include <cstdio>

namespace net::engine::gangwarfare
{
namespace
{
constexpr int kContractReward = 10000;
constexpr long long kSecondUs = 1000000LL;
constexpr long long kContractDurationUs = 180 * kSecondUs;
constexpr long long kContractCooldownUs = 120 * kSecondUs;

struct Contract
{
    int generation = -1;
    int ownerId = 0;
    int carId = -1;
    bool active = false;

    long long deadlineUs = 0;
    long long cooldownUntilUs = 0;
};

Contract gContracts[MAX_PLAYERS];

bool ValidSlot(int slot)
{
    return slot >= 0 && slot < MAX_PLAYERS;
}

Contract& GetContract(int slot)
{
    Contract& contract = gContracts[slot];

    if (contract.generation != GameGeneration())
    {
        contract = Contract {};
        contract.generation = GameGeneration();
    }

    return contract;
}

Car* FindContractCar(int id)
{
    if (id < 0 || !gCar_BC_Pool)
    {
        return nullptr;
    }

    for (Car* car = gCar_BC_Pool->mPool.mpPrev; car; car = car->mpNext)
    {
        if (car->mCarId == id)
        {
            return car;
        }
    }

    return nullptr;
}

Ped* ReadyPlayer(int slot)
{
    if (!SlotInGame(slot))
    {
        return nullptr;
    }

    Player* player = GetPlayer(slot);
    Ped* ped = InGamePed(slot);

    if (!player || !ped || ped->isDead() || player->mWastedOrBusted)
    {
        return nullptr;
    }

    return ped;
}

bool PlayerUsingCar(Car* car)
{
    for (int slot = 0; slot < MAX_PLAYERS; ++slot)
    {
        Ped* ped = InGamePed(slot);

        if (ped && (ped->mCar == car || ped->mTargetToEnter == car || ped->mTargetObjectiveCar == car))
        {
            return true;
        }
    }

    return false;
}

void FinishContract(Contract& contract)
{
    contract.active = false;
    contract.cooldownUntilUs = GameNowUs() + kContractCooldownUs;
}

void RetireTarget(Contract& contract)
{
    Car* car = FindContractCar(contract.carId);

    if (!car || !car->mCarSprite || IsWrecked(car))
    {
        contract.carId = -1;
        return;
    }

    if (car->GetCarKind() != car_kind::mission_car_8)
    {
        contract.carId = -1;
        return;
    }

    if (PlayerUsingCar(car) || car->IsDespawning())
    {
        return;
    }

    if (!gCarManager_6C->CanAllocateCarOfKind(
            car_kind::recycled_1))
    {
        return;
    }

    car->ReassignCarStats(car_kind::recycled_1);

    printf("gang mission: car %d returned to ordinary traffic\n",
           contract.carId);

    contract.carId = -1;
}
} // namespace
std::string StartContract(int slot)
{
    if (!GangWarfareEnabled() || !ValidSlot(slot))
    {
        return "Contracts unavailable.";
    }

    Ped* owner = ReadyPlayer(slot);

    if (!owner)
    {
        return "You cannot accept a contract right now.";
    }

    Contract& contract = GetContract(slot);

    if (contract.active)
    {
        return "You already have an active contract.";
    }

    if (contract.carId >= 0)
    {
        return "Previous target is being cleared.";
    }

    if (GameNowUs() < contract.cooldownUntilUs)
    {
        return "No new contracts available yet.";
    }

    if (!gCarManager_6C || !gPedManager || !gPathFinder || !gMap_0x370 || !gGtx_0x106C)
    {
        return "Contract services unavailable.";
    }

    if (!PortRoomForPeds(1, false, "a contract driver") || !gCarManager_6C->CanAllocateCarOfKind(car_kind::mission_car_8))
    {
        return "No contract vehicles available.";
    }

    const int candidates[] = {car_model_enum::MERC, car_model_enum::BUICK};

    int model = -1;

    for (int candidate : candidates)
    {
        if (gGtx_0x106C->does_car_exist((u8)candidate) && CarModelWrecks(candidate))
        {
            model = candidate;
            break;
        }
    }

    if (model < 0)
    {
        return "No suitable target vehicle.";
    }

    u8 x = owner->get_cam_x().ToUInt8();
    u8 y = owner->get_cam_y().ToUInt8();
    u8 z = owner->get_cam_z().ToUInt8();

    if (!gPathFinder->FindNearbyTileMatchingSlopeType(ROAD, &x, &y, &z, true) || z == 0 || !gMap_0x370->GetBlock(x, y, z - 1))
    {
        return "No suitable road for the contract.";
    }

    Car* car = gCarManager_6C->SpawnCarAtRoadDirection(model, x, y, z);

    if (!car)
    {
        return "Unable to dispatch target vehicle.";
    }

    car->IncrementCarStats(car_kind::mission_car_8);

    Ped* driver = gPedManager->AllocatePed();

    if (!driver)
    {
        car->DespawnSoon();
        return "Unable to allocate target driver.";
    }

    driver->SetPedType(ped_type::special_ped_4);
    driver->set_occupation(ped_ocupation_enum::driver);
    driver->mGraphicType = ped_graphic_type::character_1;
    driver->set_health(100);
    driver->SpawnPedInCar(car);

    contract.ownerId = owner->get_id();
    contract.carId = car->mCarId;
    contract.active = true;
    contract.deadlineUs = GameNowUs() + kContractDurationUs;

    printf("gang mission: slot %d accepted target car %d\n", slot, contract.carId);

    return "Interception contract accepted! Reward: $10000";
}

std::string ContractStatus(int slot)
{
    if (!ValidSlot(slot))
    {
        return "Invalid player slot.";
    }

    Contract& contract = GetContract(slot);

    if (!contract.active)
    {
        return "No active contract.";
    }

    Car* car = FindContractCar(contract.carId);

    if (!car || !car->mCarSprite)
    {
        return "Target unavailable.";
    }

    const long long remaining = (contract.deadlineUs - GameNowUs()) / kSecondUs;

    char message[180];

    snprintf(message,
             sizeof(message),
             "Target car %d at (%.2f, %.2f, %.2f). %llds remaining.",
             contract.carId,
             car->mCarSprite->mXy.x.ToFloat(),
             car->mCarSprite->mXy.y.ToFloat(),
             car->mCarSprite->mZpos.ToFloat(),
             remaining > 0 ? remaining : 0);

    return message;
}

std::string CancelContract(int slot)
{
    if (!ValidSlot(slot))
    {
        return "Invalid player slot.";
    }

    Contract& contract = GetContract(slot);

    if (!contract.active)
    {
        return "No active contract.";
    }

    FinishContract(contract);

    return "Contract abandoned.";
}

std::vector<ContractNotice> MaintainContracts()
{
    std::vector<ContractNotice> notices;

    if (!GangWarfareEnabled())
    {
        return notices;
    }

    for (int slot = 0; slot < MAX_PLAYERS; ++slot)
    {
        Contract& contract = GetContract(slot);

        if (!contract.active)
        {
            if (contract.carId >= 0)
            {
                RetireTarget(contract);
            }

            continue;
        }

        Ped* owner = ReadyPlayer(slot);

        if (!owner || (int)owner->get_id() != contract.ownerId)
        {
            FinishContract(contract);
            continue;
        }

        Car* car = FindContractCar(contract.carId);

        if (GameNowUs() >= contract.deadlineUs)
        {
            FinishContract(contract);
            notices.push_back({slot, "Contract expired."});
        }
        else if (!car || !car->mCarSprite)
        {
            FinishContract(contract);
            notices.push_back({slot, "Contract failed: target lost."});
        }
        else if (IsWrecked(car))
        {
            FinishContract(contract);
            contract.carId = -1;

            Player* player = GetPlayer(slot);

            player->mScores.SetMoney(player->GetScore() + kContractReward);

            notices.push_back({slot, "CONTRACT COMPLETE! $10000 paid."});

            printf("gang mission: slot %d completed contract\n", slot);
        }
        else if (car->IsDespawning())
        {
            FinishContract(contract);
            notices.push_back({slot, "Contract failed: target lost."});
        }
        else
        {
            car->CancelDespawn();
        }
    }

    return notices;
}
bool ContractNavigationTarget(int slot, int& x, int& y, int& z)
{
    if (!GangWarfareEnabled() || !ValidSlot(slot))
    {
        return false;
    }

    Contract& contract = GetContract(slot);

    if (!contract.active)
    {
        return false;
    }

    Ped* owner = ReadyPlayer(slot);

    if (!owner || (int)owner->get_id() != contract.ownerId)
    {
        return false;
    }

    Car* car = FindContractCar(contract.carId);

    if (!car || !car->mCarSprite)
    {
        return false;
    }

    x = car->mCarSprite->mXy.x.mValue;
    y = car->mCarSprite->mXy.y.mValue;
    z = car->mCarSprite->mZpos.mValue;

    return true;
}

} // namespace net::engine::gangwarfare