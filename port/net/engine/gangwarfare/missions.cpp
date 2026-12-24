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

struct Contract
{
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
    long long nextDriveReportUs = 0;
    // Escape progress monitoring.
    long long progressSinceUs = 0;
    long long nextStuckRecoveryUs = 0;

    float progressX = 0.0f;
    float progressY = 0.0f;
    long long blockedSinceUs = 0;
    long long reverseUntilUs = 0;
    long long lastBlockedContactUs = 0;

    int reverseSteer = 0;
    int blockedCarId = -1;
    int recoveryAttempts = 0;

    long long deadlineUs = 0;
    std::string faction;
    long long nextRouteRefreshUs = 0;
};

Contract gContracts[MAX_PLAYERS];
std::map<std::string, long long> gFactionCooldowns;
int gFactionCooldownGeneration = -1;

long long& GetFactionCooldown(const std::string& faction)
{
    if (gFactionCooldownGeneration != GameGeneration())
    {
        gFactionCooldowns.clear();
        gFactionCooldownGeneration = GameGeneration();
    }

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

    contract.progressSinceUs = 0;
    contract.nextStuckRecoveryUs = 0;
    contract.progressX = 0.0f;
    contract.progressY = 0.0f;

    contract.nextEscapeAttemptUs = 0;
    contract.nextRouteRefreshUs = 0;
    contract.blockedSinceUs = 0;
    contract.reverseUntilUs = 0;
    contract.lastBlockedContactUs = 0;
    contract.reverseSteer = 0;
    contract.blockedCarId = -1;
        contract.recoveryAttempts = 0;
}

bool AssignEscapeDestination(Ped* driver, Car* car, Ped* owner)
{
    static std::mt19937 rng {std::random_device {}()};
    std::uniform_int_distribution<int> offset(-30, 30);

    const int cx = car->mCarSprite->mXy.x.ToInt();
    const int cy = car->mCarSprite->mXy.y.ToInt();

    const float px = owner->get_cam_x().ToFloat();
    const float py = owner->get_cam_y().ToFloat();

    const float currentDx = cx - px;
    const float currentDy = cy - py;
    const float currentDistance = currentDx * currentDx + currentDy * currentDy;

    for (int attempt = 0; attempt < 128; ++attempt)
    {
        const int x = cx + offset(rng);
        const int y = cy + offset(rng);

        if (x < 1 || x > 254 || y < 1 || y > 254)
        {
            continue;
        }

        const float dx = x - px;
        const float dy = y - py;

        if (dx * dx + dy * dy < currentDistance + 144.0f)
        {
            continue;
        }

        const Fix16 tx = Fix16(x) + Fix16(1) / Fix16(2);
        const Fix16 ty = Fix16(y) + Fix16(1) / Fix16(2);

        const int z = gMap_0x370->FindGroundZForCoord(tx, ty).ToInt();

        if (z < 1 || z > 6 || !gMap_0x370->GetBlock(x, y, z - 1) || gMap_0x370->GetBlockTypeAtCoord(x, y, z - 1) != ROAD)
        {
            continue;
        }

        driver->ForceDoNothing();

        if (car->mAI)
        {
            car->mAI->mRouteIdx = -1;
        }

        driver->SetObjective(objectives_enum::goto_area_in_car_14);
        driver->mObjectiveTargetX = tx;
        driver->mObjectiveTargetY = ty;
        driver->mObjectiveTargetZ = Fix16(z);

        car->ClearAIHalted();

        printf("gang mission: target %d escaping towards (%d,%d,%d)\n", car->mCarId, x, y, z);

        return true;
    }

    return false;
}
void UpdateContractDriver(Contract& contract, Car* car, Ped* owner)
{
    Ped* driver = car->mDriver;

    if (!car->mAI || !driver || driver->isDead() || (int)driver->get_id() != contract.driverId || driver->mCar != car ||
        driver->mGameObject)
    {
        RestoreContractDriver(contract, car);
        return;
    }

    const float dx = (car->mCarSprite->mXy.x - owner->get_cam_x()).ToFloat();
    const float dy = (car->mCarSprite->mXy.y - owner->get_cam_y()).ToFloat();
    const float dz = (car->mCarSprite->mZpos - owner->get_cam_z()).ToFloat();

    const float distanceSquared = dx * dx + dy * dy;

    if (!contract.alerted && distanceSquared <= 64.0f && dz * dz <= 1.0f)
    {
        contract.cruiseSpeed = car->mAI->mMaxSpeed;
        contract.cruiseRunSpeed = driver->mRunSpeed;
        contract.cruiseAggressive = driver->mBf21C.bDriveAggressively;
        contract.cruiseStayInCar = driver->mBf21C.bStayInCar;
        contract.alerted = true;

        driver->set_occupation(ped_ocupation_enum::dummy);
        driver->mBf21C.bDriveAggressively = true;
        driver->mBf21C.bStayInCar = true;

        printf("gang mission: target %d alerted\n", contract.carId);
    }
    else if (contract.alerted && distanceSquared > 900.0f)
    {
        RestoreContractDriver(contract, car);

        printf("gang mission: target %d lost pursuer\n", contract.carId);
    }

    if (!contract.alerted)
    {
        return;
    }

    driver->mRunSpeed = Fix16::Max(contract.cruiseRunSpeed, Fix16(1));
    if (GameNowUs() >= contract.nextDriveReportUs)
    {
        contract.nextDriveReportUs = GameNowUs() + kSecondUs;

                printf(
            "gang physics: model=%d physics=%d\n",
            (int)car->mCarInfoIdx,
            (int)car->GetCarModelForPhysics());

        printf("gang escape: actual=%.3f max=%.3f requested=%.3f "
               "aggressive=%d task=%d route=%d seeking=%d\n",
               car->GetCarLinearSpeed().ToFloat(),
               car->mAI->mMaxSpeed.ToFloat(),
               driver->mRunSpeed.ToFloat(),
               (int)driver->mBf21C.bDriveAggressively,
               car->mpChaseTask ? 1 : 0,
               car->mAI->mRouteIdx,
               (int)car->mAI->mSeekingRoad);
    }

        const long long now = GameNowUs();

    // Detect a lack of meaningful positional progress.
    constexpr float progressDistance = 1.25f;
    constexpr long long progressTimeoutUs = 3500000;
    constexpr long long recoveryCooldownUs = 5000000;

    const float carX = car->mCarSprite->mXy.x.ToFloat();
    const float carY = car->mCarSprite->mXy.y.ToFloat();

    if (contract.progressSinceUs == 0)
    {
        contract.progressX = carX;
        contract.progressY = carY;
        contract.progressSinceUs = now;
    }

    const float progressDx = carX - contract.progressX;
    const float progressDy = carY - contract.progressY;

    const float progressSquared =
        progressDx * progressDx +
        progressDy * progressDy;

    if (progressSquared >= progressDistance * progressDistance)
    {
        // The driver has moved a meaningful distance.
        contract.progressX = carX;
        contract.progressY = carY;
        contract.progressSinceUs = now;

        if (now >= contract.reverseUntilUs)
        {
            contract.recoveryAttempts = 0;
        }
    }

    // Allow an active reverse manoeuvre to finish.
    if (now < contract.reverseUntilUs)
    {
        return;
    }

    const bool stuck =
        now - contract.progressSinceUs >= progressTimeoutUs &&
        now >= contract.nextStuckRecoveryUs;
            // Emergency recovery from persistent immobilization.
    // Includes buildings and other static geometry.
    if (stuck &&
        car->GetCarLinearSpeed() < Fix16(2) / Fix16(100) &&
        car->mpChaseTask &&
        contract.recoveryAttempts < 2)
    {
        ++contract.recoveryAttempts;

        // Alternate steering between recovery attempts.
        contract.reverseSteer =
            contract.recoveryAttempts == 1 ? 1 : -1;

        contract.reverseUntilUs = now + 600000;

        contract.blockedSinceUs = 0;
        contract.lastBlockedContactUs = 0;
        contract.blockedCarId = -1;

        contract.progressX = carX;
        contract.progressY = carY;
        contract.progressSinceUs = now;

        contract.nextStuckRecoveryUs =
            now + recoveryCooldownUs;

        contract.nextEscapeAttemptUs =
            now + 2 * kSecondUs;

        // Release native road recovery before reversing.
        car->mAI->mSeekingRoad = 0;
        car->mAI->mSeekRoadTurn = 0;
        car->mAI->mBf24.bReversing = false;
        car->mAI->mBf24.bTurning = false;

        car->ClearAIHalted();

        printf(
            "gang mission: target %d emergency reverse "
            "attempt=%d steer=%d at (%.2f, %.2f)\n",
            contract.carId,
            contract.recoveryAttempts,
            contract.reverseSteer,
            carX,
            carY);

        return;
    }
    const bool refreshRoute = contract.nextRouteRefreshUs != 0 && now >= contract.nextRouteRefreshUs;
    if (car->mAI->mSeekingRoad)
    {
        if (stuck && now >= contract.nextEscapeAttemptUs)
        {
            car->mAI->mSeekingRoad = 0;
            car->mAI->mSeekRoadTurn = 0;
            car->mAI->mBf24.bReversing = false;
            car->mAI->mBf24.bTurning = false;

            contract.progressX = carX;
            contract.progressY = carY;
            contract.progressSinceUs = now;

            contract.nextStuckRecoveryUs =
                now + recoveryCooldownUs;

            contract.nextEscapeAttemptUs =
                now + kSecondUs;

            printf(
                "gang mission: target %d road recovery "
                "stalled at (%.2f, %.2f)\n",
                contract.carId,
                carX,
                carY);
        }

        return;
    }

        if (now >= contract.nextEscapeAttemptUs &&
        (stuck ||
         refreshRoute ||
         driver->mObjective != objectives_enum::goto_area_in_car_14 ||
         driver->mObjectiveStatus != objective_status::not_finished_0))
    {
        contract.nextEscapeAttemptUs = now + kSecondUs;

        if (stuck)
        {
            printf(
                "gang mission: target %d insufficient progress "
                "at (%.2f, %.2f), replanning\n",
                contract.carId,
                carX,
                carY);

            contract.nextStuckRecoveryUs =
                now + recoveryCooldownUs;

            contract.progressX = carX;
            contract.progressY = carY;
            contract.progressSinceUs = now;
        }

        if (AssignEscapeDestination(driver, car, owner))
        {
            contract.nextRouteRefreshUs =
                now + 25 * kSecondUs;
        }
    }
}

void FinishContract(Contract& contract)
{
    RestoreContractDriver(contract, FindContractCar(contract.carId));

    contract.active = false;

    if (!contract.faction.empty() && contract.generation == GameGeneration())
    {
        GetFactionCooldown(contract.faction) = GameNowUs() + kContractCooldownUs;
    }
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

    if (!gCarManager_6C->CanAllocateCarOfKind(car_kind::recycled_1))
    {
        return;
    }

    car->ReassignCarStats(car_kind::recycled_1);

    printf("gang mission: car %d returned to ordinary traffic\n", contract.carId);

    contract.carId = -1;
}
} // namespace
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
bool ShouldReverseContractCar(
    Car* car,
    int obstacleId,
    int obstacleSide,
    int& reverseSteer)
{
    reverseSteer = 0;

    if (!IsEvadingContractCar(car) || !car->mAI)
    {
        return false;
    }

    constexpr long long blockedDelayUs = 800000;
    constexpr long long reverseDurationUs = 600000;
    constexpr long long contactGraceUs = 150000;

    const long long now = GameNowUs();

    for (Contract& contract : gContracts)
    {
        if (contract.generation != GameGeneration() ||
            !contract.active ||
            !contract.alerted ||
            contract.carId != car->mCarId ||
            contract.driverId != (int)car->mDriver->get_id())
        {
            continue;
        }

                // Allow an active recovery manoeuvre to finish.
        if (now < contract.reverseUntilUs)
        {
            const long long remainingUs =
                contract.reverseUntilUs - now;

            if (remainingUs <= 450000 &&
                remainingUs > 250000)
            {
                reverseSteer = contract.reverseSteer;
            }
            else
            {
                reverseSteer = 0;
            }

            return true;
        }

        // Leave ordinary native road recovery alone.
        if (car->mAI->mSeekingRoad)
        {
            contract.blockedSinceUs = 0;
            contract.reverseUntilUs = 0;
            contract.lastBlockedContactUs = 0;
            contract.reverseSteer = 0;
            contract.blockedCarId = -1;

            return false;
        }

        // Finished reversing.
        if (contract.reverseUntilUs != 0)
        {
            contract.reverseUntilUs = 0;
            contract.blockedSinceUs = 0;
            contract.lastBlockedContactUs = 0;
            contract.reverseSteer = 0;
            contract.blockedCarId = -1;

            return false;
        }

        // Moving freely again.
        if (car->GetCarLinearSpeed() >= Fix16(4) / Fix16(100))
        {
            contract.blockedSinceUs = 0;
            contract.lastBlockedContactUs = 0;
            contract.blockedCarId = -1;

            return false;
        }

        // Allow brief interruptions in collision contact.
        if (obstacleId < 0)
        {
            if (now - contract.lastBlockedContactUs >
                contactGraceUs)
            {
                contract.blockedSinceUs = 0;
                contract.lastBlockedContactUs = 0;
                contract.blockedCarId = -1;
            }

            return false;
        }

        // A new obstruction starts a new timer.
        if (contract.blockedSinceUs == 0 ||
            contract.blockedCarId != obstacleId ||
            now - contract.lastBlockedContactUs > contactGraceUs)
        {
            contract.blockedSinceUs = now;
            contract.blockedCarId = obstacleId;
        }

        contract.lastBlockedContactUs = now;

        if (now - contract.blockedSinceUs >= blockedDelayUs)
        {
            contract.reverseUntilUs = now + reverseDurationUs;
            contract.blockedSinceUs = 0;

            // Choose a steering input based on obstacle position.
            contract.reverseSteer = obstacleSide;

            // Try a turn even against a centred obstruction.
            if (contract.reverseSteer == 0)
            {
                contract.reverseSteer =
                    (contract.carId & 1) ? 1 : -1;
            }

            // Begin reversing straight before steering.
            reverseSteer = 0;

            printf(
                "gang mission: target %d reversing, "
                "obstacle=%d side=%d plannedSteer=%d\n",
                contract.carId,
                obstacleId,
                obstacleSide,
                contract.reverseSteer);

            return true;
        }

        return false;
    }

    return false;
}
std::string StartContract(int slot, bool* accepted)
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

    x = car->mCarSprite->mXy.x.mValue;
    y = car->mCarSprite->mXy.y.mValue;
    z = car->mCarSprite->mZpos.mValue;

    return true;
}

} // namespace net::engine::gangwarfare