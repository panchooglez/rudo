#include <sys/ioctl.h>
#include <unistd.h>

#include <cstdlib>
#include <string_view>

#include "platform/console.hpp"

namespace rudo {

Console::Console() = default;
Console::~Console() = default;

Terminal terminal_of(int stream) {
    if (!isatty(stream)) return {};
    const char* const no_color = std::getenv("NO_COLOR");
    const char* const term = std::getenv("TERM");
    Terminal terminal;
    terminal.color = !(no_color && *no_color) && term && std::string_view(term) != "dumb";
    winsize size{};
    if (ioctl(stream, TIOCGWINSZ, &size) == 0) terminal.columns = size.ws_col;
    return terminal;
}

}  // namespace rudo
