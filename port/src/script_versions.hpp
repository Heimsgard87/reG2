// The 9.6 single player scripts (1999 CD, 2004 freeware) read as the official V10.3 patch's (port/docs/script_versions.md)
#pragma once
#include "script_versions_data.hpp"
#include <vector>

namespace ScriptVersions
{
// Data file <path>'s bytes in <pBytes>, V10.3's for a 9.6 single player script; false if it cannot be read
bool Read(const char* path, std::vector<uint8_t>* pBytes);

// <entry>'s new file made from <old>; false unless its size and CRC are the entry's
bool Convert(const ScriptVersionsData::Entry& entry, const std::vector<uint8_t>& old, std::vector<uint8_t>* pNew);

// Reads a script file in parts, as File::Global_Read does
class File
{
  public:
    bool Open(const char* path);
    bool Read(void* pBuffer, size_t size);
    // The rest of the file, at most maxSize bytes; false if more remain
    bool ReadRemainder(void* pBuffer, size_t maxSize, size_t* pRead);
    uint32_t Crc() const;

  private:
    std::vector<uint8_t> mBytes;
    size_t mPos = 0;
};
} // namespace ScriptVersions
