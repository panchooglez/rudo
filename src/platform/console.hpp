// console.hpp · the console. rudo always writes UTF-8 and, in a terminal, colours; the Windows one needs
// to be told so. On exit it is left as it was.
#pragma once

namespace rudo {

class Console {
public:
    Console();
    ~Console();
    Console(const Console&) = delete;
    Console& operator=(const Console&) = delete;

private:
    unsigned code_page_ = 0;
    unsigned long modes_[2] = {0, 0};  // of stdout and stderr; 0 if they are not a console
};

// What is known of the place where a stream (1 = stdout, 2 = stderr) is written.
struct Terminal {
    bool color = false;  // a terminal that shows colours, and nobody asked for plain text (NO_COLOR)
    int columns = 0;     // 0 if it is not a terminal: nothing has to be cut
};
Terminal terminal_of(int stream);

}  // namespace rudo
