#include "mission_hud.hpp"
#include "../internal.hpp"
#include "Source/Hud.hpp"

#include <chrono>
#include <cstdio>

namespace net::engine::gangwarfare
{
namespace
{
using Clock = std::chrono::steady_clock;

int gTargetGeneration = -1;
int gTargetX = 0;
int gTargetY = 0;
int gTargetZ = 0;

bool gTargetActive = false;
bool gWasShowingMission = false;

Clock::time_point gLastUpdate;
}

void SetMissionArrowTarget(int x, int y, int z)
{
    if (!gTargetActive)
    {
        printf("gang mission HUD: target received\n");
    }

    gTargetX = x;
    gTargetY = y;
    gTargetZ = z;
    gTargetActive = true;
    gTargetGeneration = GameGeneration();
    gLastUpdate = Clock::now();
}

void ClearMissionArrow()
{
    gTargetActive = false;
}

void UpdateMissionArrow()
{
    if (gTargetGeneration != GameGeneration() ||
        !GangWarfareEnabled() ||
        MapChangePending() ||
        Clock::now() - gLastUpdate >
            std::chrono::seconds(3))
    {
        ClearMissionArrow();
    }
}

bool UpdateMissionWaypoint(Hud_Arrow& arrow)
{
    UpdateMissionArrow();

    if (!gTargetActive)
    {
        if (gWasShowingMission)
        {
            arrow.ClearTargets();
            gWasShowingMission = false;
        }

        return false;
    }

    if (arrow.HasNeitherTarget())
        {
        arrow.PortStart(-1);
        }

        arrow.SetArrowColour(4);
        arrow.mTargets.mArrowSprtIdx = 0;

    if (!gWasShowingMission || arrow.HasNeitherTarget())
    {
        arrow.PortStart(-1);
        arrow.SetArrowColour(4);
        arrow.mTargets.mArrowSprtIdx = 0;

        printf("gang mission HUD: waypoint activated\n");
    }

    gWasShowingMission = true;

    arrow.SetArrowAim(
        Raw(gTargetX),
        Raw(gTargetY),
        Raw(gTargetZ));

    arrow.Service();
    return true;
}

} // namespace net::engine::gangwarfare