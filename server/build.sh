#!/usr/bin/env bash
# Builds the Jolt bridge (server/libs) and the Go server binary (server/haki-server).
set -euo pipefail
cd "$(dirname "$0")"

cmake -S bridge -B build/bridge -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/bridge
go build -o haki-server .
echo "built $(pwd)/haki-server"
