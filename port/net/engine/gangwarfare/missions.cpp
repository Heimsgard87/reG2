#include "missions.hpp"
#include "../internal.hpp"
#include "port/src/net_hooks.hpp"
#include "Source/Car.hpp"
#include "Source/char.hpp"
#include "Source/Fix16_Rect.hpp"
#include "Source/SpriteGrid.hpp"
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
#include <random>
#include "Source/CarAI.hpp"
#include "Source/Gang.hpp"
#include <map>
#include <string>

namespace net::engine::gangwarfare
{
namespace
{
constexpr long long kSecondUs = 1000000LL;
constexpr long long kContractDurationUs = 180 * kSecondUs;
constexpr long long kContractCooldownUs = 120 * kSecondUs;

struct DropOff
{
    int x = 0, y = 0, z = 0;
    int garage = -1;
};

struct Contract
{
    ContractKind kind = ContractKind::Interception;
    DropOff drop;
    bool returning = false;
    bool handoffBlocked = false;
    int generation = -1;
    int ownerId = 0;
    int carId = -1;
    bool active = false;
    int driverId = -1;
    bool alerted = false;

    Fix16 cruiseSpeed = Fix16(0);
    bool cruiseAggressive = false;
    Fix16 cruiseRunSpeed;
    bool cruiseStayInCar = false;

    long long nextEscapeAttemptUs = 0;

    long long deadlineUs = 0;
    std::string faction;
};

Contract gContracts[MAX_PLAYERS];
std::map<std::string, long long> gFactionCooldowns;
std::vector<int> gRetiringCars;
int gMissionGeneration = -1;

void CheckMissionGeneration()
{
    if (gMissionGeneration != GameGeneration())
    {
        gFactionCooldowns.clear();
        gRetiringCars.clear();
        gMissionGeneration = GameGeneration();
    }
}

long long& GetFactionCooldown(const std::string& faction)
{
    CheckMissionGeneration();
    return gFactionCooldowns[faction];
}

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

void RestoreContractDriver(Contract& contract, Car* car)
{
    if (!contract.alerted)
    {
        return;
    }

    for (Ped* ped = gPedPool->mPool.mpPrev; ped; ped = ped->mpNext)
    {
        if ((int)ped->get_id() != contract.driverId)
        {
            continue;
        }

        ped->mRunSpeed = contract.cruiseRunSpeed;
        ped->mBf21C.bDriveAggressively = contract.cruiseAggressive;
        ped->mBf21C.bStayInCar = contract.cruiseStayInCar;

        if (car && car->mDriver == ped && ped->mCar == car && !ped->isDead())
        {
            ped->ForceDoNothing();
            ped->set_occupation(ped_ocupation_enum::driver);
                        // Restore the original driver's classification.
            car->SetDriverPedType(ped->GetPedType());

            if (car->mAI)
            {
                car->mAI->mRouteIdx = -1;
                car->mAI->mMaxSpeed = contract.cruiseSpeed;
            }

            car->ClearAIHalted();
        }

        break;
    }

    contract.alerted = false;
    contract.nextEscapeAttemptUs = 0;
}

bool AssignEscapeDestination(Ped* driver, Car* car)
{
    static std::mt19937 rng {std::random_device {}()};

    std::uniform_int_distribution<int> coordinate(1, 254);

    constexpr int minDistance = 80;
    constexpr int maxDistance = 150;
    constexpr int maxAttempts = 512;

    const int cx = car->mCarSprite->mXy.x.ToInt();
    const int cy = car->mCarSprite->mXy.y.ToInt();

    for (int attempt = 0; attempt < maxAttempts; ++attempt)
    {
        const int x = coordinate(rng);
        const int y = coordinate(rng);

        const int dx = x - cx;
        const int dy = y - cy;

        const int distanceSquared = dx * dx + dy * dy;

        if (distanceSquared < minDistance * minDistance ||
            distanceSquared > maxDistance * maxDistance)
        {
            continue;
        }

        const Fix16 tx = Fix16(x) + Fix16(1) / Fix16(2);
        const Fix16 ty = Fix16(y) + Fix16(1) / Fix16(2);

        const int z =
            gMap_0x370->FindGroundZForCoord(tx, ty).ToInt();

        if (z < 1 || z > 6)
        {
            continue;
        }

        if (!gMap_0x370->GetBlock(x, y, z - 1) ||
            gMap_0x370->GetBlockTypeAtCoord(
                x, y, z - 1) != ROAD)
        {
            continue;
        }

        // Let the native GTA2 driving objective handle navigation.
        driver->ForceDoNothing();

        driver->SetObjective(
            objectives_enum::goto_area_in_car_14);

        driver->mObjectiveTargetX = tx;
        driver->mObjectiveTargetY = ty;
        driver->mObjectiveTargetZ = Fix16(z);

        car->ClearAIHalted();

        printf(
            "gang mission: target %d driving from "
            "(%d,%d) towards (%d,%d,%d) state %d/%d\n",
            car->mCarId,
            cx,
            cy,
            x,
            y,
            z, (int)driver->mPedState1, (int)driver->mPedState2);

        return true;
    }

    printf(
        "gang mission: target %d could not find "
        "a distant road destination\n",
        car->mCarId);

    return false;
}

void UpdateContractDriver(
    Contract& contract,
    Car* car,
    Ped* owner)
{
    Ped* driver = car->mDriver;

    if (!car->mAI ||
        !driver ||
        driver->isDead() ||
        (int)driver->get_id() != contract.driverId ||
        driver->mCar != car ||
        driver->mGameObject)
    {
        RestoreContractDriver(contract, car);
        return;
    }

    const float dx =
        (car->mCarSprite->mXy.x -
         owner->get_cam_x()).ToFloat();

    const float dy =
        (car->mCarSprite->mXy.y -
         owner->get_cam_y()).ToFloat();

    const float dz =
        (car->mCarSprite->mZpos -
         owner->get_cam_z()).ToFloat();

    const float distanceSquared = dx * dx + dy * dy;

    const long long now = GameNowUs();

    // The target notices the pursuing player.
    if (!contract.alerted &&
        distanceSquared <= 64.0f &&
        dz * dz <= 1.0f)
    {
        contract.cruiseSpeed = car->mAI->mMaxSpeed;
        contract.cruiseRunSpeed = driver->mRunSpeed;

        contract.cruiseAggressive =
            driver->mBf21C.bDriveAggressively;

        contract.cruiseStayInCar =
            driver->mBf21C.bStayInCar;

        contract.alerted = true;

        driver->set_occupation(
            ped_ocupation_enum::dummy);

        driver->mBf21C.bDriveAggressively = true;

        // Use native scripted vehicle recovery behaviour.
        car->SetDriverPedType(ped_type::script_created_5);

        driver->mRunSpeed =
            Fix16::Max(contract.cruiseRunSpeed, Fix16(1));

        printf(
            "gang mission: target %d alerted, cruise state %d/%d\n",
            contract.carId, (int)driver->mPedState1, (int)driver->mPedState2);

        AssignEscapeDestination(driver, car);

        contract.nextEscapeAttemptUs =
            now + kSecondUs;
    }
    else if (contract.alerted &&
             distanceSquared > 900.0f)
    {
        RestoreContractDriver(contract, car);

        printf(
            "gang mission: target %d lost pursuer\n",
            contract.carId);

        return;
    }

    if (!contract.alerted)
    {
        return;
    }

    // Keep the existing speed request.
    driver->mRunSpeed =
        Fix16::Max(contract.cruiseRunSpeed, Fix16(1));

    // Let GTA2 complete the current driving objective.
    if (driver->mObjective ==
            objectives_enum::goto_area_in_car_14 &&
        driver->mObjectiveStatus ==
            objective_status::not_finished_0)
    {
        return;
    }

    // Choose another destination when the objective ends.
    if (now >= contract.nextEscapeAttemptUs)
    {
        contract.nextEscapeAttemptUs =
            now + kSecondUs;

        AssignEscapeDestination(driver, car);
    }
}

// Acceptance is phone-only. Aim for the nearest road to the caller
// instead of asking a car to reach a wall-mounted phone.
bool FindDropOff(Ped* owner, DropOff& drop)
{
    const int cx = owner->get_cam_x().ToInt(), cy = owner->get_cam_y().ToInt();
    const int cz = owner->get_cam_z().ToInt();
    int best = 0;
    for (int dx = -12; dx <= 12; ++dx)
    {
        for (int dy = -12; dy <= 12; ++dy)
        {
            const int x = cx + dx, y = cy + dy;
            const int distance = dx * dx + dy * dy;
            if (x < 1 || x > 254 || y < 1 || y > 254 || distance > 144)
                continue;
            const int z = gMap_0x370->FindGroundZForCoord(Fix16(x) + Fix16(0.5f), Fix16(y) + Fix16(0.5f)).ToInt();
            if (z < 1 || z > 6 || !gMap_0x370->GetBlock(x, y, z - 1) ||
                gMap_0x370->GetBlockTypeAtCoord(x, y, z - 1) != ROAD)
                continue;
            const int score = distance + 16 * (z - cz) * (z - cz);
            if (!drop.z || score < best)
            {
                drop = {x, y, z};
                best = score;
            }
        }
    }
    return drop.z != 0;
}

bool DrivingTarget(Ped* owner, Car* car)
{
    return car->mDriver == owner && owner->mCar == car &&
           owner->mPedState1 == ped_state_1::in_car_10 && !InCarTransition(owner);
}

bool ParkedAtDropOff(Car* car, const DropOff& drop)
{
    if (drop.garage >= 0)
        return ParkedInDeliveryGarage(drop.garage, car);
    const float dx = car->mCarSprite->mXy.x.ToFloat() - (drop.x + 0.5f);
    const float dy = car->mCarSprite->mXy.y.ToFloat() - (drop.y + 0.5f);
    const float dz = car->mCarSprite->mZpos.ToFloat() - drop.z;
    return dx * dx + dy * dy <= 9.0f && dz >= -0.75f && dz <= 0.75f && car->GetVelocity() == Fix16(0);
}

bool ClearGarageExit(Fix16 x, Fix16 y, Fix16 z)
{
    if (!gMap_0x370 || !gSpriteGrid_1 || gMap_0x370->FindGroundZForCoord(x, y) != z ||
        !gMap_0x370->IsBlockPavementType(x.ToInt(), y.ToInt(), z.ToInt() - 1))
        return false;

    const Fix16 radius(0.25f);
    Fix16_Rect rect;
    rect.mLeft = x - radius;
    rect.mRight = x + radius;
    rect.mTop = y - radius;
    rect.mBottom = y + radius;
    rect.mLowZ = z - radius;
    rect.mHighZ = z + radius;
    return !gSpriteGrid_1->CheckRectForCollisions(&rect, false, sprite_types_enum::none_0, nullptr) &&
           (!gSpriteGrid_2 || !gSpriteGrid_2->CheckRectForCollisions(&rect, false, sprite_types_enum::none_0, nullptr));
}

// Called only for a stopped contract car with its owner at the wheel.
// Reserve every exit before changing seats. ForceOutOfCar mutates the passenger list.
bool TryGarageHandoff(Car* car, const DropOff& drop)
{
    constexpr int capacity = 6;
    Ped* occupants[capacity] = {car->mDriver};
    int count = 1;
    for (PedListNode* node = car->mPassengersList.mpFirstPed; node; node = node->mpNext)
    {
        if (count == capacity)
            return false;
        occupants[count++] = node->mCharPed;
    }
    for (int i = 0; i < count; ++i)
    {
        Ped* ped = occupants[i];
        if (!ped || IsSpareDriver(ped) || ped->isDead() || ped->mCar != car || ped->mGameObject ||
            ped->mPedState1 != ped_state_1::in_car_10 || InCarTransition(ped) ||
            bool(ped->mEnterCarAsPassenger) != (i != 0))
            return false;
        for (int j = 0; j < i; ++j)
            if (occupants[j] == ped)
                return false;
    }

    for (Ped* ped = gPedPool->mPool.mpPrev; ped; ped = ped->mpNext)
    {
        if (IsSpareDriver(ped))
            continue;
        if (ped->mCar == car)
        {
            int i = 0;
            while (i < count && occupants[i] != ped)
                ++i;
            if (i == count)
                return false;
        }
        if ((ped->mTargetToEnter == car || ped->mTargetObjectiveCar == car ||
             (ped->mGameObject && ped->mGameObject->mTargetCar == car)) && InCarTransition(ped))
            return false;
    }

    if (!gChar_B4_Pool->mPool.PortRoom(count) || !gSpriteShapePool->mPool.PortRoom(2 * count))
        return false;

    // All three Downtown bays face south. Keep the two driveway tiles clear.
    const Fix16 y(drop.y + 0.5f), z(drop.z);
    Fix16 exits[capacity];
    int found = 0;
    for (int i = 0; i < capacity && found < count; ++i)
    {
        const float offset = 1.5f + i / 2;
        const Fix16 x(drop.x + (i % 2 ? offset : -offset));
        if (ClearGarageExit(x, y, z))
            exits[found++] = x;
    }
    if (found != count)
        return false;

    for (int i = count - 1; i >= 0; --i)
    {
        Ped* ped = occupants[i];
        ForceOutOfCar(ped, exits[i], y, z, Ang16(0));
        if (ped->mTargetToEnter == car)
            ped->mTargetToEnter = nullptr;
    }
    if (car->mDriver || car->mPassengersList.mpFirstPed)
        return false;
    car->LockPermanently();
    car->DespawnSoon();
    return true;
}

void FinishContract(Contract& contract, bool consumed = false)
{
    RestoreContractDriver(contract, FindContractCar(contract.carId));

    contract.active = false;
    // Only cars left in the world need deferred retirement.
    if (contract.kind == ContractKind::Retrieval && contract.carId >= 0)
    {
        if (!consumed)
            gRetiringCars.push_back(contract.carId);
        contract.carId = -1;
    }

    if (!contract.faction.empty() && contract.generation == GameGeneration())
    {
        GetFactionCooldown(contract.faction) = GameNowUs() + kContractCooldownUs;
    }
}

void RetireTarget(int& carId)
{
    Car* car = FindContractCar(carId);

    if (!car || !car->mCarSprite)
    {
        carId = -1;
        return;
    }

    if (car->GetCarKind() != car_kind::mission_car_8)
    {
        carId = -1;
        return;
    }

    if (PlayerUsingCar(car) || car->IsDespawning())
    {
        return;
    }

    if (IsWrecked(car))
    {
        if (car->mWreckCountdown || car->IsBeingCrushed() || car->IsVisibleToAnyPlayer() ||
            !gGame_0x40 || gGame_0x40->IsCarInAnyPlayerHistory(car))
            return;
        if (!car->IsMarkedForDespawn())
            car->MarkForDespawn();
        carId = -1;
        return;
    }

    if (!gCarManager_6C->CanAllocateCarOfKind(car_kind::recycled_1))
    {
        return;
    }

    car->ReassignCarStats(car_kind::recycled_1);

    printf("gang mission: car %d returned to ordinary traffic\n", carId);

    carId = -1;
}
} // namespace

bool RetrievalCanOpen(int garage, Car* car)
{
    if (garage < 0 || !car || !car->mDriver || IsWrecked(car) || car->IsDespawning())
        return false;

    for (int slot = 0; slot < MAX_PLAYERS; ++slot)
    {
        const Contract& job = gContracts[slot];
        if (!job.active || job.generation != GameGeneration() || job.kind != ContractKind::Retrieval ||
            job.drop.garage != garage || job.carId != car->mCarId || GameNowUs() >= job.deadlineUs)
            continue;

        Ped* owner = ReadyPlayer(slot);
        if (owner && (int)owner->get_id() == job.ownerId && owner->mpGang && owner->mpGang->mUsed &&
            job.faction.compare(0, 4, owner->mpGang->mName, 4) == 0 && DrivingTarget(owner, car))
            return true;
    }
    return false;
}

void ReleaseContractSlot(int slot)
{
    if (!GangWarfareEnabled() || MapChangePending() || !ValidSlot(slot))
    {
        return;
    }

    CheckMissionGeneration();
    Contract& contract = GetContract(slot);
    if (contract.active)
    {
        const int targetId = contract.carId;
        FinishContract(contract);
        printf("gang mission: slot %d released target car %d without payout\n", slot, targetId);
    }

    // An occupied car may outlive its owner. Retry independently of the next slot occupant.
    if (contract.carId >= 0)
    {
        gRetiringCars.push_back(contract.carId);
    }
    contract = Contract {};
}

void EndContractRound()
{
    for (int slot = 0; slot < MAX_PLAYERS; ++slot)
    {
        ReleaseContractSlot(slot);
    }
    gFactionCooldowns.clear();
}

bool IsEvadingContractCar(const Car* car)
{
    if (!car || !car->mDriver || !car->mpChaseTask || !GangWarfareEnabled())
    {
        return false;
    }

    for (const Contract& contract : gContracts)
    {
        if (contract.generation == GameGeneration() && contract.active && contract.alerted && contract.carId == car->mCarId &&
            contract.driverId == (int)car->mDriver->get_id())
        {
            return true;
        }
    }

    return false;
}

std::string StartContract(int slot, bool* accepted, ContractKind kind)
{
    if (accepted)
    {
        *accepted = false;
    }
    if (!GangWarfareEnabled() || !ValidSlot(slot))
    {
        return "Contracts unavailable.";
    }

    Ped* owner = ReadyPlayer(slot);

    if (!owner)
    {
        return "You cannot accept a contract right now.";
    }

    if (!owner->mpGang || !owner->mpGang->mUsed)
    {
        return "You must join a gang first.";
    }

    const std::string faction(owner->mpGang->mName, 4);
    Contract& contract = GetContract(slot);

    if (contract.active)
    {
        return "You already have an active contract.";
    }

    if (contract.carId >= 0)
    {
        return "Previous target is being cleared.";
    }

    if (GameNowUs() < GetFactionCooldown(faction))
    {
        return "Your gang has no new contracts yet.";
    }

    if (!gCarManager_6C || !gPedManager || !gPathFinder || !gMap_0x370 || !gGtx_0x106C)
    {
        return "Contract services unavailable.";
    }

    if (!PortRoomForPeds(1, false, "a contract driver") || !gCarManager_6C->CanAllocateCarOfKind(car_kind::mission_car_8))
    {
        return "No contract vehicles available.";
    }

    DropOff drop;
    if (kind == ContractKind::Retrieval)
    {
        drop.garage = FindDeliveryGarage(faction, drop.x, drop.y);
        if (drop.garage >= 0)
            drop.z = 2;
        else if (!FindDropOff(owner, drop))
            return "No delivery road near this phone.";
    }

    const int candidates[] = {car_model_enum::alfa,
                              car_model_enum::amdb4,
                              car_model_enum::bmw,
                              car_model_enum::BUICK,
                              car_model_enum::DART,
                              car_model_enum::EDSEL,
                              car_model_enum::MERC,
                              car_model_enum::MIURA,
                              car_model_enum::MORGAN,
                              car_model_enum::PICKUP,
                              car_model_enum::TBIRD,
                              car_model_enum::TRANCEAM};

    std::vector<int> available;

    for (int candidate : candidates)
    {
        if (gGtx_0x106C->does_car_exist((u8)candidate) && CarModelWrecks(candidate))
        {
            available.push_back(candidate);
        }
    }

    if (available.empty())
    {
        return "No suitable target vehicle.";
    }

    static std::mt19937 rng {std::random_device {}()};

    std::uniform_int_distribution<int> modelChoice(0, (int)available.size() - 1);

    const int model = available[modelChoice(rng)];

    constexpr int kMinDistance = 24;
    constexpr int kMaxDistance = 100;
    constexpr int kSpawnAttempts = 128;

    const int ownerX = owner->get_cam_x().ToInt();
    const int ownerY = owner->get_cam_y().ToInt();

    std::uniform_int_distribution<int> coordinate(1, 254);

    Car* car = nullptr;

    for (int attempt = 0; attempt < kSpawnAttempts; ++attempt)
    {
        const int x = coordinate(rng);
        const int y = coordinate(rng);

        const int dx = x - ownerX;
        const int dy = y - ownerY;
        const int distanceSquared = dx * dx + dy * dy;

        if (distanceSquared < kMinDistance * kMinDistance || distanceSquared > kMaxDistance * kMaxDistance)
        {
            continue;
        }

        const int z = gMap_0x370->FindGroundZForCoord(Fix16(x) + Fix16(1) / Fix16(2), Fix16(y) + Fix16(1) / Fix16(2)).ToInt();

        if (z < 1 || z > 6 || !gMap_0x370->GetBlock(x, y, z - 1))
        {
            continue;
        }

        if (gMap_0x370->GetBlockTypeAtCoord(x, y, z - 1) != ROAD)
        {
            continue;
        }

        car = gCarManager_6C->SpawnCarAtRoadDirection(model, x, y, z);

        if (car)
        {
            printf("gang mission: dispatched model %d at (%d,%d,%d)\n", model, x, y, z);
            break;
        }
    }

    if (!car)
    {
        return "Unable to dispatch target vehicle.";
    }

    car->IncrementCarStats(car_kind::mission_car_8);
    car->AssignRandomRemap();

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
    // SpawnPedInCar sets state 1 only. Resolve the fresh ped's empty
    // internal objective once, now that it owns a car (native drive mode).
    driver->SetStatesForObjective(false);

    contract.kind = kind;
    contract.drop = drop;
    contract.returning = false;
    contract.handoffBlocked = false;
    contract.ownerId = owner->get_id();
    contract.driverId = driver->get_id();
    contract.alerted = false;
    contract.carId = car->mCarId;
    contract.faction = faction;
    contract.active = true;
    contract.deadlineUs = GameNowUs() + kContractDurationUs;

    printf("gang mission: slot %d accepted target car %d\n", slot, contract.carId);

    if (accepted)
    {
        *accepted = true;
    }

    if (kind == ContractKind::Retrieval)
    {
        if (drop.garage >= 0)
            return "Steal the marked car and park inside your garage. 180s. $" + std::to_string(kRetrievalReward);
        return "Steal the marked car and park it at HQ. 180s. $" + std::to_string(kRetrievalReward);
    }

    return "Interception contract accepted! Reward: $" + std::to_string(kContractReward);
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

    if (contract.kind == ContractKind::Retrieval && contract.returning)
    {
        const char* instruction = contract.drop.garage >= 0 ? "Stop fully inside your garage. " : "Park the marked car at HQ. ";
        return instruction + std::to_string(remaining > 0 ? remaining : 0) + "s remaining.";
    }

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

    CheckMissionGeneration();
    for (auto it = gRetiringCars.begin(); it != gRetiringCars.end();)
    {
        RetireTarget(*it);
        if (*it < 0)
        {
            it = gRetiringCars.erase(it);
        }
        else
        {
            ++it;
        }
    }

    for (int slot = 0; slot < MAX_PLAYERS; ++slot)
    {
        Contract& contract = GetContract(slot);

        if (!contract.active)
        {
            if (contract.carId >= 0)
            {
                RetireTarget(contract.carId);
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
        else if (contract.kind == ContractKind::Retrieval)
        {
            if (!owner->mpGang || !owner->mpGang->mUsed || contract.faction.compare(0, 4, owner->mpGang->mName, 4) != 0)
            {
                FinishContract(contract);
                notices.push_back({slot, "Retrieval cancelled. Gang affiliation changed.", ""});
                continue;
            }
            if (IsWrecked(car) || car->IsDespawning())
            {
                FinishContract(contract);
                notices.push_back({slot, "Retrieval failed. Target vehicle lost.", ""});
                continue;
            }

            car->CancelDespawn();
            UpdateContractDriver(contract, car, owner);
            const bool driving = DrivingTarget(owner, car);
            const bool parked = driving && ParkedAtDropOff(car, contract.drop);
            if (!parked)
                contract.handoffBlocked = false;

            if (parked)
            {
                const bool garage = contract.drop.garage >= 0;
                if (garage && !TryGarageHandoff(car, contract.drop))
                {
                    if (!contract.handoffBlocked)
                        notices.push_back({slot, "Waiting for a safe exit. Keep the car parked.", ""});
                    contract.handoffBlocked = true;
                    continue;
                }
                const char* brief = contract.faction == "loon" ? "gwdell" :
                                    contract.faction == "yaku" ? "gwdely" :
                                    contract.faction == "zaib" ? "gwdelz" : "gwcmpn";
                printf("gang retrieval: slot %d delivered car %d\n", slot, contract.carId);
                FinishContract(contract, garage);
                Player* player = GetPlayer(slot);
                player->mScores.SetMoney(player->GetScore() + kRetrievalReward);
                notices.push_back({slot, "CAR DELIVERED! $" + std::to_string(kRetrievalReward) + " paid.", brief});
            }
            else if (driving != contract.returning)
            {
                contract.returning = driving;
                const char* destination = contract.drop.garage >= 0
                    ? "Follow the arrow. Drive fully inside your garage and stop."
                    : "Got it! Follow the arrow to HQ and stop the car.";
                notices.push_back({slot, driving ? destination : "Get back behind the wheel of the marked car.", ""});
            }
        }
        else if (IsWrecked(car))
        {
            FinishContract(contract);
            contract.carId = -1;

            Player* player = GetPlayer(slot);

            player->mScores.SetMoney(player->GetScore() + kContractReward);

            const char* brief = "gwcmpn";

            if (contract.faction == "zaib")
            {
                brief = "gwcmpz";
            }
            else if (contract.faction == "yaku")
            {
                brief = "gwcmpy";
            }
            else if (contract.faction == "loon")
            {
                brief = "gwcmpl";
            }

            notices.push_back({slot, "CONTRACT COMPLETE! $" + std::to_string(kContractReward) + " paid.", brief});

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
            UpdateContractDriver(contract, car, owner);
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

    if (contract.kind == ContractKind::Retrieval && DrivingTarget(owner, car))
    {
        // Double doors straddle the integer X coordinate. Aim half a block
        // outside the wall so the driver can line up with the entrance.
        x = (Fix16(contract.drop.x) + Fix16(contract.drop.garage >= 0 ? 0 : 0.5f)).mValue;
        y = (Fix16(contract.drop.y) + Fix16(0.5f)).mValue;
        z = Fix16(contract.drop.z).mValue;
        return true;
    }

    x = car->mCarSprite->mXy.x.mValue;
    y = car->mCarSprite->mXy.y.mValue;
    z = car->mCarSprite->mZpos.mValue;

    return true;
}

} // namespace net::engine::gangwarfare