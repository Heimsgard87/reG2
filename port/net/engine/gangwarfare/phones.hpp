#pragma once

namespace net::engine::gangwarfare
{
struct GangServicePhone
{
    const char* gangName;
    const char* displayName;

    int x, y, z;

    int rotationDegrees;
    int objectId;
};

void ConfigureGangPhones(const char* gangName);
const GangServicePhone* FindGangPhone(int phoneId);
} // namespace net::engine::gangwarfare
