#pragma once

namespace net::engine::gangwarfare
{
struct GangRecruitmentPhone
{
    const char* gangName;
    const char* displayName;

    int x, y, z;
    int spawnX, spawnY, spawnZ;

    int rotationDegrees;
    int objectId;
};

void ConfigureGangPhones(const char* gangName);
const GangRecruitmentPhone* FindGangPhone(int phoneId);
} // namespace net::engine::gangwarfare
