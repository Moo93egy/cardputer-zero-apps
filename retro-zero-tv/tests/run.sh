#!/bin/sh
# The tests that need no Zero, on any Linux computer with g++.
set -eu
cd "$(dirname "$0")/.."
mkdir -p build
g++ -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined -Isrc -o build/tests tests/tests.cpp src/Input/pad.cpp
build/tests
