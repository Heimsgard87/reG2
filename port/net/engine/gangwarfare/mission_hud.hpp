#pragma once

class Hud_Arrow;

namespace net::engine::gangwarfare
{
void SetMissionArrowTarget(int x, int y, int z);
void ClearMissionArrow();
void UpdateMissionArrow();

bool UpdateMissionWaypoint(Hud_Arrow& arrow);
}