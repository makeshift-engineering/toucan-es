#!/usr/bin/env bash
# Prepares a checkout for development: checks the toolchain, fetches the
# vcpkg dependencies for a preset and installs the git pre-commit hook.
#
# Usage: scripts/bootstrap.sh [preset]     (run through `make bootstrap`)

set -euo pipefail

preset=${1:-dev}
root=$(git rev-parse --show-toplevel)
cd "$root"

errors=0
fail() { echo "  error: $*" >&2; errors=$((errors + 1)); }
warn() { echo "  warning: $*" >&2; }
have() { command -v "$1" >/dev/null 2>&1; }

# True if version $1 >= version $2.
version_ge() { [ "$(printf '%s\n%s\n' "$2" "$1" | sort -V | head -n1)" = "$2" ]; }

echo "Checking tools for preset '$preset'"

# CMake: the minimum is whatever storage/CMakeLists.txt requires.
cmake_min=$(sed -n 's/^cmake_minimum_required(VERSION \([0-9.]*\)).*/\1/p' storage/CMakeLists.txt)
if have cmake; then
  cmake_ver=$(cmake --version | sed -n 's/^cmake version \([0-9.]*\).*/\1/p')
  version_ge "$cmake_ver" "$cmake_min" || fail "cmake $cmake_ver found, $cmake_min or newer is required"
else
  fail "cmake not found ($cmake_min or newer is required)"
fi

have git || fail "git not found"
have ninja || fail "ninja not found"

# The compiler the preset will use must accept C++23.
case $preset in
  asan | tsan | fuzz) cxx=clang++ ;;
  coverage) cxx=g++ ;;
  *) cxx=${CXX:-c++} ;;
esac
if have "$cxx"; then
  printf '#include <expected>\nint main() { std::expected<int, int> e{0}; return *e; }\n' |
    "$cxx" -std=c++23 -x c++ - -o /dev/null 2>/dev/null ||
    fail "$cxx cannot compile C++23 (std::expected); use a newer compiler"
else
  fail "$cxx not found; the '$preset' preset needs it"
fi
[ "$preset" = coverage ] && ! have gcovr && warn "gcovr not found; needed to turn coverage data into a report"

# clang-format is required by the pre-commit hook. Other versions may format
# code differently from the one in the devcontainer, which CI uses.
llvm_pinned=$(sed -n 's/^ARG LLVM_VERSION=\([0-9]*\)\..*/\1/p' .devcontainer/Dockerfile)
if have clang-format; then
  fmt_major=$(clang-format --version | sed -n 's/.*clang-format version \([0-9]*\)\..*/\1/p')
  [ "$fmt_major" = "$llvm_pinned" ] ||
    warn "clang-format $fmt_major differs from the devcontainer's $llvm_pinned; formatting may not match CI"
else
  fail "clang-format not found"
fi
have clang-tidy || warn "clang-tidy not found; needed for 'make lint'"

# Go toolchain and golangci-lint (used by go-test and go-lint).
if [ -f go.mod ]; then
  go_min=$(sed -n 's/^go \([0-9.]*\).*/\1/p' go.mod)
  if have go; then
    go_ver=$(go version | sed -n 's/^go version go\([0-9.]*\).*/\1/p')
    [ -z "$go_min" ] || version_ge "$go_ver" "$go_min" || fail "go $go_ver found, $go_min or newer is required"
  else
    fail "go not found (${go_min:-1.25} or newer is required)"
  fi
fi
lint_pinned=$(sed -n 's/^ARG GOLANGCI_LINT_VERSION=\([0-9]*\)\..*/\1/p' .devcontainer/Dockerfile)
if have golangci-lint; then
  lint_major=$(golangci-lint --version | sed -n 's/.*version \([0-9]*\)\..*/\1/p')
  [ -z "$lint_pinned" ] || [ "$lint_major" = "$lint_pinned" ] ||
    warn "golangci-lint v$lint_major differs from the devcontainer's v$lint_pinned"
else
  warn "golangci-lint not found; needed for 'make go-lint'"
fi

# vcpkg: a checkout at VCPKG_ROOT that contains the manifest's baseline commit.
baseline=$(sed -n 's/.*"builtin-baseline"[[:space:]]*:[[:space:]]*"\([0-9a-f]*\)".*/\1/p' storage/vcpkg.json)
if [ -z "${VCPKG_ROOT:-}" ]; then
  fail "VCPKG_ROOT is not set; point it at a vcpkg checkout (https://github.com/microsoft/vcpkg)"
elif [ ! -f "$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" ]; then
  fail "VCPKG_ROOT ($VCPKG_ROOT) is not a vcpkg checkout"
else
  if ! git -C "$VCPKG_ROOT" cat-file -e "$baseline^{commit}" 2>/dev/null; then
    echo "Fetching vcpkg baseline $baseline"
    if [ "$(git -C "$VCPKG_ROOT" rev-parse --is-shallow-repository)" = true ]; then
      git -C "$VCPKG_ROOT" fetch -q --depth 1 origin "$baseline"
    else
      git -C "$VCPKG_ROOT" fetch -q origin "$baseline"
    fi
  fi
  if [ ! -x "$VCPKG_ROOT/vcpkg" ]; then
    echo "Bootstrapping vcpkg"
    "$VCPKG_ROOT/bootstrap-vcpkg.sh" -disableMetrics
  fi
fi

if [ "$errors" -gt 0 ]; then
  echo "bootstrap: $errors problem(s) found; fix them and run 'make bootstrap' again" >&2
  exit 1
fi

# Configuring a preset makes vcpkg build and install every dependency.
echo "Fetching dependencies (configuring preset '$preset')"
(cd storage && cmake --preset "$preset")

# The hook is a small stub that runs the tracked .githooks/pre-commit, so
# changes to the hook take effect without reinstalling it.
hook="$(git rev-parse --git-path hooks)/pre-commit"
marker="# installed by scripts/bootstrap.sh"
if [ -e "$hook" ] && ! grep -qF "$marker" "$hook"; then
  warn "$hook already exists and was not replaced; run .githooks/pre-commit from it to check formatting"
else
  mkdir -p "$(dirname "$hook")"
  printf '#!/bin/sh\n%s\nexec "$(git rev-parse --show-toplevel)/.githooks/pre-commit" "$@"\n' \
    "$marker" >"$hook"
  chmod +x "$hook"
  echo "Installed pre-commit hook"
fi

echo "Bootstrap complete"
