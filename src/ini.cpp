#include "srhook/ini.h"

namespace srhook {

bool Ini::Open(const char* path)
{
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    CloseHandle(h);
    path_ = path;
    return true;
}

int Ini::ReadInt(const char* section, const char* key, int defaultValue, bool writeDefault) const
{
    if (!path_)
        return defaultValue;

    constexpr UINT kMissing = 0xBAADF00D; // sentinel used by the original
    const UINT v = GetPrivateProfileIntA(section, key, kMissing, path_);
    if (v != kMissing)
        return static_cast<int>(v);

    if (writeDefault) {
        char buf[0x20];
        wsprintfA(buf, "%d", defaultValue);
        WritePrivateProfileStringA(section, key, buf, path_);
    }
    return defaultValue;
}

} // namespace srhook
