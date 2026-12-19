#pragma once
#include <windows.h>

namespace srhook {

// The original opened "SRHook.log" in append mode and kept an "enabled" flag, but never wrote to it.
class Log {
public:
    bool Open(const char* path);
    void SetEnabled(bool enabled) { enabled_ = enabled; }
    void Close();
    void Printf(const char* fmt, ...);

private:
    HANDLE     file_    = INVALID_HANDLE_VALUE;
    bool       enabled_ = true;
};

extern Log g_log;

} // namespace srhook

#ifdef SRHOOK_VERBOSE_LOG
#define SRHOOK_LOG(...) ::srhook::g_log.Printf(__VA_ARGS__)
#else
#define SRHOOK_LOG(...) ((void)0)
#endif
