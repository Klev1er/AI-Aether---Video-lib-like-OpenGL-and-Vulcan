#!/usr/bin/env bash
set -euo pipefail
mkdir -p dist out_classes

echo "[1/4] Compiling Pure C11 AetherSL Compiler (aetherc)..."
gcc -O3 -std=c11 native/aetherc.c -o dist/aetherc
./dist/aetherc examples/monolith_pbr.asl dist

echo "[2/4] Compiling Native C11/SIMD Engine + Voxel Greedy Mesher + JNI..."
JNI_INC=""
if [ -n "${JAVA_HOME:-}" ] && [ -d "${JAVA_HOME}/include" ]; then
    JNI_INC="-I${JAVA_HOME}/include -I${JAVA_HOME}/include/linux"
fi
gcc -O3 -march=native -ffast-math -fopenmp -shared -fPIC -DAETHER_NO_MAIN ${JNI_INC} \
    native/aether_engine.c native/aether_v4_core.c native/aether_jni.c -lm -o dist/libaethergfx.so

echo "[3/4] Compiling Native CLI & Voxel Benchmark..."
gcc -O3 -march=native -ffast-math -fopenmp -DAETHER_BUILD_CLI native/aether_engine.c -lm -o dist/aether_cli
gcc -O3 -march=native -ffast-math -fopenmp native/aether_v4_core.c -lm -o dist/aether_v4_bench

echo "[4/4] Ready! Compile Java 17 with: javac --release 17 -d out_classes java17/src/main/java/com/aether/gfx/*.java"
