// See script_versions.hpp.
#include "script_versions.hpp"
#include "../net/core/crc32.hpp"
#include <stdio.h>
#include <string.h>

namespace
{
bool ReadFile(const char* path, std::vector<uint8_t>* pBytes)
{
    pBytes->clear();
    FILE* f = fopen(path, "rb");
    if (!f)
    {
        return false;
    }
    uint8_t buffer[1 << 14];
    size_t n;
    while ((n = fread(buffer, 1, sizeof(buffer), f)) > 0)
    {
        pBytes->insert(pBytes->end(), buffer, buffer + n);
    }
    fclose(f);
    return true;
}
} // namespace

bool ScriptVersions::Convert(const ScriptVersionsData::Entry& entry, const std::vector<uint8_t>& old, std::vector<uint8_t>* pNew)
{
    pNew->clear();
    pNew->reserve(entry.mNewSize);
    const uint16_t* pWord = entry.mWords;
    for (uint32_t i = 0; i < entry.mOpCount; i++)
    {
        const ScriptVersionsData::Op& op = entry.mOps[i];
        for (uint16_t k = 0; k < op.mLiterals; k++, pWord++)
        {
            pNew->push_back(static_cast<uint8_t>(*pWord));
            pNew->push_back(static_cast<uint8_t>(*pWord >> 8));
        }
        if ((op.mFrom + op.mCount) * 2u > old.size())
        {
            return false;
        }
        for (uint16_t k = 0; k < op.mCount; k++)
        {
            const uint8_t* p = &old[(op.mFrom + k) * 2u];
            const uint16_t word = static_cast<uint16_t>((p[0] | p[1] << 8) + op.mAdd);
            pNew->push_back(static_cast<uint8_t>(word));
            pNew->push_back(static_cast<uint8_t>(word >> 8));
        }
    }
    return pNew->size() == entry.mNewSize && net::Crc32(pNew->data(), pNew->size()) == entry.mNewCrc;
}

bool ScriptVersions::Read(const char* path, std::vector<uint8_t>* pBytes)
{
    if (!ReadFile(path, pBytes))
    {
        return false;
    }
    const uint32_t crc = net::Crc32(pBytes->data(), pBytes->size());
    for (size_t i = 0; i < ScriptVersionsData::kEntryCount; i++)
    {
        const ScriptVersionsData::Entry& entry = ScriptVersionsData::kEntries[i];
        if (entry.mOldCrc == crc && entry.mOldSize == pBytes->size())
        {
            std::vector<uint8_t> converted;
            if (Convert(entry, *pBytes, &converted))
            {
                pBytes->swap(converted);
            }
            break;
        }
    }
    return true;
}

bool ScriptVersions::File::Open(const char* path)
{
    mPos = 0;
    return ScriptVersions::Read(path, &mBytes);
}

bool ScriptVersions::File::Read(void* pBuffer, size_t size)
{
    if (size > mBytes.size() - mPos)
    {
        return false;
    }
    memcpy(pBuffer, &mBytes[mPos], size);
    mPos += size;
    return true;
}

bool ScriptVersions::File::ReadRemainder(void* pBuffer, size_t maxSize, size_t* pRead)
{
    *pRead = mBytes.size() - mPos;
    if (*pRead > maxSize)
    {
        return false;
    }
    if (*pRead)
    {
        memcpy(pBuffer, &mBytes[mPos], *pRead);
    }
    mPos = mBytes.size();
    return true;
}

uint32_t ScriptVersions::File::Crc() const
{
    return net::Crc32(mBytes.data(), mBytes.size());
}
