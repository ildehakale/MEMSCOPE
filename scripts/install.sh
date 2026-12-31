#!/bin/sh
# memscope setup (Linux, macOS)
#   scripts/install.sh               install
#   scripts/install.sh --deps        also install missing build tools
#   scripts/install.sh --prefix DIR  install elsewhere (default ~/.local)
#   scripts/install.sh --with-clang  enable scan --clang (needs libclang)
#   scripts/install.sh --uninstall   uninstall
set -eu

prefix="$HOME/.local"
deps=0
uninstall=0
clang=OFF
say() { printf '%s\n' "$*"; }
fail() { printf 'error: %s\n' "$*" >&2; exit 1; }

usage() {
    say "Usage: scripts/install.sh [options]"
    say "  --deps        also install missing build tools"
    say "  --prefix DIR  install elsewhere (default ~/.local)"
    say "  --with-clang  enable scan --clang (needs libclang)"
    say "  --uninstall   uninstall"
}

while [ $# -gt 0 ]; do
    case "$1" in
        --deps) deps=1 ;;
        --uninstall) uninstall=1 ;;
        --with-clang) clang=ON ;;
        --prefix) [ $# -gt 1 ] || fail "--prefix needs a folder"; prefix="$2"; shift ;;
        -h|--help) usage; exit 0 ;;
        *) fail "unknown option: $1" ;;
    esac
    shift
done
case "$prefix" in /*) ;; *) prefix="$PWD/$prefix" ;; esac

if [ "$uninstall" = 1 ]; then
    rm -f "$prefix/bin/memscope" "$prefix/lib/libmemscope_agent.so" "$prefix/lib/libmemscope_agent.dylib" \
        "$prefix/share/memscope/LICENSE" "$prefix/share/memscope/README.md"
    rmdir "$prefix/share/memscope" 2>/dev/null || true
    say "memscope removed. The PATH setting was left alone."
    exit 0
fi

source_dir=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
[ -f "$source_dir/CMakeLists.txt" ] || fail "install.sh must stay in the project's scripts folder"

has() { command -v "$1" >/dev/null 2>&1; }
missing() { ! has cmake || { ! has c++ && ! has g++ && ! has clang++; } || ! has make; }

# Command that installs the tools on this system.
deps_command() {
    if has apt-get; then echo "apt-get update && apt-get install -y g++ make cmake binutils"
    elif has dnf; then echo "dnf install -y gcc-c++ make cmake binutils"
    elif has pacman; then echo "pacman -S --needed --noconfirm base-devel cmake"
    elif has zypper; then echo "zypper install -y gcc-c++ make cmake binutils"
    elif has apk; then echo "apk add g++ make cmake binutils"
    elif has brew; then echo "brew install cmake"
    fi
}

if missing; then
    command=$(deps_command)
    if [ "$deps" = 0 ]; then
        say "Build tools are missing (cmake, make, C++ compiler)." >&2
        [ "$(uname)" != Darwin ] || say "First: xcode-select --install" >&2
        [ -z "$command" ] || say "To install them: $0 --deps" >&2
        exit 1
    fi
    [ -n "$command" ] || fail "unknown package manager; install cmake, make and g++"
    say "> $command"
    if has brew || [ "$(id -u)" = 0 ]; then sh -c "$command"; else sudo sh -c "$command"; fi
    ! missing || fail "the tools are still missing"
fi

build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT
trap 'exit 130' INT TERM

# Check versions first; raw build errors are hard to read.
version=$(cmake --version | sed -n '1s/^cmake version //p')
major=${version%%.*}
minor=${version#*.}
minor=${minor%%.*}
if [ "$major" -lt 3 ] || { [ "$major" -eq 3 ] && [ "$minor" -lt 16 ]; }; then
    fail "CMake $version is too old, 3.16 or newer is required"
fi
compiler=${CXX:-}
for name in c++ g++ clang++; do
    [ -n "$compiler" ] || ! has "$name" || compiler=$name
done
printf '#include <filesystem>\nint main() { return std::filesystem::exists(".") ? 0 : 1; }\n' >"$build/probe.cpp"
if ! $compiler -std=c++17 "$build/probe.cpp" -o "$build/probe" >"$build/probe.log" 2>&1; then
    head -n 5 "$build/probe.log" >&2
    fail "the compiler ($compiler) cannot build a C++17 program; GCC 9 or Clang 9 is required"
fi

jobs=${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)}
say "Building memscope..."
{
    cmake -S "$source_dir" -B "$build" -DCMAKE_BUILD_TYPE=Release -DMEMSCOPE_BUILD_TESTS=OFF \
        -DMEMSCOPE_WITH_CLANG=$clang &&
        cmake --build "$build" --parallel "$jobs" &&
        cmake --install "$build" --prefix "$prefix"
} >"$build/install.log" 2>&1 || { tail -n 30 "$build/install.log" >&2; fail "the build failed"; }

version=$("$prefix/bin/memscope" --version) || fail "the installed program does not run"
say "Installed: $version ($prefix/bin/memscope)"

case ":$PATH:" in
    *":$prefix/bin:"*)
        say "Ready. Try: memscope scan ."
        exit 0 ;;
esac

# Add the PATH line to the shell profile once.
line="export PATH=\"$prefix/bin:\$PATH\""
case "$(basename "${SHELL:-sh}")" in
    zsh) rc="${ZDOTDIR:-$HOME}/.zshrc" ;;
    bash) if [ "$(uname)" = Darwin ]; then rc="$HOME/.bash_profile"; else rc="$HOME/.bashrc"; fi ;;
    fish) rc="${XDG_CONFIG_HOME:-$HOME/.config}/fish/conf.d/memscope.fish"
          line="set -gx PATH \"$prefix/bin\" \$PATH" ;;
    *) rc="$HOME/.profile" ;;
esac
mkdir -p "$(dirname "$rc")"
grep -qsF "$line" "$rc" || printf '\n# memscope\n%s\n' "$line" >>"$rc"
say "Added PATH to: $rc"
say "Open a new terminal and try: memscope scan ."
