#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <io.h>
#include <windows.h>

#include <cstdlib>

#include "platform/console.hpp"

#ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
#define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#endif

namespace rudo {
namespace {

constexpr DWORD kStreams[] = {STD_OUTPUT_HANDLE, STD_ERROR_HANDLE};

}  // namespace

Console::Console() : code_page_(GetConsoleOutputCP()) {
    SetConsoleOutputCP(CP_UTF8);
    for (int i = 0; i < 2; ++i) {
        const HANDLE handle = GetStdHandle(kStreams[i]);
        if (!GetConsoleMode(handle, &modes_[i])) modes_[i] = 0;
        else SetConsoleMode(handle, modes_[i] | ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    }
}

Console::~Console() {
    for (int i = 1; i >= 0; --i) {  // backwards: both may be the same console, and the first one saw it untouched
        if (modes_[i]) SetConsoleMode(GetStdHandle(kStreams[i]), modes_[i]);
    }
    if (code_page_) SetConsoleOutputCP(code_page_);
}

Terminal terminal_of(int stream) {
    const HANDLE handle = reinterpret_cast<HANDLE>(_get_osfhandle(stream));
    DWORD mode = 0;
    if (!GetConsoleMode(handle, &mode)) return {};
    const char* const no_color = std::getenv("NO_COLOR");
    Terminal terminal;
    terminal.color = !(no_color && *no_color) && (mode & ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    CONSOLE_SCREEN_BUFFER_INFO info;
    if (GetConsoleScreenBufferInfo(handle, &info)) terminal.columns = info.srWindow.Right - info.srWindow.Left + 1;
    return terminal;
}

}  // namespace rudo
