cmake_minimum_required(VERSION 3.16)
project(memscope VERSION 1.1.0 LANGUAGES CXX)

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
  set(MEMSCOPE_TOP_LEVEL ON)
else()
  set(MEMSCOPE_TOP_LEVEL OFF)
endif()
option(MEMSCOPE_BUILD_TESTS "Build the tests" ${MEMSCOPE_TOP_LEVEL})
option(MEMSCOPE_INSTALL "Create install targets" ${MEMSCOPE_TOP_LEVEL})

if(MEMSCOPE_TOP_LEVEL AND NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

option(MEMSCOPE_MACOS_MALLOC "macOS: also track malloc (experimental)" OFF)
option(MEMSCOPE_WITH_CLANG "Build `scan --clang` (needs libclang)" OFF)

include(GNUInstallDirs)
find_package(Threads REQUIRED)

# The tool and the agent must sit side by side.
set(MEMSCOPE_OUTPUT_DIR ${PROJECT_BINARY_DIR}/bin/$<0:>)

function(memscope_configure target)
  target_compile_features(${target} PUBLIC cxx_std_17)
  set_target_properties(${target} PROPERTIES
    CXX_EXTENSIONS OFF
    RUNTIME_OUTPUT_DIRECTORY ${MEMSCOPE_OUTPUT_DIR}
    LIBRARY_OUTPUT_DIRECTORY ${MEMSCOPE_OUTPUT_DIR}
    ARCHIVE_OUTPUT_DIRECTORY ${MEMSCOPE_OUTPUT_DIR})
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /utf-8 /permissive-)
    target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
  endif()
endfunction()

# --- core ---
if(WIN32)
  set(MEMSCOPE_PLATFORM src/platform/windows_platform.cpp)
elseif(APPLE)
  set(MEMSCOPE_PLATFORM src/platform/macos_probe.cpp src/platform/posix_launcher.cpp)
else()
  set(MEMSCOPE_PLATFORM src/platform/linux_probe.cpp src/platform/posix_launcher.cpp)
endif()

add_library(memscope_core STATIC
  src/core/units.cpp src/core/history.cpp src/core/trend.cpp
  src/core/messages.cpp src/core/messages_tr.cpp
  src/platform/system_common.cpp ${MEMSCOPE_PLATFORM}
  src/analysis/lexer.cpp src/analysis/parser.cpp src/analysis/type_sizer.cpp src/analysis/allocation.cpp
  src/analysis/rules.cpp src/analysis/source_reader.cpp src/analysis/analyzer.cpp
  src/analysis/clang_layouts.cpp
  src/monitor/session.cpp
  src/report/agent_report.cpp src/report/verdict.cpp src/report/json.cpp
  src/report/json_value.cpp src/report/baseline.cpp src/report/sarif.cpp src/report/heap_growth.cpp
  src/report/profile_export.cpp
  src/ui/terminal.cpp src/ui/line_chart.cpp src/ui/monitor_views.cpp src/ui/presenters.cpp
  src/cli/arguments.cpp src/cli/config_file.cpp src/cli/help.cpp src/cli/common.cpp src/cli/commands.cpp src/cli/scan_command.cpp
  src/cli/run_command.cpp src/cli/check_command.cpp src/cli/attach_command.cpp src/cli/report_command.cpp
  src/cli/growth_command.cpp)
memscope_configure(memscope_core)
target_include_directories(memscope_core PUBLIC src)
target_link_libraries(memscope_core PUBLIC Threads::Threads $<$<PLATFORM_ID:Windows>:psapi>)

target_compile_definitions(memscope_core PUBLIC MEMSCOPE_VERSION="${PROJECT_VERSION}")

# Off by default: it ties the tool to one LLVM version.
if(MEMSCOPE_WITH_CLANG)
  file(GLOB MEMSCOPE_LLVM_DIRS /usr/lib/llvm-* /usr/lib/llvm*/ /opt/homebrew/opt/llvm /usr/local/opt/llvm)
  find_path(LIBCLANG_INCLUDE_DIR clang-c/Index.h HINTS ${MEMSCOPE_LLVM_DIRS} PATH_SUFFIXES include)
  find_library(LIBCLANG_LIBRARY NAMES clang libclang HINTS ${MEMSCOPE_LLVM_DIRS} PATH_SUFFIXES lib)
  if(NOT LIBCLANG_INCLUDE_DIR OR NOT LIBCLANG_LIBRARY)
    message(FATAL_ERROR "MEMSCOPE_WITH_CLANG needs libclang (Debian/Ubuntu: apt install libclang-dev)")
  endif()
  target_include_directories(memscope_core SYSTEM PRIVATE ${LIBCLANG_INCLUDE_DIR})
  target_link_libraries(memscope_core PRIVATE ${LIBCLANG_LIBRARY})
  target_compile_definitions(memscope_core PRIVATE MEMSCOPE_WITH_CLANG)
endif()

add_executable(memscope src/cli/main.cpp)
memscope_configure(memscope)
target_link_libraries(memscope PRIVATE memscope_core)

if(MINGW)
  target_link_options(memscope PRIVATE -static)  # run without DLL lookups
endif()

# --- agent ---
set(MEMSCOPE_AGENT_SOURCES agent/tracker.cpp agent/allocation_table.cpp agent/report_writer.cpp)
if(WIN32)
  add_library(memscope_agent STATIC ${MEMSCOPE_AGENT_SOURCES} agent/platform_windows.cpp agent/hooks_new_delete.cpp
              agent/hooks_malloc_windows.cpp)
  target_link_libraries(memscope_agent PUBLIC dbghelp)
elseif(APPLE)
  add_library(memscope_agent SHARED ${MEMSCOPE_AGENT_SOURCES} agent/platform_posix.cpp agent/hooks_new_delete.cpp
              agent/hooks_malloc_macos.cpp)
  if(MEMSCOPE_MACOS_MALLOC)
    target_compile_definitions(memscope_agent PRIVATE MEMSCOPE_MACOS_MALLOC)
  endif()
else()
  add_library(memscope_agent SHARED ${MEMSCOPE_AGENT_SOURCES} agent/platform_posix.cpp agent/hooks_malloc.cpp)
  # Keep compiler malloc assumptions away from the hooks.
  target_compile_options(memscope_agent PRIVATE -fno-builtin -fno-threadsafe-statics -fno-rtti -fno-exceptions
                         -fasynchronous-unwind-tables)
  target_link_libraries(memscope_agent PRIVATE ${CMAKE_DL_LIBS} Threads::Threads m)
  target_link_options(memscope_agent PRIVATE LINKER:--as-needed)  # no libstdc++ needed at run time
endif()
memscope_configure(memscope_agent)
add_library(memscope::agent ALIAS memscope_agent)

include(cmake/MemScope.cmake)

if(MEMSCOPE_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

if(MEMSCOPE_INSTALL)
  install(TARGETS memscope RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  # The tool looks for the agent in ../lib.
  install(TARGETS memscope_agent LIBRARY DESTINATION lib ARCHIVE DESTINATION lib)
  install(FILES LICENSE README.md DESTINATION share/memscope)

  # `cpack` builds the release archive.
  set(CPACK_PACKAGE_FILE_NAME "memscope-${PROJECT_VERSION}-${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}")
  if(WIN32)
    set(CPACK_GENERATOR ZIP)
  else()
    set(CPACK_GENERATOR TGZ)
  endif()
  include(CPack)
endif()
