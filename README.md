# MEMSCOPE

Memory analysis and leak detection for C/C++ projects. It reads your code and estimates how much memory each component uses, watches a running program with a live line chart, and reports leaks with file and line. It has no third-party library dependencies. MIT licensed.

```
   64.0 MB ┤                                                              ⢀⠤●
           │                                                     ⡜⠉⠉⠉⠉⠉⠉⠉⠉⠁
   40.0 MB ┤╌ ╌ ╌ ╌ ╌ ╌ ╌ ╌ ╌ ╌ ╌ ╌ ╌ ╌ ╌⢀⠖⠒⠒⠒⠒⠒⠒⠒⠒⠁╌ ╌ ╌ ╌ ╌ ╌ ╌ ╌ ╌ ╌
           │                 ⢀⣀⣀⣀⣀⣀⣀⠤⠤⠎
       0 B ┤⡠⠢⡠⠎⠉⠉⠉⠉⠉⠉⠉⠉⠁
```

## Installation

| System | Install | Uninstall |
|---|---|---|
| Linux, macOS | `./scripts/install.sh` | `./scripts/install.sh --uninstall` |
| Windows | `.\scripts\install.cmd` (or double-click it) | `.\scripts\install.cmd -Uninstall` |

Then open a new terminal. `memscope` works from any folder:

```bash
cd my-project
memscope check test.cpp
memscope scan ./src
```

No administrator rights are needed; memscope is installed for your user only. It requires CMake 3.16+ and a C++17 compiler. If they are missing, `./scripts/install.sh --deps` or `.\scripts\install.cmd -Deps` installs them too (Linux asks for sudo, Windows uses winget).

For development and testing:

```bash
cmake -S . -B build && cmake --build build --config Release
ctest --test-dir build -C Release
```

To see line numbers on Linux, `binutils` (addr2line) must be installed and the target program must be compiled with `-g`.

If the installation fails, see [Troubleshooting](#troubleshooting).

## Usage

```bash
memscope scan  ~/project --limit 64MB          # analyze a repo without running it
cat snippet.cpp | memscope scan -              # a single snippet
memscope check snippet.cpp                     # compile, run, measure leaks
memscope run --limit 100MB -- ./app --port 80  # watch live
memscope attach --name nginx --limit 256MB     # attach to a running service
```

`run` and `attach` work with processes written in any language; `scan` reads C/C++ only. For all options, run `memscope --help`. Messages follow the system language (English or Turkish); set it with `--lang en|tr` or `MEMSCOPE_LANG`.

| Exit code | Meaning |
|---|---|
| 0 | clean |
| 1 | usage or runtime error |
| 2 | memory limit exceeded |
| 3 | leak found or suspected (for `scan`: a high-severity finding) |
| 4 | the watched program exited with an error code |
| 5 | worse than the `--baseline` report |
| 6 | heap error: mismatched free, double free or overflow |

### Finding more than leaks

```bash
memscope run --details -- ./app                # top allocators, temporary allocations, use at the peak
memscope run --guard -- ./app                  # writes past the end of heap blocks
memscope run --html report.html -- ./app       # one-file report: timeline, flame graph, tables
memscope run --folded out.txt --metric peak -- ./app   # for flamegraph.pl or speedscope
memscope run --sample 512KB -- ./app           # low overhead, estimated numbers
```

- Mismatched frees (`new[]` with `delete`, `new` with `free`) and double frees are always checked; overflows need `--guard`. An overflow is noticed when the block is freed or at exit, not at the moment of the write.
- *Temporary* means the block was freed before any other allocation happened. Many of them in a hot path usually mean a missing `reserve()` or a buffer that could be reused.
- With `--sample`, exact leaks and double frees are not reported. Use an interval well below your heap size.

### Failing only on new problems

```bash
memscope run --json baseline.json -- ./tests           # once, on the main branch
memscope run --baseline baseline.json -- ./tests       # later: exit code 5 if it got worse
```

This also works with `scan`, `check` and `report`. Leaks and findings that are already in the baseline are accepted, even if their line numbers moved. Memory may grow by 10%; change it with `--tolerance 5%`.

### Settings and suppressions

Put a `.memscope` file in your project. It is found from any subfolder, and the command line wins over it:

```ini
# option = value
limit   = 256MB
exclude = third_party
disable = large-stack, realloc-overwrite
ignore  = libfontconfig        # drop leaks with this text in the stack
```

To silence a single `scan` finding, comment its line or the line above:

```cpp
int* forever = new int;  // memscope-ignore: local-leak
```

`// memscope-ignore` hides every rule on that line and `// memscope-ignore-file` hides the whole file.

### GitHub code scanning

```yaml
- run: memscope scan . --sarif memscope.sarif || true
- uses: github/codeql-action/upload-sarif@v3
  with: { sarif_file: memscope.sarif }
```

### Exact type sizes

`scan` estimates `sizeof` without a compiler. If you install with `./scripts/install.sh --with-clang` (needs `libclang-dev`), `memscope scan . --clang` asks libclang instead. It uses `compile_commands.json` when it finds one in the project or in `build/`; otherwise pass `--compile-commands <folder>`.

## Adding it to your project

```cmake
add_subdirectory(memscope)          # or FetchContent
enable_testing()
memscope_add_leak_test(my_test LIMIT 64MB)
```

`ctest` fails if the target leaks, misuses the heap or exceeds the limit. Optional arguments: `BASELINE file.json`, `GUARD`, `IGNORE text`, `ARGS ...`.

## Docker and services

```bash
docker build -t memscope .
# Watch a running container without changing it
docker run --rm --pid container:<app> memscope attach --name <process> --headless
```

- `run` detects the container's memory limit (cgroup) automatically; `--limit` overrides it.
- Without a terminal, it prints log lines instead of the dashboard.
- Examples: `deploy/docker-compose.example.yml`, `deploy/memscope@.service`.
- If you put the agent in an image, build it on the same base distribution (on Alpine for Alpine).

To see the heap of a long-running service by source line, load the agent into the service and read the report later:

```bash
mkdir -p /var/tmp/ms
MEMSCOPE_REPORT_DIR=/var/tmp/ms LD_PRELOAD=/opt/memscope/lib/libmemscope_agent.so ./service
memscope report /var/tmp/ms
memscope growth /var/tmp/ms --duration 300     # which code gained memory in 5 minutes
```

`growth` is the tool for slow leaks in programs that never exit. It compares two snapshots; you can also copy the folder now and compare it later with `memscope growth <old copy> <folder>`. `run` shows the same list when you stop a program that has not finished.

Add `MEMSCOPE_SAMPLE=524288` in production to keep the overhead low, or `MEMSCOPE_GUARD=1` in testing to detect overflows.

## Reading the results

| Method | What it gives you | Reliability |
|---|---|---|
| `scan` | type sizes, static/stack/heap estimates, suspicious patterns | heuristic; gives hints |
| `run`, `check` | real memory use, plus lost blocks from the agent | measured, for the code paths that ran |
| `attach`, `--no-agent` | a steadily rising memory floor | suspicion only; a growing cache looks the same |

- The `scan` heap total assumes each allocation runs once. Loops and sizes known only at runtime are not included.
- Memory still reachable from a global pointer at exit is not counted as a leak.
- The agent records a call stack for every allocation, so it slows the program down and uses some memory. Measure very tight limits with `--no-agent`, or use `--sample`.
- Use `--no-agent` for programs built with AddressSanitizer.

## Platforms

| | Live monitoring | Leak agent |
|---|---|---|
| Linux (glibc, musl) | yes | automatic (`LD_PRELOAD`), malloc + new |
| Windows | yes | link `memscope::agent`; `new/delete`, plus `malloc` with the dynamic C runtime (`/MD`) |
| macOS | yes | link `memscope::agent`; `new/delete`; `malloc` is experimental (`-DMEMSCOPE_MACOS_MALLOC=ON`) |

`memscope_add_leak_test` and `check` do this linking for you.

- Double frees are detected on Linux only.
- On Linux, allocators such as tcmalloc and jemalloc work when they are shared libraries. If one is linked statically, the agent cannot see it.
- On Windows, DLLs loaded later with `LoadLibrary` are not tracked. A block allocated in your program and freed there would look like a leak; hide it with `--ignore`.
- MinGW programs show addresses instead of line numbers, because Windows reads PDB files only.

## Troubleshooting

Find the message from your terminal, apply the fix, then run the installation again. Run the commands from the project folder.

[Linux](#linux) · [macOS](#macos) · [Windows](#windows) · [Docker](#docker) · [All platforms](#all-platforms)

### Linux

| Message | Cause | Fix |
|---|---|---|
| `Permission denied` (`./scripts/install.sh`) | The file came from a ZIP and is not executable | `sh scripts/install.sh` |
| `bad interpreter: /bin/sh^M` or `set: Illegal option -` | The file was saved with Windows line endings (CRLF) | `sed -i 's/\r$//' scripts/install.sh` |
| `Build tools are missing` | CMake, make or the C++ compiler is missing | `./scripts/install.sh --deps` |
| `CMake ... is too old, 3.16 or newer is required` | Old distribution (e.g. Ubuntu 18.04) | Install a current version from [cmake.org](https://cmake.org/download/) and put it first in `PATH` |
| `cannot build a C++17 program` | GCC older than 9 (e.g. openSUSE Leap 15) | Install and select a newer compiler: `sudo zypper install gcc12-c++`, then `CXX=g++-12 ./scripts/install.sh` |
| `sudo: not found` | sudo is not installed | Run `./scripts/install.sh --deps` as root (installs the tools), then `./scripts/install.sh` as your own user |
| `unknown package manager` | Your distribution does not use apt, dnf, pacman, zypper or apk | Install `cmake`, `make`, `g++` and `binutils` manually |
| `Could not get lock /var/lib/dpkg/lock` | Another update is running | Wait for it to finish and try again |
| `error: target not found: cmake` (Arch) | The package database is old or empty | `sudo pacman -Syu` |
| `cannot copy file ... Permission denied` | You cannot write to the `--prefix` folder | Install without `--prefix` (uses `~/.local`) |
| `No space left on device` | `/tmp` is full | `mkdir -p ~/tmp && TMPDIR=~/tmp ./scripts/install.sh` |
| `Killed signal terminated program cc1plus` | Not enough memory to compile | `JOBS=1 ./scripts/install.sh` |
| `memscope: command not found` | The terminal still has the old `PATH` | Open a new terminal, or run `export PATH="$HOME/.local/bin:$PATH"` |
| `libmemscope_agent.so not found` | Only `bin/memscope` was copied | Reinstall; `bin` and `lib` must stay in the same parent folder |
| `??` instead of a function name | `addr2line` is missing, or the program was built without `-g` | Install `binutils` and compile the program with `-g` |

### macOS

| Message | Cause | Fix |
|---|---|---|
| `Permission denied` (`./scripts/install.sh`) | The file is not executable | `sh scripts/install.sh` |
| `no developer tools were found` | The Apple compiler is not installed | `xcode-select --install` |
| `You have not agreed to the Xcode license` | The Xcode license has not been accepted | `sudo xcodebuild -license accept` |
| `invalid active developer path` | A macOS update removed the tools | `xcode-select --install` |
| `Build tools are missing` | CMake is missing | With Homebrew: `./scripts/install.sh --deps` |
| `unknown package manager` | Homebrew is missing | Install it from [brew.sh](https://brew.sh), or download CMake from cmake.org |
| `building for macOS-arm64 but attempting to link ... x86_64` | The terminal runs under Rosetta, or the tools use mixed architectures | Open a terminal without Rosetta, check that `arch` prints `arm64`, then reinstall |
| `zsh: command not found: memscope` | The terminal still has the old `PATH` | Open a new terminal, or run `source ~/.zshrc` |
| `cannot read process` with `attach` | The process belongs to another user | `sudo ~/.local/bin/memscope attach --pid <n>` |

### Windows

| Message | Cause | Fix |
|---|---|---|
| `install.cmd is not recognized` (PowerShell) | The path is missing | `.\scripts\install.cmd` |
| `running scripts is disabled on this system` | `install.ps1` was run directly | Use `.\scripts\install.cmd` |
| "Windows protected your PC" | The file is marked as downloaded from the internet | If you trust the source: `Get-ChildItem -Recurse \| Unblock-File` |
| `CMake and a C++ compiler ... are required` | The tools are missing | `.\scripts\install.cmd -Deps` |
| `winget not found` | App Installer is missing | Install "App Installer" from the Microsoft Store, or install CMake and Visual Studio Build Tools manually |
| `winget failed` | The setup was cancelled, administrator approval was denied, or a restart is pending | Restart the computer and run the command again |
| Visual Studio is installed but no compiler is found | The C++ workload is not selected | Visual Studio Installer > Modify > "Desktop development with C++" |
| `could not find any instance of Visual Studio` or `No CMAKE_CXX_COMPILER could be found` | CMake is older than your Visual Studio, or the C++ workload is missing | `winget upgrade Kitware.CMake`, then check the C++ workload |
| `'mutex' in namespace 'std' does not name a type` (MinGW) | MinGW was built with the `win32` thread model | Use a MinGW-w64 build with the `posix` thread model (e.g. MSYS2 UCRT64) |
| `cannot copy file ... memscope.exe` / `Permission denied` | memscope is still running during the update, or antivirus software is holding the file | Close memscope and install again |
| `memscope is not recognized` | The terminal still has the old `PATH` | Close and reopen the terminal; fully restart VS Code |
| `Visual Studio C++ tools not found` with `check` | The compiler was removed after installation | `.\scripts\install.cmd -Deps` |
| `the memscope_agent library was not found` with `check` | The `lib` folder is missing | Reinstall; do not copy `memscope.exe` alone |
| The chart shows boxes or question marks | The font has no Braille characters | Use Windows Terminal or add `--ascii` |

### Docker

| Message | Cause | Fix |
|---|---|---|
| `permission denied ... docker.sock` | Your user may not access Docker | Run with `sudo` |
| `Cannot connect to the Docker daemon` | Docker is not running | Linux: `sudo systemctl start docker`; Windows/macOS: open Docker Desktop |
| `process not found` with `attach` | The container cannot see the other container's processes | Add `--pid container:<app>` and check the name with `docker top <app>` |
| The agent does not load: `GLIBC_... not found` or `cannot be preloaded` | The agent was built on another distribution | Build memscope on your application's base image |

### All platforms

| Message | Cause | Fix |
|---|---|---|
| `cannot run c++` with `check` | The compiler is missing or has another name | Install a compiler or set `CXX`, e.g. `CXX=clang++ memscope check ...` |
| `MEMSCOPE_WITH_CLANG needs libclang` | `--with-clang` was used but the libclang headers are missing | `sudo apt install libclang-dev` (Fedora: `clang-devel`, macOS: `brew install llvm`) |
| `this build has no libclang support` with `--clang` | memscope was installed without it | `./scripts/install.sh --with-clang` |
| `unknown option` followed by a `.memscope` path | A typo in the settings file, or an option that is not allowed there (such as output files) | Fix the line, or run with `--no-config` |
| `The current CMakeCache.txt directory ... is different` | The project folder was moved (manual builds) | Delete the `build` folder and build again |
| `ASan runtime does not come first` | The program was built with AddressSanitizer | `memscope run --no-agent -- ...` |
| `No agent report` | The process was too short-lived, is statically linked, or the agent is not linked | Windows/macOS: link the `memscope::agent` target; Linux: link dynamically |

If your error is not listed, share the last 30 lines of output together with your `cmake --version`, compiler version and operating system.

## Project structure

```
src/core       units, sample history, trend analysis
src/platform   operating system interfaces and implementations
src/analysis   lexer, parser, size estimation, rules
src/monitor    monitoring loop and targets
src/report     agent report, verdict, baseline, JSON, SARIF, HTML
src/ui         terminal, line chart, dashboards
src/cli        commands
agent          allocation tracker loaded into the program
scripts        installers
```

Extension points: `IRule` for a new rule, `ICommand` for a new command, `IMonitorView` for a new view, and `IProcessProbe` + `IProcessLauncher` for a new platform.

## Acknowledgements

Several features follow ideas from other open-source tools; no code was copied:

- [heaptrack](https://github.com/KDE/heaptrack): temporary allocations, peak consumers, flame graph output
- [jemalloc](https://github.com/jemalloc/jemalloc): unbiased sampling and comparing heap dumps
- [bytehound](https://github.com/koute/bytehound): a report you explore in the browser
- LeakSanitizer and AddressSanitizer: suppressions, mismatched frees

For use-after-free and reads out of bounds, use AddressSanitizer or Valgrind; memscope does not detect them.

## License

[MIT](LICENSE)
