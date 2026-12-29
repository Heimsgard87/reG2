#pragma once

class Ped;

namespace net::engine::gangwarfare
{
bool KeepFleetPedOffscreen(Ped* ped);
bool DisableFleetChaseSnap(Ped* ped);
void TraceFleetDeath(int slot, Ped* victim, Ped* killer, int owner, int credit);
bool KeepFleetPursuit(Ped* ped);
bool IsUndamagedPatrolDriver(Ped* ped);
inline constexpr int kGangTestMaxPassengers = 4;
}
