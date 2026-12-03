@echo off
REM Aether-17 Pure C11 + Java 17 Build Script for Windows (MinGW-w64 / MSYS2 UCRT64)
if not exist dist mkdir dist
if not exist out_classes mkdir out_classes

echo [1/4] Compiling Pure C11 AetherSL Compiler (aetherc.exe)...
gcc -O3 -std=c11 native\aetherc.c -o dist\aetherc.exe
dist\aetherc.exe examples\monolith_pbr.asl dist

echo [2/4] Compiling Native C11/SIMD Engine + Voxel Greedy Mesher + JNI...
set JNI_INC=
if defined JAVA_HOME set JNI_INC=-I"%JAVA_HOME%\include" -I"%JAVA_HOME%\include\win32"
gcc -O3 -march=native -ffast-math -fopenmp -shared -DAETHER_NO_MAIN %JNI_INC% ^
    native\aether_engine.c native\aether_v4_core.c native\aether_jni.c -lm -o dist\libaethergfx.so

echo [3/4] Compiling Native CLI & Voxel Benchmark...
gcc -O3 -march=native -ffast-math -fopenmp -DAETHER_BUILD_CLI native\aether_engine.c -lm -o dist\aether_cli.exe
gcc -O3 -march=native -ffast-math -fopenmp native\aether_v4_core.c -lm -o dist\aether_v4_bench.exe

echo [4/4] Compiling Java 17 SDK...
javac --release 17 -d out_classes java17\src\main\java\com\aether\gfx\*.java
echo [DONE] Run: java -cp out_classes com.aether.gfx.AetherDemoApp dist
