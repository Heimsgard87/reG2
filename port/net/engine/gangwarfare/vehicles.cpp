// Independent faction vehicle patrols and reinforcements.
#include "vehicles.hpp"
#include "generators.hpp"
#include "../internal.hpp"
#include "port/src/net_hooks.hpp"
#include "Source/Char_Pool.hpp"
#include "Source/Game.hpp"
#include "Source/Ped.hpp"
#include "Source/char.hpp"
#include "Source/Player.hpp"
#include "Source/Weapon.hpp"
#include "Source/WeaponManager.hpp"
#include "Source/PedRefTable.hpp"
#include "Source/sprite.hpp"
#include "Source/Car.hpp"
#include "Source/CarAI.hpp"
#include "Source/map_0x370.hpp"
#include "Source/ped_graphic_type.hpp"
#include <stdlib.h>
#include <random>
#include <vector>
#include <unordered_map>
#include <string.h>
#include "Gang.hpp"
#include "Source/PathFinder.hpp"
#include "Source/gtx_0x106C.hpp"
#include "Source/ped_class.hpp"

namespace
{
bool FleetDiagnosticsEnabled()
{
    static const bool enabled = [] {
        const char* value = getenv("REG2_GW_FLEET");
        return value && strcmp(value, "1") == 0;
    }();
    return enabled;
}

using net::engine::gangwarfare::kGangTestMaxPassengers;

struct GangTestPassenger
{
    int id = 0;
    bool exitOrdered = false;
    bool deployed = false;
    int driverAttempts = 0;
    int returnAttempts = 0;
    bool retireReturn = false;
    bool pursuitExit = false;
    long long searchUntilUs = 0;
    long long nextSearchUs = 0;
    long long graceUs = 0;
    int lastLife = -1;
    int lastRole = -1;
    int traceMain = -1;
    int traceInternal = -1;
    int traceMainStatus = -1;
    int traceInternalStatus = -1;
    long long approachUntilUs = 0;
    bool approaching = false;
    long long rallyUntilUs = 0;
    long long retryUs = 0;
};

struct GangTestCarRecord
{
    int generation = -1;
    int driverId = 0;
    bool driverDied = false;
    bool fireExit = false;
    bool retriedAbandoned = false;
    int nextDriver = 0;
    bool returningToDrive = false;
    bool driverReplaced = false;
    long long driverDeadline = 0;
    u32 carId = 0;
    struct Duel
    {
        u32 rival = 0;
        float x = 0, y = 0;
        long long due = 0;
        bool braking = false;
    } duel;
    long long retireAfterUs = 0;
    long long driverGraceUs = 0;

    long long traceAfterUs = 0;
    bool traceSeated = false;
    bool traceAlive = false;
    int traceGoal = -1;
    bool ambient = false;
    bool destructionHandled = false;
    int pickupSlot = -1;
    int pickupPed = 0;
    long long waitUntilUs = 0;
    int boardCursor = 0;
    long long nextBoardUs = 0;
    long long drillUntilUs = 0;
    bool drillExiting = false;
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

// Keep the paid records first, followed by one reserved record per ambient timer.
constexpr int kAmbientSlot = kGangTestVansPerFaction + kGangTestPatrolsPerFaction;
constexpr int kAmbientPerFaction = 2;
constexpr int kAmbientCount = kGangTestFactionCount * kAmbientPerFaction;
constexpr int kGangTestCarsPerFaction = kAmbientSlot + kAmbientPerFaction;

constexpr int AmbientRecord(int index)
{
    return (index / kAmbientPerFaction) * kGangTestCarsPerFaction + kAmbientSlot + index % kAmbientPerFaction;
}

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

// Crew identity survives the destruction of its original vehicle.
std::unordered_map<int, int> gFleetCrew;
int gFleetCrewGeneration = -1;

void SyncFleetCrewGeneration()
{
    const int generation = net::engine::GameGeneration();
    if (gFleetCrewGeneration != generation)
    {
        gFleetCrew.clear();
        gFleetCrewGeneration = generation;
    }
}

void RegisterFleetCrew(Ped* ped, int faction)
{
    SyncFleetCrewGeneration();
    gFleetCrew[(int)ped->get_id()] = faction;
}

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

bool CrewFighting(Ped* ped)
{
    const auto ai = ped->mInternalObjective;
    return ped->mInternalObjectiveStatus == objective_status::not_finished_0 &&
           (ai == objectives_enum::kill_char_on_foot_20 || ai == objectives_enum::kill_char_any_means_19 ||
            ai == objectives_enum::punch_char_23 || ai == objectives_enum::destroy_car_59);
}

// Temporary server diagnostics. Capture the actual objectives even when
// WaitForCrew cannot use the driver. Never retain engine pointers across ticks.
void TraceFleet(GangTestCarRecord& unit, Ped* driver, const char* event)
{
    using namespace net::engine;
    Car* car = FleetCar(unit.carId);
    if (!car)
    {
        return;
    }
    const bool alive = driver && !driver->isDead();
    const long long now = GameNowUs();
    const bool seated = alive && driver->mCar == car && car->mDriver == driver;
    const int goal = alive ? (int)driver->get_objective() : -1;
    const int ai = alive ? (int)driver->mInternalObjective : -1;
    const bool changed = unit.traceSeated != seated || unit.traceAlive != alive ||
                         (seated && goal != unit.traceGoal);
    if (!event && !changed && now < unit.traceAfterUs)
    {
        return;
    }
    unit.traceSeated = seated;
    unit.traceAlive = alive;
    unit.traceGoal = goal;
    unit.traceAfterUs = now + 5000000LL;
    if (FleetDiagnosticsEnabled())
    {
        if (unit.ambient && seated && car->mCarSprite && goal == (int)objectives_enum::kill_char_any_means_19)
        {
            Ped* target = driver->get_objective_target_ped();
            for (int i = 0; target && i < MAX_PLAYERS; ++i)
            {
                if (InGamePed(i) == target)
                {
                    printf("gang chase: t=%lld car=%u pos=(%.1f,%.1f) slot=%d target=(%.1f,%.1f) task=%d\n",
                           now, (unsigned)unit.carId, car->mCarSprite->mXy.x.ToFloat(), car->mCarSprite->mXy.y.ToFloat(),
                           i, target->get_cam_x().ToFloat(), target->get_cam_y().ToFloat(), (int)!!car->mpChaseTask);
                    break;
                }
            }
        }
        if (seated && car->mCarSprite && unit.driverReplaced)
            printf("gang succession: car=%u driver=%d t=%lld pos=(%.2f,%.2f) halted=%d abandoned=%d\n",
                   (unsigned)unit.carId, unit.driverId, now, car->mCarSprite->mXy.x.ToFloat(),
                   car->mCarSprite->mXy.y.ToFloat(), (int)car->IsAIHalted(), (int)car->mAbandoned);
        if (unit.driverDied && car->mCarSprite)
        {
            for (const auto& seat : unit.passengers)
            {
                Ped* p = seat.id ? gPedManager->PedById(seat.id) : nullptr;
                if (p && !p->isDead() && !p->mCar && p->mGameObject)
                    printf("gang succession: car=%u passenger=%d t=%lld dx=%.2f dy=%.2f fighting=%d moving=%d\n",
                           (unsigned)unit.carId, seat.id, now,
                           p->get_cam_x().ToFloat() - car->mCarSprite->mXy.x.ToFloat(),
                           p->get_cam_y().ToFloat() - car->mCarSprite->mXy.y.ToFloat(),
                           (int)CrewFighting(p), (int)(car->GetVelocity() != Fix16(0)));
            }
        }
        printf("gang trace: %s t=%lld car=%u driver=%d alive=%d seated=%d occupant=%d driverCar=%u "
               "goal=%d status=%d internal=%d internalStatus=%d fighting=%d transition=%d state=%d/%d "
               "park=%d recovering=%d waiting=%d carAI=%d sprite=%d damage=%d wreck=%d departing=%d role=%d player=%d gang=%d\n",
               event ? event : "sample", now, (unsigned)unit.carId, unit.driverId, (int)alive, (int)seated,
               car->mDriver ? (int)car->mDriver->get_id() : -1,
               alive && driver->mCar ? (unsigned)driver->mCar->mCarId : 0u,
               goal, alive ? (int)driver->mObjectiveStatus : -1, ai, alive ? (int)driver->mInternalObjectiveStatus : -1,
               (int)(alive && CrewFighting(driver)), (int)(alive && InCarTransition(driver)),
               alive ? (int)driver->mPedState1 : -1, alive ? (int)driver->mPedState2 : -1,
               (int)unit.parked, (int)unit.recovering, (int)(unit.waitUntilUs != 0),
               (int)!!car->mAI, (int)!!car->mCarSprite, (int)car->mDamageLevel, (int)IsWrecked(car),
               (int)(car->IsDespawning() || car->IsMarkedForDespawn()), alive ? (int)driver->get_occupation() : -1,
               (int)(alive && driver->mPlayer), (int)(alive && driver->mpGang && driver->mpGang->mUsed));
    }
}

// A native chase can turn straight back into a boarding animation.
// Do not unload the crew while their driver is getting through the door.
bool DriverBoarding(Ped* driver, Car* car)
{
    using namespace net::engine;
    return driver && !driver->isDead() && !driver->mCar && AtCarDoor(driver) &&
           driver->mInternalObjective == objectives_enum::enter_car_as_driver_35 &&
           (!driver->mTargetToEnter || driver->mTargetToEnter == car);
}

// A driver can lose its pursuit while the passengers are still at the doors.
// Give each passenger a short local search before WaitForCrew sends it back.
// Return true only while this search takes priority over pickup.
bool CheckDeployment(GangTestPassenger& seat, Ped* p, long long now)
{
    using namespace net::engine;
    if (!seat.searchUntilUs)
    {
        return false;
    }
    if (CrewFighting(p) || p->mCar || !p->mGameObject || !p->mGameObject->mSpritePtr ||
        InCarTransition(p) || p->get_objective() != objectives_enum::no_obj_0 ||
        !p->mpGang || !p->mpGang->mUsed)
    {
        seat.searchUntilUs = 0;
        return false;
    }
    if (now >= seat.searchUntilUs)
    {
        seat.searchUntilUs = 0;
        return false;
    }
    if (now < seat.nextSearchUs)
    {
        return true;
    }
    seat.nextSearchUs = now + 250000LL;
    // Never replace a reaction such as fleeing, falling or boarding.
    const auto ai = p->mInternalObjective;
    const auto state = p->mPedState1;
    if ((ai != objectives_enum::no_obj_0 && ai != objectives_enum::walk_to_point_17) ||
        (state != ped_state_1::walking_0 && state != ped_state_1::flee_or_running_1 &&
         state != ped_state_1::findind_path_2 && state != ped_state_1::standing_still_7))
    {
        return true;
    }

    // Use the passenger's own native search. The driver may have picked a
    // different rival, or lost sight of it. Bound the nearest-shooter fallback.
    Ped* target = p->FindGangPatrolTarget();
    if (!target || target == p || !target->IsActive() || target->isDead() ||
        target->IsInvisibleOnFoot_433DA0() || !target->mpGang || !target->mpGang->mUsed ||
        target->mpGang == p->mpGang || !p->mpGang->IsHostileToGang(target->mpGang->mGangIdx) ||
        (!target->mCar && !target->mGameObject) ||
        !Near(p->mGameObject->mSpritePtr, target->get_cam_x().mValue, target->get_cam_y().mValue, Fix16(4).mValue))
    {
        return true;
    }

    // As in native gang combat, leave pursuit duration and disengagement to
    // the internal objective. Never refresh it or store a target in the roster.
    seat.searchUntilUs = 0;
    p->SetObjective2(objectives_enum::kill_char_on_foot_20);
    p->SetInternalTargetPed(target);
    p->SetPanicking();
    p->mTargetUnseenCounter = 0;
    return true;
}

// A crew wait replaces the chase objective. Save only the active player identity.
void RememberPickup(GangTestCarRecord& unit, Ped* driver)
{
    using namespace net::engine;
    unit.pickupSlot = -1;
    if (!unit.ambient || driver->mPlayer)
        return;
    Ped* target = driver->get_objective_target_ped();
    for (int i = 0; target && i < MAX_PLAYERS; ++i)
    {
        if (InGamePed(i) == target && !target->isDead() && !GetPlayer(i)->mWastedOrBusted)
        {
            unit.pickupSlot = i;
            unit.pickupPed = (int)target->get_id();
            break;
        }
    }
}

// One fallback on the tick pickup finishes. No new scan radius for initial sightings.
Ped* PickupRival(const GangTestCarRecord& unit, Ped* driver, int slot)
{
    using namespace net::engine;
    if (slot < 0 || !unit.ambient || driver->mPlayer || !driver->mCar || !driver->mCar->mCarSprite ||
        driver->get_occupation() != ped_ocupation_enum::gang_driver_42 || CrewFighting(driver))
        return nullptr;
    Ped* p = InGamePed(slot);
    if (!p || (int)p->get_id() != unit.pickupPed || GetPlayer(slot)->mWastedOrBusted ||
        p->isDead() || !p->IsActive() || InCarTransition(p) || !p->mpGang || !p->mpGang->mUsed ||
        p->mpGang == driver->mpGang || !driver->mpGang->IsHostileToGang(p->mpGang->mGangIdx) ||
        p->mCar == driver->mCar || (!p->mCar && (!p->mGameObject || p->IsInvisibleOnFoot_433DA0())) ||
        !Near(driver->mCar->mCarSprite, p->get_cam_x().mValue, p->get_cam_y().mValue, Fix16(32).mValue))
        return nullptr;
    if (FleetDiagnosticsEnabled())
        printf("gang pickup: resume car=%u slot=%d t=%lld\n", (unsigned)unit.carId, slot, GameNowUs());
    return p;
}

// Hold only the assigned driver after a dismount. Native AI owns the doors.
// Continue checking late arrivals even after the wait expires.
bool WaitForCrew(GangTestCarRecord& unit, Ped* driver)
{
    using namespace net::engine;
    Car* car = FleetCar(unit.carId);
    if (!car)
    {
        return false;
    }
    // Space out starts, independently of how long each walk takes.
    constexpr long long kBoardGapUs = 200000;
    constexpr long long kSharedDoorGapUs = 500000;
    constexpr long long kBoardRetryUs = 500000;
    const long long now = GameNowUs();
    const bool ready = unit.recovering && !unit.parked && driver && !driver->isDead() &&
                       !driver->mPlayer && driver->mCar == car && car->mDriver == driver &&
                       driver->mPedState1 == ped_state_1::in_car_10 && !InCarTransition(driver) &&
                       driver->get_occupation() == ped_ocupation_enum::gang_driver_42 &&
                       car->mAI && car->mCarSprite && !IsWrecked(car) && !car->IsDespawning() &&
                       !car->IsMarkedForDespawn() && car->mDamageLevel < 3 && !CrewFighting(driver);
    const auto goal = ready ? driver->get_objective() : objectives_enum::no_obj_0;
    const bool expired = unit.waitUntilUs && now >= unit.waitUntilUs;
    // A native pursuit can put the driver back behind the wheel with
    // goal 19 still active. Check the roster before continuing the chase.
    const bool pursuit = goal == objectives_enum::kill_char_any_means_19;
    const bool gather = ready && !expired &&
                        (pursuit || goal == objectives_enum::no_obj_0 || goal == objectives_enum::wait_in_car_27 ||
                         goal == objectives_enum::enter_car_as_driver_35 || goal == objectives_enum::patrol_in_car_43);
    // RecoverDriver arms readyUs during its quiet period, before it orders
    // entry. Let deployed passengers close the distance during that time.
    const bool returning = unit.recovering && !unit.parked && !unit.drillUntilUs && !expired &&
                           driver && !driver->isDead() && !driver->mPlayer && !driver->mCar &&
                           driver->get_occupation() == ped_ocupation_enum::gang_driver_42 &&
                           !CrewFighting(driver) && !car->mDriver && car->mCarSprite &&
                           !IsWrecked(car) && !car->IsDespawning() && !car->IsMarkedForDespawn() &&
                           car->mDamageLevel < 3 && (unit.readyUs || unit.entryUntilUs || DriverBoarding(driver, car));
    const bool rally = (returning || gather) && car->GetVelocity() == Fix16(0);
    int freeSeats = car->GetMaxPassengers();
    for (PedListNode* n = car->mPassengersList.mpFirstPed; n; n = n->mpNext)
    {
        if (n->mCharPed && n->mCharPed != car->mDriver)
        {
            --freeSeats;
        }
    }

    // One roster snapshot per decision, including when no wait starts.
    const bool report = gather && !unit.waitUntilUs;
    bool pending = false;
    bool busyDoor = false;
    int walking = 0;
    bool targeted[4] = {};
    GangTestPassenger* next = nullptr;
    Ped* walker = nullptr;
    // Rotate after each order so a failed walk cannot starve the others.
    for (int offset = 0; offset < kGangTestMaxPassengers; ++offset)
    {
        GangTestPassenger& seat = unit.passengers[(unit.boardCursor + offset) % kGangTestMaxPassengers];
        if (!seat.id)
        {
            continue;
        }
        Ped* p = gPedManager->PedById(seat.id);
        const bool alive = p && !p->isDead();
        if (seat.graceUs && alive && (!p->GetOffscreenCounter() || (p->mCar == car && !p->mGameObject)))
        {
            seat.graceUs = 0;
        }
        // Sample before eligibility filters, even during combat and pursuit.
        const int life = !p ? 0 : !alive ? 1 : p->mCar == car ? 2 : p->mCar ? 3 : p->mGameObject ? 4 : 5;
        const int role = alive ? (int)p->get_occupation() : -1;
        // Life logging alone misses AI changes between dismount and pickup.
        // Sample only on foot. Keep no target or pedestrian pointers.
        if (life == 4)
        {
            const int mainGoal = (int)p->get_objective();
            const int internal = (int)p->mInternalObjective;
            const int mainStatus = (int)p->mObjectiveStatus;
            const int internalStatus = (int)p->mInternalObjectiveStatus;
            if (seat.lastLife != life || seat.traceMain != mainGoal || seat.traceInternal != internal ||
                seat.traceMainStatus != mainStatus || seat.traceInternalStatus != internalStatus)
            {
                if (FleetDiagnosticsEnabled())
                {
                    printf("gang combat: t=%lld car=%u passenger=%d goal=%d status=%d internal=%d internalStatus=%d "
                           "fighting=%d driverFighting=%d deployed=%d rally=%d boarding=%d\n",
                           now, (unsigned)unit.carId, seat.id, mainGoal, mainStatus, internal, internalStatus,
                           (int)CrewFighting(p), (int)(driver && !driver->isDead() && CrewFighting(driver)),
                           (int)seat.deployed, (int)(seat.rallyUntilUs != 0), (int)seat.approaching);
                }
                seat.traceMain = mainGoal;
                seat.traceInternal = internal;
                seat.traceMainStatus = mainStatus;
                seat.traceInternalStatus = internalStatus;
            }
        }
        if (life != seat.lastLife || role != seat.lastRole)
        {
            static const char* const states[] = {"missing", "dead", "home-car", "other-car", "foot", "no-body"};
            if (FleetDiagnosticsEnabled())
            {
                printf("gang life: t=%lld car=%u passenger=%d %s -> %s role=%d goal=%d internal=%d group=%d\n",
                       now, (unsigned)unit.carId, seat.id, seat.lastLife < 0 ? "assigned" : states[seat.lastLife],
                       states[life], role, alive ? (int)p->get_objective() : -1,
                       alive ? (int)p->mInternalObjective : -1, (int)(alive && p->mPedGroup));
            }
            seat.lastLife = life;
            seat.lastRole = role;
        }
        const bool tracked = seat.deployed || seat.exitOrdered;
        const bool eligible = alive && !p->mPlayer && !p->mPedGroup &&
                              p->get_occupation() == ped_ocupation_enum::armed_gang_member_19;
        const bool nearby = (gather || returning) && alive && !p->mCar && p->mGameObject &&
                            Near(car->mCarSprite, p->get_cam_x().mValue, p->get_cam_y().mValue, Fix16(16).mValue);
        if (report)
        {
            const char* reason = !p ? "missing" : !alive ? "dead" : !tracked ? "not-deployed" :
                                 p->mPlayer ? "player" : p->mPedGroup ? "group" :
                                 !eligible ? "occupation" : AtCarDoor(p) || p->mPedState2 == ped_state_2::ped2_at_car_door_17 ? "door" :
                                 p->mCar == car ? "aboard" : p->mCar ? "other-car" :
                                 !p->mGameObject ? "no-body" : !p->mpGang || p->mpGang != driver->mpGang ? "gang" :
                                 !nearby ? "too-far" : "nearby";
            if (FleetDiagnosticsEnabled())
            {
                printf("gang roster: car=%u passenger=%d reason=%s role=%d goal=%d internal=%d deployed=%d exit=%d\n",
                       (unsigned)unit.carId, seat.id, reason, alive ? (int)p->get_occupation() : -1,
                       alive ? (int)p->get_objective() : -1, alive ? (int)p->mInternalObjective : -1,
                       (int)seat.deployed, (int)seat.exitOrdered);
            }
        }
        if (!tracked || !eligible)
        {
            continue;
        }
        if (seat.deployed && IsPassengerOf(p, car) && !InCarTransition(p) && car->mDriver != p)
        {
            // Match the idle primary objective of a newly dispatched passenger.
            // Only retire the entry order once the native seat transition is over.
            if (p->get_objective() == objectives_enum::enter_car_as_driver_35)
            {
                p->SetObjective(objectives_enum::no_obj_0);
                if (FleetDiagnosticsEnabled())
                {
                    printf("gang crew: passenger %d cleared entry in %u\n", seat.id, (unsigned)unit.carId);
                }
            }
            seat.rallyUntilUs = 0;
            seat.pursuitExit = false;
            seat.searchUntilUs = 0;
            seat.deployed = false;
            seat.exitOrdered = false;
            seat.approaching = false;
            seat.retryUs = 0;
            seat.approachUntilUs = 0;
            if (FleetDiagnosticsEnabled())
            {
                printf("gang crew: passenger %d reboarded %u\n", seat.id, (unsigned)unit.carId);
            }
            continue;
        }
        if (AtCarDoor(p) || p->mPedState2 == ped_state_2::ped2_at_car_door_17)
        {
            busyDoor = true;
            pending = true;
            continue;
        }
        if (p->mCar)
        {
            if (p->mCar == car && InCarTransition(p))
            {
                busyDoor = true;
                pending = true;
            }
            continue;
        }
        if (seat.deployed && seat.searchUntilUs)
        {
            if (unit.parked || unit.drillUntilUs)
            {
                seat.searchUntilUs = 0;
            }
            else if (CheckDeployment(seat, p, now))
            {
                pending |= gather && nearby;
                continue;
            }
        }
        // A combat interruption can leave the primary return order
        // behind. Release it only once the native reaction is over.
        if (seat.retireReturn && p->get_objective() == objectives_enum::goto_area_on_foot_12)
        {
            if (CrewFighting(p) || p->IsOnFire() || InCarTransition(p) ||
                p->mPedState1 == ped_state_1::immobilized_8)
                continue;
            if (p->mInternalObjective == objectives_enum::goto_area_on_foot_12)
                p->SetObjective2(objectives_enum::no_obj_0);
            p->SetObjective(objectives_enum::no_obj_0);
        }
        seat.retireReturn = false;
        const auto objective = p->get_objective();
        if (seat.approaching && objective == objectives_enum::enter_car_as_driver_35 &&
            p->mTargetObjectiveCar == car && p->mEnterCarAsPassenger)
        {
            // AtCarDoor and seated states returned above. Only cancel
            // our own walk, never a native boarding animation.
            const bool failed = p->mObjectiveStatus == objective_status::failed_2;
            const bool stalled = now >= seat.approachUntilUs || failed;
            if (!gather || CrewFighting(p) || freeSeats <= 0 || stalled)
            {
                p->SetObjective(objectives_enum::no_obj_0);
                seat.approaching = false;
                seat.retryUs = now + kBoardRetryUs;
                pending |= gather && nearby && freeSeats > 0;
                if (FleetDiagnosticsEnabled())
                {
                    printf("gang queue: passenger %d released on %u (%s)\n", seat.id, (unsigned)unit.carId,
                           !gather ? "wait ended" : failed ? "native failure" : stalled ? "walk timeout" : "interrupted");
                }
            }
            else
            {
                // A walker reserves capacity but can share the approach.
                ++walking;
                const unsigned door = (unsigned)p->mTargetCarDoor;
                if (door < 4)
                {
                    targeted[door] = true;
                }
                --freeSeats;
                pending = true;
            }
            continue;
        }
        if (InCarTransition(p) && p->mTargetObjectiveCar == car)
        {
            busyDoor = true;
            pending = true;
            continue;
        }
        seat.approaching = false;
        const bool local = nearby && p->mpGang && p->mpGang == driver->mpGang;
        const bool onFoot = seat.deployed && !InCarTransition(p) && !CrewFighting(p);
        const bool canRun = local && rally && onFoot;
        // The native entry objective can fail beyond four blocks. Run
        // slightly closer before releasing a walker to the door queue.
        // Keep the crew close during the driver's return, without sending
        // them to the doors until the driver is seated.
        const int startRange = returning ? 3 : 4;
        const int stopRange = returning ? 2 : 3;
        const auto run = objectives_enum::goto_area_on_foot_12;
        if (seat.rallyUntilUs && objective == run && !InCarTransition(p))
        {
            const bool arrived = local && Near(car->mCarSprite, p->get_cam_x().mValue,
                                               p->get_cam_y().mValue, Fix16(stopRange).mValue);
            if (canRun && !arrived && now < seat.rallyUntilUs &&
                p->mObjectiveStatus == objective_status::not_finished_0)
            {
                pending = true;
                continue;
            }
            // Keep any new combat or transition objective intact.
            if (!CrewFighting(p))
            {
                if (p->mInternalObjective == run)
                {
                    p->SetObjective2(objectives_enum::no_obj_0);
                }
                p->SetObjective(objectives_enum::no_obj_0);
            }
            if (FleetDiagnosticsEnabled())
            {
                printf("gang rally: passenger %d car=%u %s t=%lld\n", seat.id, (unsigned)unit.carId,
                       arrived ? "in range" : canRun ? "retry" : "interrupted", now);
            }
            seat.rallyUntilUs = 0;
            seat.retryUs = arrived ? 0 : now + kBoardRetryUs;
            pending |= local;
            continue;
        }
        seat.rallyUntilUs = 0;
        if (!local)
        {
            continue;
        }
        pending = true;
        if (!onFoot || now < seat.retryUs ||
            !(objective == objectives_enum::no_obj_0 ||
              ((objective == objectives_enum::kill_char_on_foot_20 || objective == objectives_enum::kill_char_any_means_19) &&
               p->mObjectiveStatus != objective_status::not_finished_0)))
        {
            continue;
        }
        if (canRun && !Near(car->mCarSprite, p->get_cam_x().mValue, p->get_cam_y().mValue, Fix16(startRange).mValue))
        {
            // A bounded coordinate order, with no door or seat reserved.
            p->SetObjective2(objectives_enum::no_obj_0);
            p->SetObjective(run, 180);
            p->mObjectiveTargetX = car->mCarSprite->mXy.x;
            p->mObjectiveTargetY = car->mCarSprite->mXy.y;
            p->mObjectiveTargetZ = car->mCarSprite->mZpos;
            seat.rallyUntilUs = now + 6000000LL;
            if (FleetDiagnosticsEnabled())
            {
                printf("gang rally: passenger %d car=%u start t=%lld seated=%d\n",
                       seat.id, (unsigned)unit.carId, now, (int)gather);
            }
            continue;
        }
        if (gather && !next)
        {
            next = &seat;
            walker = p;
        }
    }
    if (!gather || !pending)
    {
        if (unit.waitUntilUs)
        {
            if (FleetDiagnosticsEnabled())
            {
                printf("gang crew: car %u wait ended (%s)\n", (unsigned)unit.carId,
                       expired ? "timeout" : gather ? "no pending crew" : "interrupted");
            }
            TraceFleet(unit, driver, "wait-end");
            if (!gather)
                unit.pickupSlot = -1;
            unit.waitUntilUs = 0;
        }
        return false;
    }
    if (!unit.waitUntilUs)
    {
        unit.waitUntilUs = now + 30000000LL;
        unit.nextBoardUs = now;
        if (FleetDiagnosticsEnabled())
        {
            printf("gang crew: driver %d waiting in %u\n", unit.driverId, (unsigned)unit.carId);
        }
    }
    if (goal != objectives_enum::wait_in_car_27)
    {
        if (pursuit)
        {
            if (FleetDiagnosticsEnabled())
            {
                printf("gang pickup: driver %d paused pursuit in %u t=%lld\n",
                       unit.driverId, (unsigned)unit.carId, now);
            }
            RememberPickup(unit, driver);
            driver->SetObjective2(objectives_enum::no_obj_0);
        }
        driver->SetObjective(objectives_enum::wait_in_car_27);
    }
    if (next && !busyDoor && freeSeats > 0 && now >= unit.nextBoardUs && car->GetVelocity() == Fix16(0))
    {
        // StartEntering defaults passengers to door 1. Prefer a different
        // passenger door for each walker. Door 0 belongs to the driver.
        const int doors = car->GetDoorCount();
        if (doors < 2 || doors > 4)
        {
            return true;
        }
        int door = 1;
        while (doors > 2 && door < doors && targeted[door])
        {
            ++door;
        }
        // With a single passenger door try two staggered walkers at most.
        // Do not start more walks while anyone is in a door animation.
        if (door == doors || walking >= (doors == 2 ? 2 : doors - 1))
        {
            return true;
        }
        StartEntering(walker, car, true);
        walker->set_target_car_door((u8)door);
        next->approaching = true;
        next->approachUntilUs = now + 6000000LL;
        next->retryUs = now + kBoardRetryUs;
        unit.boardCursor = ((int)(next - unit.passengers) + 1) % kGangTestMaxPassengers;
        unit.nextBoardUs = now + (doors == 2 ? kSharedDoorGapUs : kBoardGapUs);
        if (FleetDiagnosticsEnabled())
        {
            printf("gang crew: passenger %d approaching %u t=%lld dx=%.2f dy=%.2f targetDoor=%d doors=%d walking=%d\n",
                   next->id, (unsigned)unit.carId, now,
                   walker->get_cam_x().ToFloat() - car->mCarSprite->mXy.x.ToFloat(),
                   walker->get_cam_y().ToFloat() - car->mCarSprite->mXy.y.ToFloat(), door, doors, walking + 1);
        }
    }
    return true;
}

// A passenger must leave through the normal door and board as driver.
// Until the seat is confirmed the old driver ID and crew roster stay intact.
Ped* TryDriverSuccession(GangTestCarRecord& unit, Ped* driver)
{
    using namespace net::engine;
    if (driver)
        unit.driverDied = driver->isDead();
    if ((!unit.driverDied && !unit.nextDriver) || unit.parked || unit.drillUntilUs || unit.destructionHandled)
        return driver;

    Car* car = FleetCar(unit.carId);
    if (!car || !car->mCarSprite)
        return driver;
    const long long now = GameNowUs();
    const int faction = (int)(&unit - gGangTestCarRecords) / kGangTestCarsPerFaction;
    const bool usable = !IsWrecked(car) && !car->IsDespawning() && !car->IsMarkedForDespawn() &&
                        car->mDamageLevel < 3 && !FireLevel(car->mDamage) && !car->mExploderTimer;
    bool available = unit.driverDied && usable && !car->mDriver && car->GetVelocity() == Fix16(0);
    for (int slot = 0; available && slot < MAX_PLAYERS; ++slot)
    {
        Ped* player = InGamePed(slot);
        if (player && (player->mCar == car || player->mTargetToEnter == car || player->mTargetObjectiveCar == car))
            available = false;
    }

    // Prefer anyone already within native entry range. Only send one
    // remote survivor back if no local passenger can take the wheel.
    GangTestPassenger* fallback = nullptr;
    Ped* runner = nullptr;
    const auto run = objectives_enum::goto_area_on_foot_12;
    for (GangTestPassenger& seat : unit.passengers)
    {
        if (!seat.id || (unit.nextDriver && seat.id != unit.nextDriver))
            continue;
        Ped* p = gPedManager->PedById(seat.id);
        if (!p || p->isDead() || !p->IsActive() || p->get_health() <= 0 || p->mPlayer || p->mPedGroup ||
            p->get_occupation() != ped_ocupation_enum::armed_gang_member_19 ||
            !p->mpGang || !p->mpGang->mUsed || memcmp(p->mpGang->mName, kGangTestFactions[faction].name, 4) ||
            gangwarfare::FleetCrewFaction(p) != faction)
        {
            unit.nextDriver = 0;
            unit.returningToDrive = false;
            continue;
        }

        if (unit.nextDriver)
        {
            if (AtCarDoor(p))
                return driver;
            if (unit.returningToDrive)
            {
                const bool walking = !p->mCar && p->mGameObject && !InCarTransition(p) &&
                                     p->get_objective() == run;
                const bool close = walking && Near(car->mCarSprite, p->get_cam_x().mValue,
                                                   p->get_cam_y().mValue, Fix16(3).mValue);
                const bool safe = walking && !p->IsOnFire() && !CrewFighting(p) &&
                                  p->mPedState1 != ped_state_1::immobilized_8;
                if (safe && available && !close && now < unit.driverDeadline &&
                    p->mObjectiveStatus == objective_status::not_finished_0)
                    return driver;
                // Only retire our own run. Never clear a combat reaction.
                seat.retireReturn = walking && !safe;
                if (safe)
                {
                    if (p->mInternalObjective == run)
                        p->SetObjective2(objectives_enum::no_obj_0);
                    p->SetObjective(objectives_enum::no_obj_0);
                }
                if (FleetDiagnosticsEnabled())
                    printf("gang succession: car=%u passenger=%d return %s\n", (unsigned)unit.carId,
                           seat.id, safe && available && close ? "in range" : "interrupted or expired");
                unit.returningToDrive = false;
                unit.nextDriver = 0;
                seat.retryUs = safe && available && close ? 0 : now + 1000000LL;
                return driver;
            }
            if (p->mCar == car && car->mDriver == p)
            {
                if (InCarTransition(p) || p->mPedState1 != ped_state_1::in_car_10)
                    return driver;
                if (!usable || !car->mAI || p->IsOnFire() || !unit.driverDied)
                {
                    unit.nextDriver = 0;
                    return driver;
                }
                if (FleetDiagnosticsEnabled())
                    printf("gang succession: car=%u driver=%d replaced=%d seated\n",
                           (unsigned)unit.carId, seat.id, unit.driverId);
                p->set_occupation(ped_ocupation_enum::gang_driver_42);
                unit.driverId = seat.id;
                unit.driverReplaced = true;
                unit.retriedAbandoned = false;
                seat = GangTestPassenger {};
                unit.nextDriver = 0;
                unit.driverDied = false;
                unit.duel = {};
                unit.driverGraceUs = unit.readyUs = unit.entryUntilUs = unit.waitUntilUs = unit.nextBoardUs = 0;
                unit.pickupSlot = -1;
                unit.otherCarId = 0;
                unit.pickupPed = unit.attempts = 0;
                for (GangTestPassenger& remaining : unit.passengers)
                    remaining.driverAttempts = remaining.returnAttempts = 0;
                unit.recovering = true;
                // A previous driver can leave this latch set. CarAI would
                // otherwise halt the new driver again on every update.
                car->mAbandoned = false;
                car->ClearAIHalted();
                p->SetObjective(objectives_enum::patrol_in_car_43);
                return p;
            }

            // Only withdraw our own approach. Never interrupt a door animation.
            if (!p->mCar && p->mGameObject && p->get_objective() == objectives_enum::enter_car_as_driver_35 &&
                p->mTargetObjectiveCar == car && !p->mEnterCarAsPassenger)
            {
                if (available && now < unit.driverDeadline && !CrewFighting(p) && !p->IsOnFire() &&
                    p->mObjectiveStatus != objective_status::failed_2)
                    return driver;
                p->CancelEnterCarObjective();
                if (p->get_objective() == objectives_enum::enter_car_as_driver_35)
                    p->SetObjective(objectives_enum::no_obj_0);
            }
            if (FleetDiagnosticsEnabled())
                printf("gang succession: car=%u passenger=%d approach ended without seat\n", (unsigned)unit.carId, seat.id);
            unit.nextDriver = 0;
            seat.retryUs = now + 3000000LL;
            return driver;
        }

        if (!available || !seat.deployed || seat.driverAttempts >= 3 || seat.approaching ||
            seat.searchUntilUs || now < seat.retryUs ||
            p->mCar || !p->mGameObject || p->IsOnFire() || InCarTransition(p) || AtCarDoor(p) ||
            p->mPedState2 == ped_state_2::ped2_at_car_door_17 || p->mPedState1 == ped_state_1::immobilized_8 ||
            p->get_objective() != objectives_enum::no_obj_0 ||
            (p->mInternalObjective != objectives_enum::no_obj_0 &&
             p->mInternalObjective != objectives_enum::walk_to_point_17 &&
             !(p->mInternalObjective == objectives_enum::leave_car_36 &&
               p->mInternalObjectiveStatus == objective_status::passed_1)))
            continue;

        const auto x = p->get_cam_x().mValue, y = p->get_cam_y().mValue;
        if (!Near(car->mCarSprite, x, y, Fix16(4).mValue))
        {
            if (!runner && seat.returnAttempts < 2 && Near(car->mCarSprite, x, y, Fix16(16).mValue))
            {
                runner = p;
                fallback = &seat;
            }
            continue;
        }

        ++seat.driverAttempts;
        unit.nextDriver = seat.id;
        unit.driverDeadline = now + 15000000LL;
        StartEntering(p, car, false);
        if (FleetDiagnosticsEnabled())
            printf("gang succession: car=%u passenger=%d approaching driver door\n", (unsigned)unit.carId, seat.id);
        return driver;
    }
    if (runner)
    {
        // Same native coordinate order as crew pickup. Keep the door
        // attempts independent from these bounded runs.
        ++fallback->returnAttempts;
        unit.nextDriver = fallback->id;
        unit.returningToDrive = true;
        unit.driverDeadline = now + 6000000LL;
        runner->SetObjective2(objectives_enum::no_obj_0);
        runner->SetObjective(run, 180);
        runner->mObjectiveTargetX = car->mCarSprite->mXy.x;
        runner->mObjectiveTargetY = car->mCarSprite->mXy.y;
        runner->mObjectiveTargetZ = car->mCarSprite->mZpos;
        if (FleetDiagnosticsEnabled())
            printf("gang succession: car=%u passenger=%d returning on foot attempt=%d\n",
                   (unsigned)unit.carId, fallback->id, fallback->returnAttempts);
    }
    return driver;
}

bool CanPatrolAlternate(Car* car)
{
    using namespace net::engine;
    return car->mCarSprite && !car->IsTrainModel() && !car->IsMarkedForDespawn() &&
           !car->IsDespawning() && !IsWrecked(car) && !car->mAbandoned &&
           car->mDamageLevel < 3 && !car->mExploderTimer && !FireLevel(car->mDamage);
}

// CarAI reasserts the halt on every tick while abandoned. Allow one
// native retry per stop, rearmed by actual travel or a new boarding.
void RetryAbandonedPatrol(GangTestCarRecord& unit, Car* car, Ped* driver)
{
    using namespace net::engine;
    if (unit.parked || unit.drillUntilUs || unit.waitUntilUs || unit.duel.braking ||
        !car->mCarSprite || !car->mAI || car->mAI->mForcedStopTimer ||
        car->mExploderTimer || FireLevel(car->mDamage) || car->mDamageLevel >= 3 ||
        driver->mInternalObjective == objectives_enum::leave_car_36)
        return;
    if (!car->mAbandoned)
    {
        if (unit.retriedAbandoned && car->GetVelocity() > Fix16(0x147, 0))
            unit.retriedAbandoned = false;
        return;
    }
    const auto goal = driver->get_objective();
    if (unit.retriedAbandoned || (goal != objectives_enum::patrol_in_car_43 &&
        !(goal == objectives_enum::kill_char_any_means_19 &&
          driver->mInternalObjective == objectives_enum::chase_char_in_car_52)))
        return;
    if (FleetDiagnosticsEnabled())
        printf("gang recovery: retry abandoned car=%u driver=%d seek=%d offroad=%u\n",
               (unsigned)unit.carId, unit.driverId, (int)car->mAI->mSeekingRoad, (unsigned)car->mAI->mOffRoadTimer);
    unit.retriedAbandoned = true;
    car->mAI->mOffRoadTimer = 0;
    car->mAbandoned = false;
    car->ClearAIHalted();
}

void RecoverDriver(GangTestCarRecord& unit, Ped* driver)
{
    using namespace net::engine;
    if (unit.parked || !driver || driver->isDead() || driver->mPlayer ||
        driver->get_occupation() != ped_ocupation_enum::gang_driver_42)
    {
        return;
    }

    const auto goal = driver->get_objective();
    const bool fighting = CrewFighting(driver);
    const long long now = GameNowUs();
    if (Car* car = driver->mCar)
    {
        unit.readyUs = 0;
        if (car->mDriver != driver || InCarTransition(driver))
        {
            return;
        }
        if (driver->mPedState1 != ped_state_1::in_car_10 || !car->mAI || IsWrecked(car) ||
            car->IsDespawning() || car->IsMarkedForDespawn() || car->mDamageLevel >= 3)
        {
            return;
        }
        // A finished fight can leave the driver seated on goal 19 with
        // nothing to do. Only patrol (43) runs the next rival scan.
        const bool finishedFight = goal == objectives_enum::kill_char_any_means_19 &&
                                   (driver->mObjectiveStatus == objective_status::passed_1 ||
                                    driver->mObjectiveStatus == objective_status::failed_2) &&
                                   driver->mInternalObjective == objectives_enum::no_obj_0 && !car->mpChaseTask;
        if ((u32)car->mCarId != unit.carId)
        {
            if (unit.otherCarId != (u32)car->mCarId)
            {
                unit.otherCarId = (u32)car->mCarId;
                if (FleetDiagnosticsEnabled())
                {
                    printf("gang recovery: driver %d driving %u instead of %u\n",
                           unit.driverId, (unsigned)unit.otherCarId, (unsigned)unit.carId);
                }
            }
            // The crew record stays with its original car. Let this driver
            // finish the fight and scan from the vehicle actually occupied.
            if (finishedFight && !fighting && CanPatrolAlternate(car))
            {
                driver->SetObjective(objectives_enum::patrol_in_car_43);
                if (FleetDiagnosticsEnabled())
                    printf("gang recovery: driver %d patrolling alternate car=%u home=%u\n",
                           unit.driverId, (unsigned)unit.otherCarId, (unsigned)unit.carId);
            }
            return;
        }
        unit.otherCarId = 0;
        unit.attempts = 0;
        unit.entryUntilUs = 0;
        if (goal == objectives_enum::patrol_in_car_43)
            unit.recovering = false;
        const bool resumeRecovery = unit.recovering &&
                                    (goal == objectives_enum::no_obj_0 || goal == objectives_enum::enter_car_as_driver_35 ||
                                     goal == objectives_enum::wait_in_car_27);
        if (!fighting && (finishedFight || resumeRecovery))
        {
            driver->SetObjective(objectives_enum::patrol_in_car_43);
            car->ClearAIHalted();
            unit.recovering = false;
            if (FleetDiagnosticsEnabled())
            {
                printf("gang recovery: driver %d resumed patrol in %u\n", unit.driverId, (unsigned)unit.carId);
            }
        }
        if (!fighting)
            RetryAbandonedPatrol(unit, car, driver);
        return;
    }

    unit.retriedAbandoned = false;
    if (!driver->mGameObject || AtCarDoor(driver) || driver->mPedState2 == ped_state_2::ped2_at_car_door_17)
    {
        unit.readyUs = 0;
        return;
    }
    if (!unit.recovering)
    {
        if (FleetDiagnosticsEnabled())
        {
            printf("gang recovery: driver %d on foot from %u, objective %d, internal %d\n",
                   unit.driverId, (unsigned)unit.carId, (int)goal, (int)driver->mInternalObjective);
        }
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
        // Native AI can report failure while still in the walk-to-car state.
        // The door animation and seated states have already returned above.
        if (!available || fighting || now >= unit.entryUntilUs ||
            driver->mObjectiveStatus == objective_status::failed_2)
        {
            driver->SetObjective(objectives_enum::no_obj_0);
            unit.entryUntilUs = 0;
            if (FleetDiagnosticsEnabled())
            {
                printf("gang recovery: driver %d stopped approach to %u\n", unit.driverId, (unsigned)unit.carId);
            }
        }
        return;
    }
    unit.entryUntilUs = 0;
    // A failed crew wait can survive a completed exit. Retire it only on foot.
    if (unit.recovering && goal == objectives_enum::wait_in_car_27 &&
        driver->mObjectiveStatus == objective_status::failed_2 && !fighting && !InCarTransition(driver))
    {
        driver->SetObjective(objectives_enum::no_obj_0);
        unit.readyUs = 0;
        return;
    }
    if (!available || fighting || InCarTransition(driver) || unit.attempts >= 3 ||
        (goal != objectives_enum::no_obj_0 && goal != objectives_enum::patrol_in_car_43 &&
         !(goal == objectives_enum::kill_char_any_means_19 && driver->mObjectiveStatus != objective_status::not_finished_0)))
    {
        unit.readyUs = 0;
        return;
    }
    if (!unit.readyUs)
    {
        // Combat or an ineligible objective resets the quiet period above.
        constexpr long long kDriverQuietUs = 2000000;
        unit.readyUs = now + kDriverQuietUs;
    }
    else if (now >= unit.readyUs)
    {
        unit.readyUs = 0;
        unit.entryUntilUs = now + 15000000LL;
        ++unit.attempts;
        StartEntering(driver, car, false);
        if (FleetDiagnosticsEnabled())
        {
            printf("gang recovery: driver %d returning to %u (attempt %d)\n", unit.driverId, (unsigned)unit.carId, unit.attempts);
        }
    }
}

// Experimental /gangcar drill. Only the stop and dismount are scripted.
// The normal passenger loop orders exits and the normal recovery timer
// starts once the last surviving passenger has finished getting out.
bool DrillCrewReady(GangTestCarRecord& unit, Car* car)
{
    using namespace net::engine;
    bool aboard = false;
    for (const GangTestPassenger& seat : unit.passengers)
    {
        Ped* p = seat.id ? gPedManager->PedById(seat.id) : nullptr;
        if (!p || p->isDead())
        {
            continue;
        }
        if (seat.deployed || seat.exitOrdered || p->mPlayer || p->mPedGroup ||
            !IsPassengerOf(p, car) || InCarTransition(p) || CrewFighting(p))
        {
            return false;
        }
        aboard = true;
    }
    return aboard;
}

std::string BeginDrill(GangTestCarRecord& unit, Ped* driver, Car* car)
{
    using namespace net::engine;
    if (!GangWarfareEnabled() || unit.drillUntilUs || unit.recovering || unit.parked ||
        unit.waitUntilUs || driver->mPlayer || driver->get_occupation() != ped_ocupation_enum::gang_driver_42 ||
        driver->get_objective() != objectives_enum::patrol_in_car_43 || InCarTransition(driver) ||
        CrewFighting(driver) || !car->mAI || car->mDamageLevel || IsWrecked(car) ||
        car->IsDespawning() || car->IsMarkedForDespawn())
    {
        return "Drill needs an intact vehicle on active patrol.";
    }
    if (!DrillCrewReady(unit, car))
    {
        return "Drill needs a passenger and all surviving crew aboard.";
    }
    unit.drillUntilUs = GameNowUs() + 10000000LL;
    unit.drillExiting = false;
    driver->SetObjective(objectives_enum::wait_in_car_27);
    printf("gang drill: car %u stopping\n", (unsigned)unit.carId);
    return "Drill started. Watch the crew dismount and regroup.";
}

bool UpdateDrill(GangTestCarRecord& unit, Ped* driver)
{
    using namespace net::engine;
    if (!unit.drillUntilUs)
    {
        return false;
    }
    Car* car = FleetCar(unit.carId);
    const long long now = GameNowUs();
    const bool valid = driver && !driver->isDead() && !driver->mPlayer && car && car->mCarSprite &&
                       !IsWrecked(car) && !car->IsDespawning() && !car->IsMarkedForDespawn() &&
                       !car->mDamageLevel && !CrewFighting(driver) &&
                       (!car->mDriver || car->mDriver == driver) && (!driver->mCar || driver->mCar == car);
    const bool stopping = valid && !unit.drillExiting && driver->mCar == car && car->mDriver == driver &&
                          driver->get_objective() == objectives_enum::wait_in_car_27 && !InCarTransition(driver);
    if (stopping && now < unit.drillUntilUs && DrillCrewReady(unit, car))
    {
        if (car->GetVelocity() == Fix16(0))
        {
            unit.drillExiting = true;
            unit.drillUntilUs = now + 15000000LL;
            StartLeaving(driver);
            printf("gang drill: car %u stopped, dismounting\n", (unsigned)unit.carId);
        }
        return true;
    }
    if (valid && unit.drillExiting)
    {
        const bool outside = !driver->mCar && driver->mGameObject && !InCarTransition(driver);
        if (outside && driver->get_objective() == objectives_enum::leave_car_36)
        {
            driver->SetObjective(objectives_enum::no_obj_0);
        }
        bool allOut = outside;
        bool combat = false;
        for (const GangTestPassenger& seat : unit.passengers)
        {
            Ped* p = seat.id ? gPedManager->PedById(seat.id) : nullptr;
            if (p && !p->isDead())
            {
                combat |= CrewFighting(p);
                allOut &= !p->mCar && p->mGameObject && !InCarTransition(p);
            }
        }
        if (allOut && !combat)
        {
            unit.drillUntilUs = 0;
            unit.readyUs = 0;
            printf("gang drill: car %u dismounted, normal recovery enabled\n", (unsigned)unit.carId);
            return false;
        }
        if (!combat && now < unit.drillUntilUs)
        {
            return true;
        }
    }
    unit.drillUntilUs = 0;
    if (stopping && car->mAI)
    {
        driver->SetObjective(objectives_enum::patrol_in_car_43);
        car->ClearAIHalted();
    }
    printf("gang drill: car %u interrupted or timed out\n", (unsigned)unit.carId);
    return false;
}

// Only the reserved ambient slots can participate. Never change a target.
Ped* DuelDriver(const GangTestCarRecord& u)
{
    using namespace net::engine;
    if (u.generation != GameGeneration() || !u.carId || !u.driverId ||
        u.parked || u.waitUntilUs || u.drillUntilUs || u.recovering)
        return nullptr;
    Ped* p = gPedManager->PedById(u.driverId);
    if (!p || p->mPlayer || p->isDead() || !p->mpGang || !p->mpGang->mUsed ||
        p->get_occupation() != ped_ocupation_enum::gang_driver_42 || InCarTransition(p) ||
        p->mInternalObjective == objectives_enum::leave_car_36 ||
        p->get_objective() != objectives_enum::kill_char_any_means_19 ||
        p->mObjectiveStatus != objective_status::not_finished_0)
        return nullptr;
    Car* c = p->mCar;
    if (!c || (u32)c->mCarId != u.carId || c->mDriver != p || !c->mAI || !c->mCarSprite ||
        c->mDamageLevel || IsWrecked(c) || c->IsDespawning() || c->IsMarkedForDespawn())
        return nullptr;
    return p;
}

void BrakeAmbientDuels()
{
    using namespace net::engine;
    const long long now = GameNowUs();
    Ped* drivers[kAmbientCount];
    for (int i = 0; i < kAmbientCount; ++i)
        drivers[i] = DuelDriver(gGangTestCarRecords[AmbientRecord(i)]);

    for (int i = 0; i < kAmbientCount; ++i)
    {
        auto& u = gGangTestCarRecords[AmbientRecord(i)];
        if (u.generation != GameGeneration() || !u.carId)
            continue;
        auto& d = u.duel;
        Ped* a = drivers[i];
        Ped* b = nullptr;
        // Only the lower car ID brakes, so the other car can break the loop.
        for (Ped* rival : drivers)
        {
            if (a && rival && u.carId < (u32)rival->mCar->mCarId &&
                a->get_objective_target_ped() == rival && rival->get_objective_target_ped() == a &&
                a->mpGang != rival->mpGang && a->mpGang->IsHostileToGang(rival->mpGang->mGangIdx) &&
                rival->mpGang->IsHostileToGang(a->mpGang->mGangIdx))
                b = rival;
        }
        for (int slot = 0; b && slot < MAX_PLAYERS; ++slot)
        {
            Ped* p = InGamePed(slot);
            if (p && (p->mCar == a->mCar || p->mCar == b->mCar))
                b = nullptr;
        }
        float x = 0, y = 0;
        if (b)
        {
            auto* s = a->mCar->mCarSprite;
            auto* t = b->mCar->mCarSprite;
            const float dx = s->mXy.x.ToFloat() - t->mXy.x.ToFloat();
            const float dy = s->mXy.y.ToFloat() - t->mXy.y.ToFloat();
            const float dz = s->mZpos.ToFloat() - t->mZpos.ToFloat();
            if (dx * dx + dy * dy > 36.0f || dz * dz >= 0.36f)
                b = nullptr;
            x = t->mXy.x.ToFloat() + dx * 0.5f;
            y = t->mXy.y.ToFloat() + dy * 0.5f;
        }
        const bool same = b && d.rival == (u32)b->mCar->mCarId;
        if (d.braking)
        {
            if (same && now < d.due)
                continue;
            Car* car = FleetCar(u.carId);
            if (car && car->mAI && !u.parked && !u.waitUntilUs && !u.drillUntilUs)
                car->ClearAIHalted();
            if (FleetDiagnosticsEnabled())
                printf("gang bail: release car=%u t=%lld\n", (unsigned)u.carId, now);
            d = {};
        }
        if (!b)
        {
            d = {};
            continue;
        }
        // A moving chase carries the midpoint away. A tight orbit stays local.
        const float dx = x - d.x, dy = y - d.y;
        if (!d.rival || !same || dx * dx + dy * dy > 9.0f)
        {
            d = {(u32)b->mCar->mCarId, x, y, now + 3000000LL, false};
            continue;
        }
        if (now >= d.due)
        {
            a->mCar->SetAIHalted();
            d.braking = true;
            d.due = now + 1000000LL;
            if (FleetDiagnosticsEnabled())
                printf("gang bail: brake car=%u rival=%u t=%lld\n", (unsigned)u.carId, (unsigned)d.rival, now);
        }
    }
}

// Use the same native stop and door sequence as the dismount drill.
// The existing passenger loop follows once the driver's seat is empty.
bool EvacuateFleetDriver(GangTestCarRecord& unit, Ped* driver)
{
    using namespace net::engine;
    if (!driver || driver->isDead() || driver->mPlayer ||
        driver->get_occupation() != ped_ocupation_enum::gang_driver_42)
    {
        unit.fireExit = false;
        return false;
    }
    Car* car = driver->mCar;
    if (!car)
    {
        if (unit.fireExit && driver->mGameObject && !InCarTransition(driver))
        {
            unit.fireExit = false;
            if (driver->get_objective() == objectives_enum::leave_car_36)
                driver->SetObjective(objectives_enum::no_obj_0);
        }
        return false;
    }
    if ((u32)car->mCarId != unit.carId || car->mDriver != driver ||
        (car->mDamageLevel < 3 && !FireLevel(car->mDamage)))
        return false;

    if (!car->mCarSprite || IsWrecked(car) || car->IsDespawning() || car->IsMarkedForDespawn() ||
        InCarTransition(driver) || driver->mPedState1 != ped_state_1::in_car_10 ||
        driver->get_objective() == objectives_enum::leave_car_36)
        return true;

    if (car->GetVelocity() != Fix16(0))
    {
        if (driver->get_objective() != objectives_enum::wait_in_car_27)
        {
            driver->SetObjective2(objectives_enum::no_obj_0);
            driver->SetObjective(objectives_enum::wait_in_car_27);
        }
        return true;
    }
    car->mAbandoned = true;
    unit.fireExit = true;
    StartLeaving(driver);
    if (FleetDiagnosticsEnabled())
        printf("gang fire: driver %d leaving car=%u damage=%d\n", unit.driverId, (unsigned)unit.carId, (int)car->mDamage);
    return true;
}

// Explosions release patrol slots immediately. Mission cars are exempt
// from normal recycling, so retain only their IDs until safe to despawn.
std::vector<u32> fleetWrecks;

void SweepFleetWrecks(int generation, long long now)
{
    static int previousGeneration = -1;
    static long long nextSweep = 0;
    if (previousGeneration != generation)
    {
        fleetWrecks.clear();
        previousGeneration = generation;
        nextSweep = 0;
    }
    if (fleetWrecks.empty() || now < nextSweep)
        return;
    nextSweep = now + 1000000LL;
    for (auto it = fleetWrecks.begin(); it != fleetWrecks.end();)
    {
        Car* car = FleetCar(*it);
        if (car && car->mDamage == 32001 && !car->IsDespawning() && !car->IsMarkedForDespawn())
        {
            if (car->mWreckCountdown || car->IsBeingCrushed() || !EmptyAndAwayFromPlayers(car) ||
                gGame_0x40->IsCarInAnyPlayerHistory(car))
            {
                ++it;
                continue;
            }
            car->MarkForDespawn();
            if (FleetDiagnosticsEnabled())
                printf("gang fire: marked wreck car=%u for despawn\n", (unsigned)*it);
        }
        it = fleetWrecks.erase(it);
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
    SweepFleetWrecks(generation, now);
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
            if (car && car->mDamage == 32001)
            {
                fleetWrecks.push_back(unit.carId);
                if (FleetDiagnosticsEnabled())
                    printf("gang fire: retired wreck car=%u\n", (unsigned)unit.carId);
            }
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
            if (FleetDiagnosticsEnabled() && car->mDamageLevel >= 3)
                printf("gang fire: marked empty car=%u for despawn\n", (unsigned)unit.carId);
            // Native pending despawn checks visibility again. Keep the slot until gone.
            car->MarkForDespawn();
            unit.retireAfterUs = 0;
        }
    }
}
} // namespace

bool net::engine::gangwarfare::HandleFleetDestruction(Car* car, Ped* killer)
{
    if (!GangWarfareEnabled() || gPortServerKillAwards || !car)
        return false;

    // RefreshFleet retires wrecks on the next update. Consume this life here,
    // while the native explosion still has its attacker and the record exists.
    const int generation = GameGeneration();
    for (int i = 0; i < kGangTestFleetSize; ++i)
    {
        auto& unit = gGangTestCarRecords[i];
        if (unit.generation != generation || unit.carId != (u32)car->mCarId)
            continue;

        if (unit.destructionHandled)
            return true;
        unit.destructionHandled = true;

        // AwardCarDestroyedScore is also called while sinking. Only a completed
        // explosion (HandleCarExplosion sets 32001) counts as a combat wreck.
        if (car->mDamage != 32001 || car->IsBeingCrushed() ||
            car->IsDespawning() || car->IsMarkedForDespawn() ||
            !killer || !killer->is_player())
            return true;

        const int slot = GangCombatOwnerSlot(killer);
        if (slot < 0)
            return true;

        // Transport slots include both limos and any fallback van. Both paid
        // and ambient patrol slots follow them within each faction.
        const int faction = i / kGangTestCarsPerFaction;
        const bool transport = i % kGangTestCarsPerFaction < kGangTestVansPerFaction;
        const int cash = car->mCarInfoIdx == car_model_enum::TANK ? 15000 :
                         transport ? 5000 : 2000;
        if (ReportFleetScore(slot, faction, false, cash))
        {
            Player* player = killer->mPlayer;
            const int before = player->GetScore();
            player->mScores.SetMoney(before + cash);
            if (FleetDiagnosticsEnabled())
                printf("[GW CASH] slot=%d car=%u model=%d before=%d after=%d\n",
                       slot, (unsigned)unit.carId, (int)car->mCarInfoIdx, before, player->GetScore());
        }
        return true;
    }
    return false;
}

int net::engine::gangwarfare::FleetCrewFaction(Ped* ped)
{
    if (!ped || !GangWarfareEnabled())
        return -1;

    SyncFleetCrewGeneration();
    const auto it = gFleetCrew.find((int)ped->get_id());
    return it == gFleetCrew.end() ? -1 : it->second;
}

bool net::engine::gangwarfare::FleetFootThreat(
    int slot, unsigned int id, int& health)
{
    if (!GangWarfareEnabled() || id < kPedIdBase)
        return false;

    Ped* self = InGamePed(slot);

    if (!self || self->isDead() ||
        self->get_health() <= 0 ||
        !self->mGameObject || self->mCar ||
        AtCarDoor(self) || !self->mpGang ||
        !self->mpGang->mUsed)
        return false;

    Ped* target = gPedManager->PedById(id - kPedIdBase);

    if (!target || target == self ||
        target->isDead() || target->get_health() <= 0 ||
        !target->mGameObject || target->mCar ||
        AtCarDoor(target))
        return false;

    // Hunters can also engage a rival player's followers. Use the same
    // live group ownership as combat credit, without registering fleet crew.
    int faction = FleetCrewFaction(target);
    if (faction < 0)
    {
        if (!target->mPedGroup || target->is_player())
            return false;

        const int ownerSlot = GangCombatOwnerSlot(target);
        if (ownerSlot < 0 || ownerSlot == slot)
            return false;

        Ped* owner = InGamePed(ownerSlot);
        if (!owner || owner->isDead() || owner->get_health() <= 0 ||
            !owner->mpGang || !owner->mpGang->mUsed)
            return false;

        for (int i = 0; i < kGangTestFactionCount; ++i)
        {
            if (memcmp(owner->mpGang->mName, kGangTestFactions[i].name, 4) == 0)
            {
                faction = i;
                break;
            }
        }
    }

    if (faction < 0 || faction >= kGangTestFactionCount ||
        memcmp(self->mpGang->mName, kGangTestFactions[faction].name, 4) == 0)
        return false;

    health = target->get_health();
    return true;
}

void net::engine::gangwarfare::ForgetFleetCrew(Ped* ped)
{
    if (!ped || !GangWarfareEnabled())
        return;

    SyncFleetCrewGeneration();
    const int id = (int)ped->get_id();
    // Death and deallocation can occur between fleet updates. A missing
    // ped alone is insufficient evidence (e.g. off-screen cleanup).
    if (gFleetCrew.erase(id) && ped->isDead())
    {
        for (GangTestCarRecord& unit : gGangTestCarRecords)
            if (unit.generation == GameGeneration() && unit.driverId == id)
                unit.driverDied = true;
    }
}

bool net::engine::gangwarfare::KeepFleetPedOffscreen(Ped* ped)
{
    // This hook runs only at the native off-screen cleanup decision.
    // A long ride can leave the counter above 100 on the first exit tick.
    // ClientPedMayGo vetoes deletion of a mapped ped, but the caller still
    // returns false after Deallocate. Take the keep path so it can run
    // UpdateOnScreenCounter and finish its normal tick. RemoveUnsent still
    // owns the replica lifetime. Local IDs need not match the server roster.
    if (ped && !ped->mPlayer && !ped->mPedGroup && !ped->mCar && ped->mGameObject &&
        ped->GetPedType() == ped_type::special_ped_4 && GangWarfareEnabled() &&
        IsServerPed(ped) && !ped->isDead() && ped->mPedState1 != ped_state_1::dead_9 &&
        ped->mpGang && ped->mpGang->mUsed &&
        (ped->get_occupation() == ped_ocupation_enum::armed_gang_member_19 ||
         ped->get_occupation() == ped_ocupation_enum::gang_driver_42))
    {
        return true;
    }

    // Server fleet members still use the bounded grace period below.
    if (!ped || ped->mPlayer || ped->mPedGroup || !ped->mGameObject ||
        ped->GetPedType() != ped_type::special_ped_4 || !GangWarfareEnabled() ||
        IsServerPed(ped) || ped->isDead() || ped->mPedState1 == ped_state_1::dead_9 ||
        !ped->mpGang || !ped->mpGang->mUsed)
    {
        return false;
    }
    const int id = (int)ped->get_id();
    const bool driver = ped->get_occupation() == ped_ocupation_enum::gang_driver_42;
    if (!id || (!driver && ped->get_occupation() != ped_ocupation_enum::armed_gang_member_19))
    {
        return false;
    }
    const int generation = GameGeneration();
    for (GangTestCarRecord& unit : gGangTestCarRecords)
    {
        if (unit.generation != generation || !unit.carId)
        {
            continue;
        }
        long long* until = nullptr;
        if (driver && unit.driverId == id)
        {
            until = &unit.driverGraceUs;
        }
        else if (!driver)
        {
            for (GangTestPassenger& seat : unit.passengers)
            {
                if (seat.id == id)
                {
                    until = &seat.graceUs;
                    break;
                }
            }
        }
        if (!until)
        {
            continue;
        }
        Car* car = FleetCar(unit.carId);
        if (!car || !car->mCarSprite || (ped->mCar && ped->mCar != car) ||
            IsWrecked(car) || car->IsDespawning() || car->IsMarkedForDespawn())
        {
            return false;
        }
        // The counter can already exceed 100 at dismount. Start the grace
        // period here, never extend it on successive off-screen updates.
        const long long now = GameNowUs();
        if (!*until)
        {
            *until = now + 30000000LL;
            if (FleetDiagnosticsEnabled())
            {
                printf("gang persistence: defer t=%lld car=%u ped=%d driver=%d counter=%u\n",
                       now, (unsigned)unit.carId, id, (int)driver, (unsigned)ped->GetOffscreenCounter());
            }
        }
        if (now >= *until)
        {
            if (FleetDiagnosticsEnabled())
            {
                printf("gang persistence: expired t=%lld car=%u ped=%d\n", now, (unsigned)unit.carId, id);
            }
            return false;
        }
        return true;
    }
    return false;
}

bool net::engine::gangwarfare::DisableFleetChaseSnap(Ped* ped)
{
    if (!ped || ped->mPlayer || !ped->mCar || ped->mCar->mDriver != ped ||
        ped->get_objective() != objectives_enum::kill_char_any_means_19 ||
        ped->get_occupation() != ped_ocupation_enum::gang_driver_42 || !GangWarfareEnabled())
    {
        return false;
    }

    // Use native catch-up for player targets by default. Keep the
    // existing opt-out for sessions that prefer road-only pursuit.
    static const bool nativePlayerSnap = [] {
        const char* value = getenv("REG2_GW_NATIVE_SNAP");
        return !value || strcmp(value, "0") != 0;
    }();
    Ped* target = ped->get_objective_target_ped();
    if (nativePlayerSnap && target && target->mPlayer)
        return false;

    // Client replicas have the gang marker but no dispatch roster.
    if (IsServerPed(ped))
    {
        return ped->mCar->mAttachments.GetGangIdxFromSpriteIfAny() != 0;
    }
    for (const GangTestCarRecord& unit : gGangTestCarRecords)
    {
        if (unit.generation == GameGeneration() && unit.driverId == (int)ped->get_id() &&
            unit.carId == (u32)ped->mCar->mCarId)
        {
            return true;
        }
    }
    return false;
}

// Observe the existing death edge before an unowned killer becomes a generic HUD notice.
// A dispatch ID identifies crew membership, not the weapon or the vehicle that struck the victim.
int net::engine::gangwarfare::GangDeathCredit(int slot, Ped* victim, Ped* killer, int owner, int credit)
{
    static const bool enabled = [] {
        const char* value = getenv("REG2_GW_DEATHS");
        return value && strcmp(value, "1") == 0;
    }();
    if (!enabled && (credit || !killer || killer == victim))
        return credit;

    const int id = (int)victim->mKillerId;
    const int generation = GameGeneration();
    const char* role = "none";
    const char* faction = "none";
    const char* dispatch = "none";
    unsigned car = 0;
    if (id > 0)
    {
        for (int i = 0; i < kGangTestFleetSize; ++i)
        {
            const GangTestCarRecord& unit = gGangTestCarRecords[i];
            if (unit.generation != generation || !unit.carId)
                continue;
            const bool driver = unit.driverId == id;
            bool passenger = false;
            for (const GangTestPassenger& seat : unit.passengers)
                passenger |= seat.id == id;
            if (!driver && !passenger)
                continue;
            role = driver ? "driver" : "passenger";
            car = (unsigned)unit.carId;
            faction = kGangTestFactions[i / kGangTestCarsPerFaction].name;
            dispatch = unit.ambient ? "ambient" : "ordered";
            break;
        }
    }

    const auto gangName = [](Ped* p) -> const char* {
        return p && p->mpGang && p->mpGang->mUsed ? reinterpret_cast<const char*>(p->mpGang->mName) : "none";
    };
    if (!credit && killer && killer != victim && !killer->mPlayer && owner < 0)
    {
        const int fleetFaction = FleetCrewFaction(killer);
        if (fleetFaction >= 0 && fleetFaction < 3)
        {
            credit = kFactionKillerBase + fleetFaction;
        }
    }
    if (!enabled)
        return credit;
    const char* source = !id ? "unknown" : !killer ? "unresolved" : killer == victim ? "self" :
                         credit == kKillerLaw ? "law" : killer->mPlayer ? "player" :
                         owner >= 0 ? "follower" : car ? "fleet" : "other_npc";
    const char* notice = credit == kKillerLaw ? "suppressed" : credit >= kFactionKillerBase ? "faction" : !credit ? "victim_fallback" :
                         credit == slot + 1 ? "own_slot" : "player_credit";
    printf("gang death: t=%lld gen=%d victimSlot=%d victimPed=%d victimGang=%.4s killerPed=%d "
           "source=%s killerGang=%.4s ownerSlot=%d dispatch=%s role=%s fleetGang=%.4s dispatchCar=%u "
           "killerInCar=%u notice=%s\n",
           GameNowUs(), generation, slot, (int)victim->get_id(), gangName(victim), id,
           source, gangName(killer), owner, dispatch, role, faction, car,
           killer && killer->mCar ? (unsigned)killer->mCar->mCarId : 0u, notice);
    return credit;
}

// The replicated emblem identifies fleet vehicles on both peers. Exclude
// a player's takeover and drivers that have already changed vehicles.
bool net::engine::gangwarfare::UsesFleetPatrolCornering(Car* car)
{
    // Recheck at every use. A driver can acquire a target mid-corner.
    if (!car || !car->mAI || car->mpChaseTask || !car->mDriver || car->mDriver->mPlayer ||
        car->mDriver->mCar != car || car->mDriver->get_occupation() != ped_ocupation_enum::gang_driver_42 ||
        car->mDriver->get_objective() != objectives_enum::patrol_in_car_43 ||
        car->mDriver->mInternalObjective != objectives_enum::no_obj_0 ||
        !GangWarfareEnabled())
        return false;
    return car->mAttachments.GetGangIdxFromSpriteIfAny() != 0;
}

// Scope the stay-in-car rule to this seat. A displaced driver must not
// carry the rule over to an ordinary car after a hijack.
bool net::engine::gangwarfare::IsFleetTankDriver(Ped* ped)
{
    if (!ped || !ped->mCar || !ped->mCar->IsTank() || ped->mCar->mDriver != ped ||
        ped->mPlayer || !GangWarfareEnabled() || ped->get_occupation() != ped_ocupation_enum::gang_driver_42)
        return false;
    if (IsServerPed(ped))
        return ped->mCar->mAttachments.GetGangIdxFromSpriteIfAny() != 0;
    for (const auto& unit : gGangTestCarRecords)
        if (unit.generation == GameGeneration() && unit.carId == (u32)ped->mCar->mCarId &&
            unit.driverId == (int)ped->get_id())
            return true;
    return false;
}

bool net::engine::gangwarfare::KeepFleetPursuit(Ped* ped)
{
    if (!ped || ped->mPlayer || !ped->mCar || ped->get_objective() != objectives_enum::kill_char_any_means_19 ||
        !GangWarfareEnabled() || ped->get_occupation() != ped_ocupation_enum::gang_driver_42 ||
        ped->isDead() || !ped->mpGang || !ped->mpGang->mUsed || InCarTransition(ped) ||
        ped->mInternalObjective == objectives_enum::leave_car_36 ||
        ped->mObjectiveStatus != objective_status::not_finished_0)
    {
        return false;
    }

    // A stationary or on-foot opponent still calls for a mounted pursuit.
    if (IsFleetTankDriver(ped))
    {
        Ped* rival = ped->get_objective_target_ped();
        return rival && rival != ped && rival->IsActive() && !rival->isDead() &&
               rival->mCar != ped->mCar && rival->mpGang && rival->mpGang != ped->mpGang;
    }
    Car* car = ped->mCar;
    if (car->mDriver != ped || !car->mAI || !car->mCarSprite || car->mDamageLevel != 0 ||
        IsWrecked(car) || car->IsDespawning() || car->IsMarkedForDespawn())
    {
        return false;
    }

    // Only follow the current live opponent. Match Ped.cpp's kFpPoint02
    // near-stop threshold. A target on foot or at rest allows deployment.
    Ped* target = ped->get_objective_target_ped();
    if (!target || target == ped || !target->IsActive() || target->isDead() ||
        target->mpGang == ped->mpGang || !target->mCar || target->mCar == car ||
        !target->mCar->mCarSprite || IsWrecked(target->mCar) || target->mCar->IsDespawning() ||
        target->mCar->IsMarkedForDespawn() || target->mCar->GetVelocity() <= Fix16(0x147, 0))
    {
        return false;
    }

    // Replicas have no server roster. Use the synchronized gang marker.
    if (IsServerPed(ped))
    {
        return car->mAttachments.GetGangIdxFromSpriteIfAny() != 0;
    }
    for (const GangTestCarRecord& unit : gGangTestCarRecords)
    {
        if (unit.generation == GameGeneration() && unit.driverId == (int)ped->get_id() &&
            unit.carId == (u32)car->mCarId)
        {
            return !unit.parked && !unit.drillUntilUs && !unit.waitUntilUs;
        }
    }
    return false;
}

bool net::engine::gangwarfare::IsUndamagedPatrolDriver(Ped* ped)
{
    if (!GangWarfareEnabled() || !ped ||
        (ped->get_objective() != objectives_enum::patrol_in_car_43 &&
         ped->get_objective() != objectives_enum::wait_in_car_27) ||
        !ped->mpGang || !ped->mpGang->mUsed || !ped->mCar || ped->mCar->mDriver != ped ||
        ped->mCar->mDamageLevel != 0)
    {
        return false;
    }

    // Only the server registers dispatches. For a snapshot replica, identify
    // this crew role from synchronized fields before predicting a threat exit.
    if (!ped->mPlayer && IsServerPed(ped))
    {
        // A replica has no crew timer. For a marked fleet vehicle, let the
        // server initiate exits while waiting (including a manual stop).
        // StartCarTransition still applies an actual exit from a snapshot.
        return ped->GetPedType() == ped_type::special_ped_4 &&
               ped->get_occupation() == ped_ocupation_enum::gang_driver_42 &&
               (ped->get_objective() == objectives_enum::patrol_in_car_43 ||
                ped->mCar->mAttachments.GetGangIdxFromSpriteIfAny() != 0);
    }

    for (const GangTestCarRecord& record : gGangTestCarRecords)
    {
        if (record.generation == GameGeneration() && record.driverId == (int)ped->get_id() &&
            record.carId == (u32)ped->mCar->mCarId)
        {
            // Let fleet targeting interrupt a live regroup, just as it does on patrol.
            // Manual parking and damaged vehicles retain their native behaviour.
            return ped->get_objective() == objectives_enum::patrol_in_car_43 ||
                   (record.waitUntilUs && record.recovering && !record.parked);
        }
    }
    return false;
}

namespace
{
std::string DispatchFleetCar(Gang* gang, int factionIndex, net::engine::GangVehicleKind kind,
                             int slot, int* spawnedCrew, u8 x, u8 y, u8 z, int ambientIndex = -1)
{
    using namespace net::engine;
    const bool ambient = slot < 0;
    const bool patrolCar = kind == GangVehicleKind::PatrolCar;

    const bool tank = kind == GangVehicleKind::Tank;
    const int requestedPassengers = tank ? 0 : (patrolCar ? 1 : kGangTestMaxPassengers);

    if (ambient && (ambientIndex < 0 || ambientIndex >= kAmbientCount ||
                    ambientIndex / kAmbientPerFaction != factionIndex))
        return "Invalid ambient patrol slot.";
    const int firstRecord = ambient ? AmbientRecord(ambientIndex) :
                            factionIndex * kGangTestCarsPerFaction + (patrolCar ? kGangTestVansPerFaction : 0);

    const int recordCount = ambient ? 1 : (patrolCar ? kGangTestPatrolsPerFaction : kGangTestVansPerFaction);

    RefreshFleet();
    // A tank occupies a paid transport record. Never borrow ambient records.
    if (tank)
    {
        for (int i = 0; i < recordCount; ++i)
        {
            const auto& unit = gGangTestCarRecords[firstRecord + i];
            Car* active = unit.generation == GameGeneration() ? FleetCar(unit.carId) : nullptr;
            if (active && active->IsTank() && !IsWrecked(active))
                return "Your faction already has a tank deployed.";
        }
    }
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
        return patrolCar ? "Your faction has reached its patrol car limit." : "Your faction has reached its transport limit.";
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

    const bool yakuzaTransport = !tank && !patrolCar && memcmp(gang->mName, "yaku", 4) == 0;
    const int vanCandidates[] = {yakuzaTransport ? car_model_enum::LIMO : -1,
                                 memcmp(gang->mName, "loon", 4) == 0 ? car_model_enum::ISETLIMO : -1,

                                 car_model_enum::VAN,
                                 car_model_enum::bank_van,
                                 car_model_enum::TVVAN,
                                 car_model_enum::SWATVAN};

    const int patrolCandidates[] = {kGangTestFactions[factionIndex].patrolModel};

    const int tankCandidates[] = {car_model_enum::TANK};
    const int* candidates = tank ? tankCandidates : (patrolCar ? patrolCandidates : vanCandidates);

    const int candidateCount =
        tank ? 1 : patrolCar ? sizeof(patrolCandidates) / sizeof(patrolCandidates[0]) : sizeof(vanCandidates) / sizeof(vanCandidates[0]);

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

        if (FleetDiagnosticsEnabled())
        {
            printf("gang vehicle: model %d supports %d passengers\n", candidate, capacity);
        }

        if (tank || capacity > bestCapacity)
        {
            model = candidate;
            bestCapacity = capacity;
        }

        // Prefer Downtown's regular limo even with fewer seats. The phone
        // already prorates the bill for the crew that actually boards.
        if (capacity >= requestedPassengers ||
            (yakuzaTransport && candidate == car_model_enum::LIMO && capacity > 0))
        {
            break;
        }
    }

    if (model < 0)
    {
        if (tank)
            return "Tank unavailable on this map.";
        return patrolCar ? "No suitable patrol car available." : "No suitable transport available.";
    }

    if (!gPathFinder->FindNearbyTileMatchingSlopeType(ROAD, &x, &y, &z, true) || z == 0)
    {
        return "No suitable road nearby.";
    }

    if (!gMap_0x370->GetBlock(x, y, z - 1))
    {
        return "No valid road block nearby.";
    }

    if (ambient)
    {
        // Do not materialize beside a player or on top of traffic.
        for (int i = 0; i < MAX_PLAYERS; ++i)
        {
            Ped* p = InGamePed(i);
            if (p && abs((int)p->get_cam_x().ToUInt8() - x) <= 12 &&
                abs((int)p->get_cam_y().ToUInt8() - y) <= 12)
            {
                return "Player near patrol start.";
            }
        }
        for (Car* other = gCar_BC_Pool->mPool.mpPrev; other; other = other->mpNext)
        {
            if (other->mCarSprite && Near(other->mCarSprite, Fix16((int)x).mValue + 8192,
                                          Fix16((int)y).mValue + 8192, Fix16(2).mValue))
            {
                return "Patrol start occupied.";
            }
        }
    }

    Car* car = gCarManager_6C->SpawnCarAtRoadDirection(model, x, y, z);

    if (!car)
    {
        return "No clear route for reinforcements.";
    }

    car->IncrementCarStats(car_kind::mission_car_8);
    if (tank)
    {
        AttachedSprite* turret = car->mAttachments.GetSpriteForModel(objects::tank_cannon_148);
        if (!car->IsTank() || !turret || !turret->mpSprite ||
            !gWeapon_8->find(car, weapon_type::tank_main_gun))
        {
            car->DespawnSoon();
            return "Tank cannon unavailable. Try again later.";
        }
    }

    record = GangTestCarRecord {};
    record.generation = GameGeneration();
    record.carId = (u32)car->mCarId;
    record.ambient = ambient;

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
        record = GangTestCarRecord {};
        car->DespawnSoon();
        return "Unable to allocate gang driver.";
    }

    configureCrew(driver);

    driver->set_occupation(ped_ocupation_enum::gang_driver_42);

    driver->SpawnPedInCar(car);
    if (tank && (driver->mCar != car || car->mDriver != driver))
    {
        record = GangTestCarRecord {};
        car->DespawnSoon();
        return "Tank driver unavailable.";
    }
    if (!ambient)
        gGangTestCarSelections[slot] = {GameGeneration(), recordIndex};
    record.driverId = (int)driver->get_id();
    RegisterFleetCrew(driver, factionIndex);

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
        RegisterFleetCrew(passenger, factionIndex);

        ++crewCount;

        if (FleetDiagnosticsEnabled())
        {
            printf("gang vehicle: passenger %d assigned to car %u\n", (int)passenger->get_id(), (unsigned)car->mCarId);
        }
    }

    // Match TrafficSpawner, including models without ordinary paint choices.
    const FleetStyle& style = kGangTestFactions[factionIndex];
    const u8 remap = (u8)gang->mGangCarRemap == 0xFF ? style.remap : (u8)gang->mGangCarRemap;
    const u8 icon = gang->mArrowColour >= 1 && gang->mArrowColour <= 7 ? gang->mArrowColour : style.icon;
    // The tank hull and tracks use their own sprite palette. The faction
    // emblem is a separate attachment and still replicates normally.
    if (tank)
        car->mCarSprite->SetPaletteSprites();
    else
        car->mCarSprite->SetRemap(remap);
    car->AttachGangIcon(icon);
    if (yakuzaTransport && FleetDiagnosticsEnabled())
    {
        printf("gang transport: yaku car=%u model=%d seats=%d crew=%d icon=%d\n",
               (unsigned)record.carId, model, capacity, crewCount, (int)icon);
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
    return "Gang vehicle dispatched. Crew: " + std::to_string(crewCount);
}

// Check Downtown territory names before using its fixed road starts.
bool DowntownPatrolMap()
{
    const auto matches = [](int x, int y, const char* name) {
        const gmp_map_zone* zone = gMap_0x370->GetZoneAtPosOfType(x, y, Gang_14);
        return zone && zone->mNameLength >= 4 && memcmp(zone->mName, name, 4) == 0;
    };
    return matches(219, 70, "zaib") && matches(40, 44, "loon") && matches(50, 178, "yaku");
}

struct AmbientSchedule
{
    long long due = 0;
    bool active = false;
};

void MaintainAmbientPatrols()
{
    using namespace net::engine;
    static const bool enabled = [] {
        // Downtown Gang Warfare hosts can opt out before starting the server.
        const char* value = getenv("REG2_GW_AMBIENT");
        return !value || strcmp(value, "0") != 0;
    }();
    if (!enabled || !gGangPool_CA8 || !gGame_0x40 || !gCar_BC_Pool || !gCarManager_6C ||
        !gPathFinder || !gMap_0x370 || !gGtx_0x106C)
    {
        return;
    }

    // Downtown road starts observed during dispatch tests. Use the native road finder.
    struct Start { u8 x, y; };
    static constexpr Start starts[kGangTestFactionCount] = {{189, 67}, {70, 32}, {68, 177}};
    static AmbientSchedule timers[kAmbientCount];
    static int generation = -1;
    static std::minstd_rand random;
    static bool downtown = false;
    const long long now = GameNowUs();
    const int current = GameGeneration();
    if (generation != current)
    {
        generation = current;
        downtown = DowntownPatrolMap();
        // Separate random stream so scheduling does not consume simulation RNG.
        random.seed((unsigned)now ^ ((unsigned)current * 2654435761u));
        for (AmbientSchedule& timer : timers)
        {
            timer = {now + std::uniform_int_distribution<int>(15, 60)(random) * 1000000LL, false};
        }
    }

    if (!downtown)
    {
        return;
    }
    for (int index = 0; index < kAmbientCount; ++index)
    {
        const int i = index / kAmbientPerFaction;
        AmbientSchedule& timer = timers[index];
        const GangTestCarRecord& unit = gGangTestCarRecords[AmbientRecord(index)];
        if (unit.generation == current)
        {
            timer.active = true;
            continue;
        }
        if (timer.active)
        {
            timer.active = false;
            const int delay = std::uniform_int_distribution<int>(90, 180)(random);
            timer.due = now + delay * 1000000LL;
            if (FleetDiagnosticsEnabled())
            {
                printf("gang ambient: %.4s retired, replacement in %d s\n", kGangTestFactions[i].name, delay);
            }
            continue;
        }
        if (now < timer.due)
        {
            continue;
        }

        timer.due = now + 10000000LL;
        Gang* gang = gGangPool_CA8->FindGangByName(reinterpret_cast<const char_type*>(kGangTestFactions[i].name));
        if (!gang || !gang->mUsed ||
            gangwarfare::GangGeneratorsRemaining(kGangTestFactions[i].name) <= 0)
        {
            continue;
        }
        int crew = 0;
        const std::string result = DispatchFleetCar(gang, i, GangVehicleKind::PatrolCar, -1, &crew,
                                                    starts[i].x, starts[i].y, 2, index);
        timer.active = crew > 0;
        if (timer.active || FleetDiagnosticsEnabled())
        {
            printf("gang ambient: %.4s car=%u %s\n", kGangTestFactions[i].name, (unsigned)unit.carId, result.c_str());
        }
    }
}
} // namespace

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

    u8 x = caller->get_cam_x().ToUInt8(), y = caller->get_cam_y().ToUInt8(), z = caller->get_cam_z().ToUInt8();
    // Keep the Downtown Loonies tank and both reinforcements on the same
    // road request. Native routing still chooses an unseen, clear start.
    if (kind == GangVehicleKind::Tank && memcmp(gang->mName, "loon", 4) == 0 &&
        x >= 40 && x <= 82 && y < 32 && DowntownPatrolMap())
    {
        x = 62;
        y = 34;
        z = 2;
    }
    int crew = 0;
    const std::string result = DispatchFleetCar(gang, factionIndex, kind, slot, &crew, x, y, z);
    if (spawnedCrew)
        *spawnedCrew = crew;
    if (!crew || kind != GangVehicleKind::Tank)
        return result;

    // Same road request, independent patrol AI. Recheck capacity before each
    // optional car and leave the last mission slot free for other jobs.
    const auto selection = gGangTestCarSelections[slot];
    int backup = 0;
    while (backup < 2 && gCarManager_6C->CanAllocateCarOfKindWithSpare(car_kind::mission_car_8))
    {
        int riders = 0;
        DispatchFleetCar(gang, factionIndex, GangVehicleKind::PatrolCar, slot, &riders, x, y, z);
        if (!riders)
            break;
        ++backup;
    }
    gGangTestCarSelections[slot] = selection;
    return "Tank dispatched. Patrol cars: " + std::to_string(backup) + ".";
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

    if (action == GangCarAction::Drill)
    {
        return BeginDrill(record, driver, car);
    }
    if (record.drillUntilUs && (action == GangCarAction::Park || action == GangCarAction::Resume))
    {
        return "Drill in progress.";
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
namespace
{
// Run once on the authoritative fleet tick. The native chase owns the hull,
// while the turret follows the same rival using the tank's own turn rate.
void UpdateTankGun(GangTestCarRecord& unit, Ped* driver)
{
    using namespace net::engine;
    if (!driver || !driver->mCar || !driver->mCar->IsTank() ||
        (u32)driver->mCar->mCarId != unit.carId || driver->mCar->mDriver != driver ||
        driver->mPlayer || driver->isDead() || driver->mPedState1 != ped_state_1::in_car_10 ||
        InCarTransition(driver) || unit.parked || unit.drillUntilUs)
        return;
    Car* car = driver->mCar;
    if (!car->mCarSprite || car->IsDespawning() || car->IsMarkedForDespawn() || IsWrecked(car) ||
        car->mDamageLevel >= 3 || FireLevel(car->mDamage) || car->mExploderTimer)
        return;

    AttachedSprite* mount = car->mAttachments.GetSpriteForModel(objects::tank_cannon_148);
    Weapon* gun = gWeapon_8->find(car, weapon_type::tank_main_gun);
    if (!mount || !mount->mpSprite || !gun)
        return;

    // The native tank weapon counts down inside pull_trigger. A nonzero
    // timer takes only the countdown branch, including while turning.
    const bool cooling = gun->mReloadTimer != 0;
    if (cooling)
        gun->pull_trigger();
    if (driver->get_objective() != objectives_enum::kill_char_any_means_19)
        return;
    Ped* target = driver->get_objective_target_ped();
    if (!target || target == driver || !target->IsActive() || target->isDead() ||
        target->mCar == car || target->IsInvisibleOnFoot_433DA0() ||
        !target->mpGang || !target->mpGang->mUsed || !driver->mpGang ||
        driver->mpGang == target->mpGang || !driver->mpGang->IsHostileToGang(target->mpGang->mGangIdx))
        return;

    Sprite* turret = mount->mpSprite;
    Fix16 x = target->get_cam_x(), y = target->get_cam_y(), z = target->get_cam_z();
    const float dx = x.ToFloat() - turret->mXy.x.ToFloat();
    const float dy = y.ToFloat() - turret->mXy.y.ToFloat();
    const float dz = z.ToFloat() - car->mCarSprite->mZpos.ToFloat();
    const float range2 = dx * dx + dy * dy;
    if (range2 < 0.01f || range2 > 144.0f)
        return;
    Ang16 wanted = Fix16::atan2_fixed(y - turret->mXy.y, x - turret->mXy.x);
    Ang16 current = turret->mRotation;
    const int error = ComputeShortestAngleDelta(current, wanted).rValue;
    if (error > 10)
    {
        car->HandleRoofTurretRotation(Ang16::IsAngleAhead(&current, &wanted));
        return;
    }
    if (cooling)
        return;
    if (range2 < 4.0f || dz < -0.75f || dz > 0.75f)
        return;
    if (!gMap_0x370->IsProbePathClear(Fix16(256, 0), Fix16(4096, 0), Fix16(256, 0),
            turret->mXy.x, turret->mXy.y, car->mCarSprite->mZpos, x, y, z))
        return;
    if (!driver->mPedRefIdx)
        driver->mPedRefIdx = gPedRefTable_7F8->AllocForPed(driver->get_id());
    if (!driver->mPedRefIdx)
        return;
    gun->pull_trigger();
}
}

void net::engine::MaintainGangTestCars()
{
    if (!GangWarfareEnabled() || !gPedManager)
    {
        return;
    }

    RefreshFleet();
    MaintainAmbientPatrols();
    BrakeAmbientDuels();
    for (GangTestCarRecord& record : gGangTestCarRecords)
    {
        if (record.generation != GameGeneration())
        {
            continue;
        }

        // Look for rival gang members while patrolling.
        Ped* patrolDriver = gPedManager->PedById(record.driverId);

        patrolDriver = TryDriverSuccession(record, patrolDriver);
        if (record.driverGraceUs && patrolDriver && !patrolDriver->isDead() &&
            (!patrolDriver->GetOffscreenCounter() || (patrolDriver->mCar && !patrolDriver->mGameObject)))
        {
            record.driverGraceUs = 0;
        }
        TraceFleet(record, patrolDriver, nullptr);
        const bool drilling = UpdateDrill(record, patrolDriver);
        const bool pickup = record.pickupSlot >= 0 && record.waitUntilUs && patrolDriver &&
                            patrolDriver->get_objective() == objectives_enum::wait_in_car_27;
        // Tank crews stay aboard, including during the burn countdown.
        const bool tankDriver = gangwarfare::IsFleetTankDriver(patrolDriver);
        const bool evacuating = !tankDriver && EvacuateFleetDriver(record, patrolDriver);
        const bool waiting = WaitForCrew(record, patrolDriver);
        const int resumeSlot = pickup && !waiting ? record.pickupSlot : -1;
        if (record.pickupSlot >= 0)
        {
            Ped* rival = InGamePed(record.pickupSlot);
            if (!waiting || !rival || rival->isDead() || GetPlayer(record.pickupSlot)->mWastedOrBusted)
                record.pickupSlot = -1;
        }
        if (!drilling && !waiting && !evacuating)
        {
            RecoverDriver(record, patrolDriver);
        }
        // A fresh target scan must not undo the crew wait in the same tick.
        if (!drilling && !evacuating && !record.parked && patrolDriver && !patrolDriver->isDead() && patrolDriver->mpGang && patrolDriver->mpGang->mUsed && patrolDriver->mCar &&
            !InCarTransition(patrolDriver) && patrolDriver->mCar->mDriver == patrolDriver &&
            ((u32)patrolDriver->mCar->mCarId == record.carId ||
             (record.otherCarId && (u32)patrolDriver->mCar->mCarId == record.otherCarId &&
              !patrolDriver->mPlayer && patrolDriver->get_occupation() == ped_ocupation_enum::gang_driver_42 &&
              !CrewFighting(patrolDriver) && CanPatrolAlternate(patrolDriver->mCar))) &&
            !patrolDriver->mCar->IsDespawning() && patrolDriver->mCar->mAI &&
            !waiting && patrolDriver->get_objective() == objectives_enum::patrol_in_car_43)
        {
            Ped* target = patrolDriver->FindGangPatrolTarget();
            if (!target && resumeSlot >= 0)
                target = PickupRival(record, patrolDriver, resumeSlot);

            if (target && target != patrolDriver && !target->isDead() && target->mpGang && target->mpGang->mUsed &&
                target->mCar != patrolDriver->mCar && memcmp(target->mpGang->mName, patrolDriver->mpGang->mName, 4) != 0)
            {
                patrolDriver->SetObjective2(objectives_enum::no_obj_0);
                // Clearing the internal order selects walking, even in a car.
                // Resolve it with the native car-aware rule before goal 19,
                // which otherwise inherits walking and blocks driver sync.
                patrolDriver->SetStatesForObjective(false);

                patrolDriver->SetObjective(objectives_enum::kill_char_any_means_19);

                patrolDriver->set_objective_target_ped(target);

                if (FleetDiagnosticsEnabled())
                {
                    printf("gang vehicle: driver %d pursuing rival %d\n", record.driverId, (int)target->get_id());
                }
            }
        }

        if (tankDriver && !drilling && !waiting)
            UpdateTankGun(record, patrolDriver);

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
                    if (seat.pursuitExit && !drilling && !record.parked && !record.drillUntilUs)
                    {
                        seat.searchUntilUs = GameNowUs() + 1500000LL;
                        seat.nextSearchUs = 0;
                    }
                    seat.pursuitExit = false;

                    if (FleetDiagnosticsEnabled())
                    {
                        printf("gang vehicle: passenger %d deployed\n", seat.id);
                    }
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

            if (DriverBoarding(driver, car) || car->GetVelocity() != Fix16(0))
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
            TraceFleet(record, driver, "exit-order");
            if (FleetDiagnosticsEnabled())
            {
                printf("gang trace: ordering passenger %d out of %u\n", seat.id, (unsigned)record.carId);
            }
            seat.pursuitExit = !drilling && !record.drillUntilUs && !record.parked &&
                               driver && !driver->isDead() && !driver->mPlayer &&
                               driver->mpGang && driver->mpGang == passenger->mpGang &&
                               (driver->get_objective() == objectives_enum::kill_char_any_means_19 || CrewFighting(driver));
            StartLeaving(passenger);
            passenger->set_target_car_door((u8)door);
            seat.exitOrdered = true;

        }
    }
}
