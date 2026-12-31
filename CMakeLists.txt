cmake_minimum_required(VERSION 3.21)
project(rudo VERSION 0.9.0 DESCRIPTION "A flow language for small local models" LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(PROJECT_IS_TOP_LEVEL AND NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

add_library(rudo_warnings INTERFACE)
if(MSVC)
  target_compile_options(rudo_warnings INTERFACE /W4 /utf-8)
else()
  target_compile_options(rudo_warnings INTERFACE -Wall -Wextra -Wshadow)
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 14)
    target_compile_options(rudo_warnings INTERFACE -Wno-maybe-uninitialized)  # false alarms in std::variant
  endif()
endif()

option(RUDO_SANITIZE "Build with ASan and UBSan (Linux and macOS)" OFF)
if(RUDO_SANITIZE)
  target_compile_options(rudo_warnings INTERFACE -fsanitize=address,undefined -fno-omit-frame-pointer)
  target_link_options(rudo_warnings INTERFACE -fsanitize=address,undefined)
endif()

# The library: everything but the command line. Only console_*, net_* and process_* depend on the operating system.
# To embed rudo in another C++ program, link rudo::core (docs/embedding.md).
if(WIN32)
  set(RUDO_OTHER_OS posix)
else()
  set(RUDO_OTHER_OS win)
endif()
file(GLOB RUDO_CORE_SOURCES CONFIGURE_DEPENDS
  src/client/*.cpp src/core/*.cpp src/lang/*.cpp src/project/*.cpp src/runtime/*.cpp src/eval/*.cpp src/platform/*.cpp)
list(FILTER RUDO_CORE_SOURCES EXCLUDE REGEX "_${RUDO_OTHER_OS}\\.cpp$")
add_library(rudo_core STATIC ${RUDO_CORE_SOURCES})
add_library(rudo::core ALIAS rudo_core)
target_include_directories(rudo_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(rudo_core PRIVATE rudo_warnings)
set_source_files_properties(src/core/version.cpp PROPERTIES COMPILE_DEFINITIONS RUDO_VERSION="${PROJECT_VERSION}")
if(WIN32)
  target_link_libraries(rudo_core PUBLIC ws2_32)
endif()

# As a dependency of another project, rudo offers rudo::core and, if requested with RUDO_CLI, the executable.
option(RUDO_CLI "Build the rudo executable" ${PROJECT_IS_TOP_LEVEL})
if(NOT RUDO_CLI)
  return()
endif()

file(GLOB RUDO_CLI_SOURCES CONFIGURE_DEPENDS src/cli/*.cpp)
add_executable(rudo ${RUDO_CLI_SOURCES})
target_link_libraries(rudo PRIVATE rudo_warnings rudo_core)
if(MINGW)
  target_link_options(rudo PRIVATE -static)  # the distributed .exe needs no DLL
endif()
if(WIN32)  # paths, arguments and variables in UTF-8: folders with accents (Windows 10 1903 or later)
  if(MSVC)
    target_sources(rudo PRIVATE src/platform/rudo.manifest)
  else()
    enable_language(RC)
    target_sources(rudo PRIVATE src/platform/rudo.rc)
  endif()
endif()

if(NOT PROJECT_IS_TOP_LEVEL)
  return()
endif()

# --- install and packages (cpack) ---
include(GNUInstallDirs)
install(TARGETS rudo RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES LICENSE README.md CHANGELOG.md SECURITY.md DESTINATION ${CMAKE_INSTALL_DOCDIR})
install(DIRECTORY docs/ DESTINATION ${CMAKE_INSTALL_DOCDIR}/docs)
install(DIRECTORY clients/ DESTINATION ${CMAKE_INSTALL_DATADIR}/rudo/clients PATTERN "__pycache__" EXCLUDE)

# The package carries its own installer; `cmake --install` does not copy it.
if(WIN32)
  set(RUDO_INSTALLERS install.ps1 install.cmd)
else()
  set(RUDO_INSTALLERS install.sh)
endif()
foreach(script ${RUDO_INSTALLERS})
  install(CODE "if(CMAKE_INSTALL_PREFIX MATCHES _CPack_Packages)
    file(INSTALL \"${CMAKE_CURRENT_SOURCE_DIR}/${script}\" DESTINATION \"\${CMAKE_INSTALL_PREFIX}\" USE_SOURCE_PERMISSIONS)
  endif()")
endforeach()

string(TOLOWER "${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}" RUDO_PLATFORM)
string(REPLACE "amd64" "x86_64" RUDO_PLATFORM "${RUDO_PLATFORM}")
set(CPACK_PACKAGE_NAME rudo)
set(CPACK_PACKAGE_VENDOR "rudo")
set(CPACK_PACKAGE_FILE_NAME "rudo-${PROJECT_VERSION}-${RUDO_PLATFORM}")
set(CPACK_STRIP_FILES ON)
if(WIN32)
  set(CPACK_GENERATOR ZIP)
else()
  set(CPACK_GENERATOR TGZ)
endif()
include(CPack)

# --- tests ---
option(RUDO_TESTS "Build the tests" ${PROJECT_IS_TOP_LEVEL})
if(RUDO_TESTS)
  enable_testing()

  # Each tests/test_<name>.cpp is one test program. The model and the processes are fake except in
  # `net` and `proc`, which use the real system.
  foreach(name json flow check llm batch metrics program language exec fuzz project net proc)
    add_executable(test_${name} tests/test_${name}.cpp)
    target_link_libraries(test_${name} PRIVATE rudo_warnings rudo_core)
    target_compile_definitions(test_${name} PRIVATE RUDO_ROOT="${CMAKE_SOURCE_DIR}")
    add_test(NAME ${name} COMMAND test_${name})
  endforeach()
  add_executable(rudo_helper tests/helper.cpp)
  if(MINGW)
    target_link_options(rudo_helper PRIVATE -static)  # it is launched with an empty environment
    target_link_options(test_proc PRIVATE -static)
  endif()
  add_executable(rudo_client tests/client.cpp)
  target_link_libraries(rudo_client PRIVATE rudo_core)
  target_compile_definitions(test_proc PRIVATE RUDO_HELPER="$<TARGET_FILE:rudo_helper>")
  add_dependencies(test_proc rudo_helper)

  # End to end: the executable against a fake Ollama.
  find_package(Python3 COMPONENTS Interpreter)
  if(Python3_FOUND)
    add_test(NAME e2e COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/e2e.py $<TARGET_FILE:rudo>)
  endif()

  # With the real Ollama: run by hand.
  add_executable(test_ollama_real tests/test_ollama_real.cpp)
  target_link_libraries(test_ollama_real PRIVATE rudo_core)
endif()
