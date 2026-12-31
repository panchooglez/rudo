// host.hpp · the system rudo was built for.
#pragma once

#include <array>

namespace rudo {

#if defined(_WIN32)
inline constexpr bool kWindows = true;
inline constexpr const char* kPlatform = "windows";
#elif defined(__APPLE__)
inline constexpr bool kWindows = false;
inline constexpr const char* kPlatform = "macos";
#else
inline constexpr bool kWindows = false;
inline constexpr const char* kPlatform = "linux";
#endif

inline constexpr char kPathListSeparator = kWindows ? ';' : ':';

#if defined(__aarch64__) || defined(_M_ARM64)
inline constexpr const char* kArchitecture = "arm64";
#elif defined(__x86_64__) || defined(_M_X64)
inline constexpr const char* kArchitecture = "x86_64";
#else
inline constexpr const char* kArchitecture = "another architecture";
#endif

// The variables that system components (voices, codecs, temporary folders, the language) usually need:
// what `"env": "system"` gives a program of rudo.json. None of them carries secrets.
#if defined(_WIN32)
inline constexpr std::array kSystemVariables{"SystemRoot", "windir",  "SystemDrive",  "ProgramData",  "ProgramFiles", "PATH",
                                             "TEMP",       "TMP",     "USERPROFILE",  "APPDATA",      "LOCALAPPDATA"};
#else
inline constexpr std::array kSystemVariables{"PATH", "HOME", "TMPDIR", "LANG", "LC_ALL", "XDG_RUNTIME_DIR"};
#endif

}  // namespace rudo
