#pragma once
#include <windows.h>

namespace srhook {

// Thin wrapper over GetPrivateProfileInt / WritePrivateProfileString, same behaviour as the original:
// if the key is absent the default is returned and (optionally) written back to the file.
class Ini {
public:
    // Succeeds only if the file already exists. The path is not copied; it must outlive the object.
    bool Open(const char* path);
    int  ReadInt(const char* section, const char* key, int defaultValue, bool writeDefault) const;

private:
    const char* path_ = nullptr;
};

} // namespace srhook
