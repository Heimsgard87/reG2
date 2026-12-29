#pragma once

class Ped;

namespace net::engine::gangwarfare
{
bool KeepFleetPedOffscreen(Ped* ped);
bool DisableFleetChaseSnap(Ped* ped);
int GangDeathCredit(int slot, Ped* victim, Ped* killer, int owner, int credit);
bool KeepFleetPursuit(Ped* ped);
bool IsUndamagedPatrolDriver(Ped* ped);
inline constexpr int kGangTestMaxPassengers = 4;
}

// Independent fleet crew identity, retained after vehicle destruction.
namespace net {
namespace engine {
namespace gangwarfare {
int FleetCrewFaction(Ped* ped);
bool FleetFootThreat(int slot, unsigned int id, int& health);
void ForgetFleetCrew(Ped* ped);
}
}
}
