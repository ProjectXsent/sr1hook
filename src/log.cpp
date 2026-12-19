#include "srhook/log.h"
#include <cstdarg>

namespace srhook {

Log g_log;

bool Log::Open(const char* path)
{
    file_ = CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                        OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    return file_ != INVALID_HANDLE_VALUE;
}

void Log::Close()
{
    if (file_ != INVALID_HANDLE_VALUE) { CloseHandle(file_); file_ = INVALID_HANDLE_VALUE; }
}

void Log::Printf(const char* fmt, ...)
{
    if (file_ == INVALID_HANDLE_VALUE || !enabled_)
        return;
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = wvsprintfA(buf, fmt, ap);   // user32: no CRT dependency (no floats)
    va_end(ap);
    if (n < 0) return;
    if (n > static_cast<int>(sizeof(buf)) - 2) n = static_cast<int>(sizeof(buf)) - 2;
    buf[n++] = '\n';
    DWORD written = 0;
    WriteFile(file_, buf, static_cast<DWORD>(n), &written, nullptr);
}

} // namespace srhook
