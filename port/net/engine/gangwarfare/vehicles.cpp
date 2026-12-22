// Independent faction vehicle patrols and reinforcements.
#include "vehicles.hpp"
#include "../internal.hpp"
#include "port/src/net_hooks.hpp"
#include "Source/Char_Pool.hpp"
#include "Source/Game.hpp"
#include "Source/GameSession.hpp"
#include "Source/Ped.hpp"
#include "Source/PedGroup.hpp"
#include "Source/Player.hpp"
#include "Source/TagGame.hpp"
#include "Source/Weapon.hpp"
#include "Source/sprite.hpp"
#include "Source/Car.hpp"
#include "Source/map_0x370.hpp"
#include "Source/ped_graphic_type.hpp"
#include <string.h>
#include "Gang.hpp"
#include "Object_5C.hpp"
#include "Source/SpriteGrid.hpp"
#include "Source/Fix16_Rect.hpp"
#include <unordered_map>
#include "Source/ObjectPool.hpp"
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

    GangTestPassenger passengers[kGangTestMaxPassengers];
};

constexpr int kGangTestFactionCount = 3;
constexpr int kGangTestVansPerFaction = 2;
constexpr int kGangTestPatrolsPerFaction = 2;

constexpr int kGangTestCarsPerFaction =
    kGangTestVansPerFaction +
    kGangTestPatrolsPerFaction;

constexpr int kGangTestFleetSize =
    kGangTestFactionCount * kGangTestCarsPerFaction;

const char* const kGangTestFactions[kGangTestFactionCount] =
{
    "zaib",
    "loon",
    "yaku"
};

GangTestCarRecord gGangTestCarRecords[kGangTestFleetSize];

struct GangTestCarSelection
{
    int generation = -1;
    int index = -1;
};

GangTestCarSelection gGangTestCarSelections[MAX_PLAYERS];
}
std::string net::engine::SpawnGangTestCar(
    int slot,
    int* spawnedCrew,
    GangVehicleKind kind)
{
    if (spawnedCrew)
    {
        *spawnedCrew = 0;
    }
    if (!GangWarfareEnabled() ||
        slot < 0 || slot >= MAX_PLAYERS ||
        !SlotInGame(slot))
    {
        return "Vehicle reinforcements unavailable.";
    }

    Player* player = GetPlayer(slot);
    Ped* caller = player->mPlayerPed;

    if (!caller || caller->isDead() ||
        player->mWastedOrBusted)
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
        if (memcmp(gang->mName, kGangTestFactions[i], 4) == 0)
        {
            factionIndex = i;
            break;
        }
    }

    if (factionIndex < 0)
    {
        return "This faction has no vehicle service.";
    }

    const bool patrolCar =
    kind == GangVehicleKind::PatrolCar;

const int requestedPassengers =
    patrolCar ? 1 : kGangTestMaxPassengers;

const int firstRecord =
    factionIndex * kGangTestCarsPerFaction +
    (patrolCar ? kGangTestVansPerFaction : 0);

const int recordCount =
    patrolCar
        ? kGangTestPatrolsPerFaction
        : kGangTestVansPerFaction;

    int recordIndex = -1;

    for (int i = 0; i < recordCount; ++i)
    {
        const int index = firstRecord + i;

        if (gGangTestCarRecords[index].generation !=
            GameGeneration())
        {
            recordIndex = index;
            break;
        }
    }

    if (recordIndex < 0)
    {
        return patrolCar
    ? "Your faction has reached its patrol car limit."
    : "Your faction has reached its van limit.";
    }

    GangTestCarRecord& record =
        gGangTestCarRecords[recordIndex];

    if (!PortRoomForPeds(1 + requestedPassengers,
                    false, "a gang vehicle crew"))
    {
        return "No room for additional gang members.";
    }

    if (!gCarManager_6C->CanAllocateCarOfKind(
            car_kind::mission_car_8))
    {
        return "No vehicles available.";
    }

    if (!gGtx_0x106C)
{
    return "Vehicle style unavailable.";
}

const int vanCandidates[] =
{
    memcmp(gang->mName, "loon", 4) == 0
        ? car_model_enum::ISETLIMO
        : -1,

    car_model_enum::VAN,
    car_model_enum::bank_van,
    car_model_enum::TVVAN,
    car_model_enum::SWATVAN
};

const int patrolCandidates[] =
{
    static_cast<int>(gang->mGangCarModel),
    car_model_enum::MERC,
    car_model_enum::BUICK
};

const int* candidates =
    patrolCar ? patrolCandidates : vanCandidates;

const int candidateCount =
    patrolCar
        ? sizeof(patrolCandidates) / sizeof(patrolCandidates[0])
        : sizeof(vanCandidates) / sizeof(vanCandidates[0]);

int model = -1;
int bestCapacity = 0;

for (int i = 0; i < candidateCount; ++i)
{
    const int candidate = candidates[i];

    if (candidate < 0 ||
        candidate > 255 ||
        !gGtx_0x106C->does_car_exist((u8)candidate))
    {
        continue;
    }

    const int capacity =
        gGtx_0x106C->get_car_info_5AA3B0(
            (u8)candidate)->passengers;

    printf("gang vehicle: model %d supports %d passengers\n",
           candidate, capacity);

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
    return patrolCar
        ? "No suitable patrol car available."
        : "No suitable van available.";
}

    // Locate the road network near the requesting player.
    u8 x = caller->get_cam_x().ToUInt8();
    u8 y = caller->get_cam_y().ToUInt8();
    u8 z = caller->get_cam_z().ToUInt8();

    if (!gPathFinder->FindNearbyTileMatchingSlopeType(
            ROAD, &x, &y, &z, true) || z == 0)
    {
        return "No suitable road nearby.";
    }

    if (!gMap_0x370->GetBlock(x, y, z - 1))
    {
        return "No valid road block nearby.";
    }

    Car* car = gCarManager_6C->SpawnCarAtRoadDirection(
        model, x, y, z);

    if (!car)
    {
        return "No clear route for reinforcements.";
    }

    car->IncrementCarStats(car_kind::mission_car_8);

    record = GangTestCarRecord{};
    record.generation = GameGeneration();
    record.carId = (u32)car->mCarId;

    gGangTestCarSelections[slot] =
    {
        GameGeneration(),
        recordIndex
    };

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

        ped->mThreatSearch =
            threat_search_enum::line_of_sight_1;

        ped->mThreatReaction =
            threat_reaction_enum::react_as_normal_2;
    };

    // Independent driver.
    Ped* driver = gPedManager->AllocatePed();

    if (!driver)
    {
        return "Unable to allocate gang driver.";
    }

    configureCrew(driver);

    driver->set_occupation(
        ped_ocupation_enum::gang_driver_42);

        driver->SpawnPedInCar(car);
        record.driverId = (int)driver->get_id();

    driver->SetObjective(
        objectives_enum::patrol_in_car_43);

    // Independent passengers.
int crewCount = 1;

const int capacity = car->GetMaxPassengers();

for (int i = 0;
     i < capacity && i < requestedPassengers;
     ++i)
{
    Ped* passenger = gPedManager->AllocatePed();

    if (!passenger)
    {
        break;
    }

    configureCrew(passenger);

    passenger->set_occupation(
        ped_ocupation_enum::armed_gang_member_19);

    passenger->SetObjective(
        objectives_enum::no_obj_0);

    passenger->EnterCarAsPassenger(car);

        record.passengers[i].id =
        (int)passenger->get_id();

    ++crewCount;

    printf("gang vehicle: passenger %d assigned to car %u\n",
           (int)passenger->get_id(),
           (unsigned)car->mCarId);
}


    car->AttachGangIcon(gang->mArrowColour);

    if (gang->mGangCarRemap > -1)
    {
        car->SetCarRemap(gang->mGangCarRemap);
    }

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
    return "Gang vehicle dispatched. Crew: " +
           std::to_string(crewCount);
}
    std::string net::engine::GangTestCarStatus(
        int slot, GangCarAction action)
{
    if (slot < 0 || slot >= MAX_PLAYERS ||
        !SlotInGame(slot))
    {
        return "Invalid player slot.";
    }

        // Report the entire experimental fleet.
    if (action == GangCarAction::Locate)
    {
        for (int i = 0; i < kGangTestFleetSize; ++i)
        {
            const GangTestCarRecord& unit =
                gGangTestCarRecords[i];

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

                    if (member->mCar &&
                        (u32)member->mCar->mCarId == unit.carId)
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
                   kGangTestFactions[i / kGangTestCarsPerFaction],
                   (i % kGangTestCarsPerFaction) + 1,
                   (unsigned)unit.carId,
                   alive,
                   aboard);
        }
    }

    // Individual tracking and control use the last dispatch.
    const GangTestCarSelection& selection =
        gGangTestCarSelections[slot];

    if (selection.generation != GameGeneration() ||
        selection.index < 0 ||
        selection.index >= kGangTestFleetSize)
    {
        return "No test vehicle dispatched.";
    }

    const GangTestCarRecord& record =
        gGangTestCarRecords[selection.index];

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
               passenger->mCar
                   ? (unsigned)passenger->mCar->mCarId
                   : 0u);
    }
    else
    {
        printf("gang passenger: ID %d no longer present\n",
               seat.id);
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

    if ((u32)car->mCarId != record.carId ||
        car->mDriver != driver)
    {
        return "Gang driver has left the original vehicle.";
    }

    if (!car->mCarSprite)
    {
        return "Gang vehicle has no active sprite.";
    }

    if (action == GangCarAction::Park)
{
    driver->SetObjective(
        objectives_enum::wait_in_car_27);

    printf("gang vehicle: patrol paused\n");
}
else if (action == GangCarAction::Resume)
{
    driver->SetObjective(
        objectives_enum::patrol_in_car_43);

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

    snprintf(message, sizeof(message),
             "Car %u at (%.2f, %.2f, %.2f). "
             "Offset from you: (%+.1f, %+.1f)",
             (unsigned)record.carId,
             x, y, z, dx, dy);

    printf("gang vehicle tracking: %s\n", message);

    return message;
}
void net::engine::MaintainGangTestCars()
{
    if (!GangWarfareEnabled() || !gPedManager)
    {
        return;
    }

    for (GangTestCarRecord& record : gGangTestCarRecords)
    {
        if (record.generation != GameGeneration())
        {
            continue;
        }

        for (GangTestPassenger& seat : record.passengers)
        {
            if (!seat.id || seat.deployed)
            {
                continue;
            }
    // Look for rival gang members while patrolling.
    Ped* patrolDriver =
        gPedManager->PedById(record.driverId);

    if (patrolDriver &&
        !patrolDriver->isDead() &&
        patrolDriver->mpGang &&
        patrolDriver->mpGang->mUsed &&
        patrolDriver->mCar &&
        !InCarTransition(patrolDriver) &&
        patrolDriver->mCar->mDriver == patrolDriver &&
        (u32)patrolDriver->mCar->mCarId == record.carId &&
        !patrolDriver->mCar->IsDespawning() &&
        patrolDriver->mCar->mAI &&
        patrolDriver->get_objective() ==
            objectives_enum::patrol_in_car_43)
    {
            Ped* target =
                patrolDriver->FindGangPatrolTarget();

        if (target &&
            target != patrolDriver &&
            !target->isDead() &&
            target->mpGang &&
            target->mpGang->mUsed &&
            target->mCar != patrolDriver->mCar &&
            memcmp(target->mpGang->mName,
                   patrolDriver->mpGang->mName, 4) != 0)
        {
            patrolDriver->SetObjective2(
                objectives_enum::no_obj_0);

            patrolDriver->SetObjective(
                objectives_enum::kill_char_any_means_19);

            patrolDriver->set_objective_target_ped(target);

            printf("gang vehicle: driver %d pursuing rival %d\n",
                   record.driverId,
                   (int)target->get_id());
        }
    }

            Ped* passenger =
                gPedManager->PedById(seat.id);

            if (!passenger || passenger->isDead())
            {
                seat.deployed = true;
                continue;
            }

            // Wait for the previous exit to finish.
            if (seat.exitOrdered)
            {
                if (!passenger->mCar &&
                    passenger->mGameObject &&
                    !InCarTransition(passenger))
                {
                    if (passenger->get_objective() ==
                        objectives_enum::leave_car_36)
                    {
                        passenger->SetObjective(
                            objectives_enum::no_obj_0);
                    }

                    seat.deployed = true;

                    printf("gang vehicle: passenger %d deployed\n",
                           seat.id);

                    continue;
                }

                break;
            }

            Car* car = passenger->mCar;

            if (!car ||
                (u32)car->mCarId != record.carId)
            {
                seat.deployed = true;
                continue;
            }

            if (car->IsDespawning() ||
                InCarTransition(passenger))
            {
                break;
            }

            Ped* driver =
                gPedManager->PedById(record.driverId);

            // Remain aboard while the driver is driving.
            if (driver &&
                !driver->isDead() &&
                driver->mCar == car &&
                car->mDriver == driver)
            {
                break;
            }

            if (car->GetVelocity() != Fix16(0))
            {
                break;
            }

            StartLeaving(passenger);

            seat.exitOrdered = true;

            printf("gang vehicle: passenger %d ordered to disembark\n",
                   seat.id);

            // One passenger at a time.
            break;
        }
    }
}
