#!/bin/bash
SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"

echo "Checking bgfx..."
BGFX_DIR="$SCRIPT_DIR/deps/bgfx"
BUILD_DIR="$SCRIPT_DIR/build"
OUTPUT_DIR="$BGFX_DIR/.build/linux64_clang/bin"

if [ ! -d "$OUTPUT_DIR" ]; then
    echo "bgfx build not found. Building(This will take a while)..."
    cd "$BGFX_DIR" || exit 1
    make || exit 1
    make linux-clang || exit 1

    mkdir -p "$BUILD_DIR"
    mv "$OUTPUT_DIR"/bin* "$BUILD_DIR"/
else
    echo "bgfx build already exists."
fi

echo "bgfx is ready"
cd "$SCRIPT_DIR" || exit 1

cmake -S . -B build/ -G Ninja -DCMAKE_C_COMPILER=/usr/bin/clang -DCMAKE_CXX_COMPILER=/usr/bin/clang++ -DCMAKE_BUILD_TYPE=Debug
cmake --build build