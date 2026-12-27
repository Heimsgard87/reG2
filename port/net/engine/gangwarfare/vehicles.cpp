// Independent faction vehicle patrols and reinforcements.
#include "vehicles.hpp"
#include "../internal.hpp"
#include "port/src/net_hooks.hpp"
#include "Source/Char_Pool.hpp"
#include "Source/Game.hpp"
#include "Source/Ped.hpp"
#include "Source/Player.hpp"
#include "Source/Weapon.hpp"
#include "Source/sprite.hpp"
#include "Source/Car.hpp"
#include "Source/map_0x370.hpp"
#include "Source/ped_graphic_type.hpp"
#include <string.h>
#include "Gang.hpp"
#include "Source/PathFinder.hpp"
#include "Source/gtx_0x106C.hpp"
#include "Source/ped_class.hpp"

namespace
{
using net::engine::gangwarfare::kGangTestMaxPassengers;

struct GangTestPassenger
{
    int id = 0;
    bool exitOrdered = false;
    bool deployed = false;
};

struct GangTestCarRecord
{
    int generation = -1;
    int driverId = 0;
    u32 carId = 0;
    long long retireAfterUs = 0;

    bool parked = false;
    bool recovering = false;
    u32 otherCarId = 0;
    int attempts = 0;
    long long readyUs = 0;
    long long entryUntilUs = 0;

    GangTestPassenger passengers[kGangTestMaxPassengers];
};

constexpr int kGangTestFactionCount = 3;
constexpr int kGangTestVansPerFaction = 3;
constexpr int kGangTestPatrolsPerFaction = 4;

constexpr int kGangTestCarsPerFaction = kGangTestVansPerFaction + kGangTestPatrolsPerFaction;

constexpr int kGangTestFleetSize = kGangTestFactionCount * kGangTestCarsPerFaction;

struct FleetStyle
{
    const char* name;
    int patrolModel;
    u8 remap;
    u8 icon;
};

// Downtown patrol models and fallback paint and icons for all service vehicles.
constexpr FleetStyle kGangTestFactions[kGangTestFactionCount] = {
    {"zaib", car_model_enum::VTYPE, 2, 3},
    {"loon", car_model_enum::ISETTA, 16, 1},
    {"yaku", car_model_enum::MIURA, 15, 2},
};

GangTestCarRecord gGangTestCarRecords[kGangTestFleetSize];

struct GangTestCarSelection
{
    int generation = -1;
    int index = -1;
};

GangTestCarSelection gGangTestCarSelections[MAX_PLAYERS];

// Distance only protects nearby players. An occupied patrol never times out.
bool EmptyAndAwayFromPlayers(Car* car)
{
    if (car->mDriver || car->mPassengersList.mpFirstPed || !car->mCarSprite || car->IsVisibleToAnyPlayer())
    {
        return false;
    }
    for (int slot = 0; slot < MAX_PLAYERS; ++slot)
    {
        Ped* ped = net::engine::InGamePed(slot);
        if (ped && (ped->mCar == car || ped->mTargetToEnter == car || ped->mTargetObjectiveCar == car ||
                    net::engine::Near(car->mCarSprite, ped->get_cam_x().mValue, ped->get_cam_y().mValue,
                                      Fix16(32).mValue + 1)))
        {
            return false;
        }
    }
    return true;
}

Car* FleetCar(u32 id)
{
    Car* car = gCar_BC_Pool ? gCar_BC_Pool->mPool.mpPrev : nullptr;
    while (car && (u32)car->mCarId != id)
    {
        car = car->mpNext;
    }
    return car;
}

// Only issue an entry order. Native AI owns movement, doors and seating.
void RecoverDriver(GangTestCarRecord& unit, Ped* driver)
{
    using namespace net::engine;
    if (unit.parked || !driver || driver->isDead() || driver->mPlayer ||
        driver->get_occupation() != ped_ocupation_enum::gang_driver_42)
    {
        return;
    }

    const auto goal = driver->get_objective();
    const auto ai = driver->mInternalObjective;
    const bool fighting = driver->mInternalObjectiveStatus == objective_status::not_finished_0 &&
                          (ai == objectives_enum::kill_char_on_foot_20 ||
                          ai == objectives_enum::kill_char_any_means_19 ||
                          ai == objectives_enum::punch_char_23 || ai == objectives_enum::destroy_car_59);
    const long long now = GameNowUs();
    if (Car* car = driver->mCar)
    {
        unit.readyUs = 0;
        if (car->mDriver != driver || InCarTransition(driver))
        {
            return;
        }
        if ((u32)car->mCarId != unit.carId)
        {
            if (unit.otherCarId != (u32)car->mCarId)
            {
                unit.otherCarId = (u32)car->mCarId;
                printf("gang recovery: driver %d driving %u instead of %u\n",
                       unit.driverId, (unsigned)unit.otherCarId, (unsigned)unit.carId);
            }
            return;
        }
        unit.otherCarId = 0;
        if (driver->mPedState1 != ped_state_1::in_car_10 || !car->mAI || IsWrecked(car) ||
            car->IsDespawning() || car->IsMarkedForDespawn() || car->mDamageLevel >= 3)
        {
            return;
        }
        unit.attempts = 0;
        unit.entryUntilUs = 0;
        if (goal == objectives_enum::patrol_in_car_43)
        {
            unit.recovering = false;
            return;
        }
        if (unit.recovering && !fighting &&
            (goal == objectives_enum::no_obj_0 || goal == objectives_enum::enter_car_as_driver_35 ||
             goal == objectives_enum::wait_in_car_27))
        {
            driver->SetObjective(objectives_enum::patrol_in_car_43);
            car->ClearAIHalted();
            unit.recovering = false;
            printf("gang recovery: driver %d resumed patrol in %u\n", unit.driverId, (unsigned)unit.carId);
        }
        return;
    }

    if (!driver->mGameObject || AtCarDoor(driver) || driver->mPedState2 == ped_state_2::ped2_at_car_door_17)
    {
        unit.readyUs = 0;
        return;
    }
    if (!unit.recovering)
    {
        printf("gang recovery: driver %d on foot from %u, objective %d, internal %d\n",
               unit.driverId, (unsigned)unit.carId, (int)goal, (int)ai);
        unit.recovering = true;
    }
    Car* car = FleetCar(unit.carId);
    bool available = car && car->mCarSprite && !car->mDriver && !IsWrecked(car) &&
                     !car->IsDespawning() && !car->IsMarkedForDespawn() && car->mDamageLevel < 3 &&
                     car->GetVelocity() == Fix16(0) &&
                     Near(car->mCarSprite, driver->get_cam_x().mValue, driver->get_cam_y().mValue, Fix16(16).mValue);
    for (int i = 0; available && i < MAX_PLAYERS; ++i)
    {
        Ped* player = InGamePed(i);
        if (player && (player->mCar == car || player->mTargetToEnter == car || player->mTargetObjectiveCar == car))
        {
            available = false;
        }
    }

    if (unit.entryUntilUs && goal == objectives_enum::enter_car_as_driver_35 && car && driver->mTargetObjectiveCar == car)
    {
        if (!available || fighting || now >= unit.entryUntilUs)
        {
            driver->SetObjective(objectives_enum::no_obj_0);
            unit.entryUntilUs = 0;
            printf("gang recovery: driver %d stopped approach to %u\n", unit.driverId, (unsigned)unit.carId);
        }
        return;
    }
    unit.entryUntilUs = 0;
    if (!available || fighting || InCarTransition(driver) || unit.attempts >= 3 ||
        (goal != objectives_enum::no_obj_0 && goal != objectives_enum::patrol_in_car_43 &&
         !(goal == objectives_enum::kill_char_any_means_19 && driver->mObjectiveStatus != objective_status::not_finished_0)))
    {
        unit.readyUs = 0;
        return;
    }
    if (!unit.readyUs)
    {
        unit.readyUs = now + 5000000LL;
    }
    else if (now >= unit.readyUs)
    {
        unit.readyUs = 0;
        unit.entryUntilUs = now + 15000000LL;
        ++unit.attempts;
        StartEntering(driver, car, false);
        printf("gang recovery: driver %d returning to %u (attempt %d)\n", unit.driverId, (unsigned)unit.carId, unit.attempts);
    }
}

void RefreshFleet()
{
    using namespace net::engine;
    if (!gCar_BC_Pool || !gGame_0x40)
    {
        return;
    }
    const int generation = GameGeneration();
    const long long now = GameNowUs();
    for (int i = 0; i < kGangTestFleetSize; ++i)
    {
        GangTestCarRecord& unit = gGangTestCarRecords[i];
        if (unit.generation != generation)
        {
            continue;
        }

        Car* car = FleetCar(unit.carId);
        if (!car || IsWrecked(car))
        {
            for (GangTestCarSelection& selection : gGangTestCarSelections)
            {
                if (selection.generation == generation && selection.index == i)
                {
                    selection = GangTestCarSelection {};
                }
            }
            unit = GangTestCarRecord {};
            continue;
        }

        if (car->IsDespawning() || car->IsMarkedForDespawn() || !EmptyAndAwayFromPlayers(car))
        {
            unit.retireAfterUs = 0;
        }
        else if (!unit.retireAfterUs)
        {
            unit.retireAfterUs = now + 30000000LL;
        }
        else if (now >= unit.retireAfterUs && !gGame_0x40->IsCarInAnyPlayerHistory(car))
        {
            // Native pending despawn checks visibility again. Keep the slot until gone.
            car->MarkForDespawn();
            unit.retireAfterUs = 0;
        }
    }
}
} // namespace

bool net::engine::gangwarfare::IsUndamagedPatrolDriver(Ped* ped)
{
    if (!GangWarfareEnabled() || !ped || ped->get_objective() != objectives_enum::patrol_in_car_43 ||
        !ped->mpGang || !ped->mpGang->mUsed || !ped->mCar || ped->mCar->mDriver != ped ||
        ped->mCar->mDamageLevel != 0)
    {
        return false;
    }

    // Only the server registers dispatches. For a snapshot replica, identify
    // this crew role from synchronized fields before predicting a threat exit.
    if (!ped->mPlayer && IsServerPed(ped))
    {
        return ped->GetPedType() == ped_type::special_ped_4 &&
               ped->get_occupation() == ped_ocupation_enum::gang_driver_42;
    }

    for (const GangTestCarRecord& record : gGangTestCarRecords)
    {
        if (record.generation == GameGeneration() && record.driverId == (int)ped->get_id() &&
            record.carId == (u32)ped->mCar->mCarId)
        {
            return true;
        }
    }
    return false;
}

std::string net::engine::SpawnGangTestCar(int slot, int* spawnedCrew, GangVehicleKind kind)
{
    if (spawnedCrew)
    {
        *spawnedCrew = 0;
    }
    if (!GangWarfareEnabled() || slot < 0 || slot >= MAX_PLAYERS || !SlotInGame(slot))
    {
        return "Vehicle reinforcements unavailable.";
    }

    Player* player = GetPlayer(slot);
    Ped* caller = player->mPlayerPed;

    if (!caller || caller->isDead() || player->mWastedOrBusted)
    {
        return "You cannot request reinforcements right now.";
    }

    Gang* gang = caller->mpGang;

    if (!gang || !gang->mUsed)
    {
        return "Join a gang before requesting reinforcements.";
    }

    // Experimental faction fleet allocation.
    int factionIndex = -1;

    for (int i = 0; i < kGangTestFactionCount; ++i)
    {
        if (memcmp(gang->mName, kGangTestFactions[i].name, 4) == 0)
        {
            factionIndex = i;
            break;
        }
    }

    if (factionIndex < 0)
    {
        return "This faction has no vehicle service.";
    }

    const bool patrolCar = kind == GangVehicleKind::PatrolCar;

    const int requestedPassengers = patrolCar ? 1 : kGangTestMaxPassengers;

    const int firstRecord = factionIndex * kGangTestCarsPerFaction + (patrolCar ? kGangTestVansPerFaction : 0);

    const int recordCount = patrolCar ? kGangTestPatrolsPerFaction : kGangTestVansPerFaction;

    RefreshFleet();
    int recordIndex = -1;

    for (int i = 0; i < recordCount; ++i)
    {
        const int index = firstRecord + i;

        if (gGangTestCarRecords[index].generation != GameGeneration())
        {
            recordIndex = index;
            break;
        }
    }

    if (recordIndex < 0)
    {
        return patrolCar ? "Your faction has reached its patrol car limit." : "Your faction has reached its van limit.";
    }

    GangTestCarRecord& record = gGangTestCarRecords[recordIndex];

    if (!PortRoomForPeds(1 + requestedPassengers, false, "a gang vehicle crew"))
    {
        return "No room for additional gang members.";
    }

    if (!gCarManager_6C->CanAllocateCarOfKind(car_kind::mission_car_8))
    {
        return "Shared mission vehicle limit reached.";
    }

    if (!gGtx_0x106C)
    {
        return "Vehicle style unavailable.";
    }

    const int vanCandidates[] = {memcmp(gang->mName, "loon", 4) == 0 ? car_model_enum::ISETLIMO : -1,

                                 car_model_enum::VAN,
                                 car_model_enum::bank_van,
                                 car_model_enum::TVVAN,
                                 car_model_enum::SWATVAN};

    const int patrolCandidates[] = {kGangTestFactions[factionIndex].patrolModel};

    const int* candidates = patrolCar ? patrolCandidates : vanCandidates;

    const int candidateCount =
        patrolCar ? sizeof(patrolCandidates) / sizeof(patrolCandidates[0]) : sizeof(vanCandidates) / sizeof(vanCandidates[0]);

    int model = -1;
    int bestCapacity = 0;

    for (int i = 0; i < candidateCount; ++i)
    {
        const int candidate = candidates[i];

        if (candidate < 0 || candidate > 255 || !gGtx_0x106C->does_car_exist((u8)candidate))
        {
            continue;
        }

        const int capacity = gGtx_0x106C->get_car_info_5AA3B0((u8)candidate)->passengers;

        printf("gang vehicle: model %d supports %d passengers\n", candidate, capacity);

        if (capacity > bestCapacity)
        {
            model = candidate;
            bestCapacity = capacity;
        }

        if (capacity >= requestedPassengers)
        {
            break;
        }
    }

    if (model < 0)
    {
        return patrolCar ? "No suitable patrol car available." : "No suitable van available.";
    }

    // Locate the road network near the requesting player.
    u8 x = caller->get_cam_x().ToUInt8();
    u8 y = caller->get_cam_y().ToUInt8();
    u8 z = caller->get_cam_z().ToUInt8();

    if (!gPathFinder->FindNearbyTileMatchingSlopeType(ROAD, &x, &y, &z, true) || z == 0)
    {
        return "No suitable road nearby.";
    }

    if (!gMap_0x370->GetBlock(x, y, z - 1))
    {
        return "No valid road block nearby.";
    }

    Car* car = gCarManager_6C->SpawnCarAtRoadDirection(model, x, y, z);

    if (!car)
    {
        return "No clear route for reinforcements.";
    }

    car->IncrementCarStats(car_kind::mission_car_8);

    record = GangTestCarRecord {};
    record.generation = GameGeneration();
    record.carId = (u32)car->mCarId;

    gGangTestCarSelections[slot] = {GameGeneration(), recordIndex};

    // Common faction configuration for independent crew.
    auto configureCrew = [gang](Ped* ped)
    {
        ped->SetPedType(ped_type::special_ped_4);
        ped->SetPedClass(ped_class::gang_member_1);

        ped->mpGang = gang;
        ped->set_remap(gang->mRemap);
        ped->mGraphicType = ped_graphic_type::character_1;

        ped->set_health(100);
        ped->ForceWeapon(weapon_type::smg);

        ped->mThreatSearch = threat_search_enum::line_of_sight_1;

        ped->mThreatReaction = threat_reaction_enum::react_as_normal_2;
    };

    // Independent driver.
    Ped* driver = gPedManager->AllocatePed();

    if (!driver)
    {
        car->DespawnSoon();
        return "Unable to allocate gang driver.";
    }

    configureCrew(driver);

    driver->set_occupation(ped_ocupation_enum::gang_driver_42);

    driver->SpawnPedInCar(car);
    record.driverId = (int)driver->get_id();

    driver->SetObjective(objectives_enum::patrol_in_car_43);

    // Independent passengers.
    int crewCount = 1;

    const int capacity = car->GetMaxPassengers();

    for (int i = 0; i < capacity && i < requestedPassengers; ++i)
    {
        Ped* passenger = gPedManager->AllocatePed();

        if (!passenger)
        {
            break;
        }

        configureCrew(passenger);

        passenger->set_occupation(ped_ocupation_enum::armed_gang_member_19);

        passenger->SetObjective(objectives_enum::no_obj_0);

        passenger->EnterCarAsPassenger(car);

        record.passengers[i].id = (int)passenger->get_id();

        ++crewCount;

        printf("gang vehicle: passenger %d assigned to car %u\n", (int)passenger->get_id(), (unsigned)car->mCarId);
    }

    // Match TrafficSpawner, including models without ordinary paint choices.
    const FleetStyle& style = kGangTestFactions[factionIndex];
    const u8 remap = (u8)gang->mGangCarRemap == 0xFF ? style.remap : (u8)gang->mGangCarRemap;
    const u8 icon = gang->mArrowColour >= 1 && gang->mArrowColour <= 7 ? gang->mArrowColour : style.icon;
    car->mCarSprite->SetRemap(remap);
    car->AttachGangIcon(icon);

    printf("gang vehicle: %.4s dispatched with %d crew "
           "at (%.2f, %.2f, %.2f)\n",
           gang->mName,
           crewCount,
           car->mCarSprite->mXy.x.ToFloat(),
           car->mCarSprite->mXy.y.ToFloat(),
           car->mCarSprite->mZpos.ToFloat());

    if (spawnedCrew)
    {
        *spawnedCrew = crewCount;
    }
    return "Gang vehicle dispatched. Crew: " + std::to_string(crewCount);
}
std::string net::engine::GangTestCarStatus(int slot, GangCarAction action)
{
    if (slot < 0 || slot >= MAX_PLAYERS || !SlotInGame(slot))
    {
        return "Invalid player slot.";
    }

    // Report the entire experimental fleet.
    if (action == GangCarAction::Locate)
    {
        for (int i = 0; i < kGangTestFleetSize; ++i)
        {
            const GangTestCarRecord& unit = gGangTestCarRecords[i];

            if (unit.generation != GameGeneration())
            {
                continue;
            }

            int alive = 0;
            int aboard = 0;

            auto countCrew = [&](int id)
            {
                if (!id)
                {
                    return;
                }

                Ped* member = gPedManager->PedById(id);

                if (member && !member->isDead())
                {
                    ++alive;

                    if (member->mCar && (u32)member->mCar->mCarId == unit.carId)
                    {
                        ++aboard;
                    }
                }
            };

            countCrew(unit.driverId);

            for (const GangTestPassenger& seat : unit.passengers)
            {
                countCrew(seat.id);
            }

            printf("gang fleet: %.4s unit %d, car %u, "
                   "crew alive=%d, aboard=%d\n",
                   kGangTestFactions[i / kGangTestCarsPerFaction].name,
                   (i % kGangTestCarsPerFaction) + 1,
                   (unsigned)unit.carId,
                   alive,
                   aboard);
        }
    }

    // Individual tracking and control use the last dispatch.
    const GangTestCarSelection& selection = gGangTestCarSelections[slot];

    if (selection.generation != GameGeneration() || selection.index < 0 || selection.index >= kGangTestFleetSize)
    {
        return "No test vehicle dispatched.";
    }

    GangTestCarRecord& record = gGangTestCarRecords[selection.index];

    if (record.generation != GameGeneration())
    {
        return "No test vehicle dispatched.";
    }
    for (const GangTestPassenger& seat : record.passengers)
    {
        if (!seat.id)
        {
            continue;
        }

        Ped* passenger = gPedManager->PedById(seat.id);

        if (passenger)
        {
            printf("gang passenger: ID %d, dead=%d, car=%u\n",
                   seat.id,
                   (int)passenger->isDead(),
                   passenger->mCar ? (unsigned)passenger->mCar->mCarId : 0u);
        }
        else
        {
            printf("gang passenger: ID %d no longer present\n", seat.id);
        }
    }
    Ped* driver = gPedManager->PedById(record.driverId);

    if (!driver)
    {
        return "Gang driver no longer exists.";
    }

    if (driver->isDead())
    {
        return "Gang driver is dead.";
    }

    if (!driver->mCar)
    {
        return "Gang driver is on foot.";
    }

    Car* car = driver->mCar;

    if ((u32)car->mCarId != record.carId || car->mDriver != driver)
    {
        return "Gang driver has left the original vehicle.";
    }

    if (!car->mCarSprite)
    {
        return "Gang vehicle has no active sprite.";
    }

    if (action == GangCarAction::Park)
    {
        record.parked = true;
        record.recovering = false;
        driver->SetObjective(objectives_enum::wait_in_car_27);

        printf("gang vehicle: patrol paused\n");
    }
    else if (action == GangCarAction::Resume)
    {
        record.parked = false;
        record.recovering = false;
        driver->SetObjective(objectives_enum::patrol_in_car_43);

        car->ClearAIHalted();

        printf("gang vehicle: patrol resumed\n");
    }
    const float x = car->mCarSprite->mXy.x.ToFloat();
    const float y = car->mCarSprite->mXy.y.ToFloat();
    const float z = car->mCarSprite->mZpos.ToFloat();

    Ped* caller = GetPlayer(slot)->mPlayerPed;

    const float dx = x - caller->get_cam_x().ToFloat();
    const float dy = y - caller->get_cam_y().ToFloat();

    char message[180];

    snprintf(message,
             sizeof(message),
             "Car %u at (%.2f, %.2f, %.2f). "
             "Offset from you: (%+.1f, %+.1f)",
             (unsigned)record.carId,
             x,
             y,
             z,
             dx,
             dy);

    printf("gang vehicle tracking: %s\n", message);

    return message;
}
void net::engine::MaintainGangTestCars()
{
    if (!GangWarfareEnabled() || !gPedManager)
    {
        return;
    }

    RefreshFleet();
    for (GangTestCarRecord& record : gGangTestCarRecords)
    {
        if (record.generation != GameGeneration())
        {
            continue;
        }

        // Look for rival gang members while patrolling.
        Ped* patrolDriver = gPedManager->PedById(record.driverId);

        RecoverDriver(record, patrolDriver);
        if (!record.parked && patrolDriver && !patrolDriver->isDead() && patrolDriver->mpGang && patrolDriver->mpGang->mUsed && patrolDriver->mCar &&
            !InCarTransition(patrolDriver) && patrolDriver->mCar->mDriver == patrolDriver &&
            (u32)patrolDriver->mCar->mCarId == record.carId && !patrolDriver->mCar->IsDespawning() && patrolDriver->mCar->mAI &&
            patrolDriver->get_objective() == objectives_enum::patrol_in_car_43)
        {
            Ped* target = patrolDriver->FindGangPatrolTarget();

            if (target && target != patrolDriver && !target->isDead() && target->mpGang && target->mpGang->mUsed &&
                target->mCar != patrolDriver->mCar && memcmp(target->mpGang->mName, patrolDriver->mpGang->mName, 4) != 0)
            {
                patrolDriver->SetObjective2(objectives_enum::no_obj_0);

                patrolDriver->SetObjective(objectives_enum::kill_char_any_means_19);

                patrolDriver->set_objective_target_ped(target);

                printf("gang vehicle: driver %d pursuing rival %d\n", record.driverId, (int)target->get_id());
            }
        }

        for (GangTestPassenger& seat : record.passengers)
        {
            if (!seat.id || seat.deployed)
            {
                continue;
            }

            Ped* passenger = gPedManager->PedById(seat.id);

            if (!passenger || passenger->isDead())
            {
                seat.deployed = true;
                continue;
            }

            // Track each exit independently. The engine handles doors and animation.
            if (seat.exitOrdered)
            {
                if (!passenger->mCar && passenger->mGameObject && !InCarTransition(passenger))
                {
                    if (passenger->get_objective() == objectives_enum::leave_car_36)
                    {
                        passenger->SetObjective(objectives_enum::no_obj_0);
                    }

                    seat.deployed = true;

                    printf("gang vehicle: passenger %d deployed\n", seat.id);
                }
                continue;
            }

            Car* car = passenger->mCar;

            if (!car || (u32)car->mCarId != record.carId)
            {
                seat.deployed = true;
                continue;
            }

            if (car->IsDespawning() || InCarTransition(passenger))
            {
                continue;
            }

            Ped* driver = gPedManager->PedById(record.driverId);

            // Remain aboard while the driver is driving.
            if (driver && !driver->isDead() && driver->mCar == car && car->mDriver == driver)
            {
                break;
            }

            if (car->GetVelocity() != Fix16(0))
            {
                break;
            }

            // EnterCarAsPassenger starts everyone at door 1. Spread their
            // preferences and let FindUsableCarDoor handle obstructions.
            const int doors = car->GetDoorCount();
            if (doors < 1 || doors > 4)
            {
                continue;
            }
            const int index = (int)(&seat - record.passengers);
            const int door = car->mDriver && doors > 1 ? 1 + index % (doors - 1) : (index + 1) % doors;
            StartLeaving(passenger);
            passenger->set_target_car_door((u8)door);
            seat.exitOrdered = true;

        }
    }
}
