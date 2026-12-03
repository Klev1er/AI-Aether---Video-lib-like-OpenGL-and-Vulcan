# Документация движка Aether-17 v4.0 Unified (Java 17)

**Aether-17 v4.0** — кроссплатформенный высокопроизводительный графический стек для **Java 17**, объединяющий собственный язык GPU-правил (**AetherSL**), кластерный формат **`.aeth`**, **8-байтное сжатие вершин (Z-ODS)**, **нативный воксельный Greedy-мешер на C11/SIMD**, **Reprojection Hi-Z Occlusion Culling** и мосты к **Vulkan 1.3** и **OpenGL 4.6 (`glMultiDrawElementsIndirect`)**.

---

## 1. Аудит ошибок v1–v3 и что исправлено в v4.0

| Версия | Найденная ошибка / узкое место | Решение в Aether-17 v4.0 |
| :--- | :--- | :--- |
| **v1–v3** | POSIX-таймер `clock_gettime` и `aligned_alloc` ломали нативную сборку под Windows (MSVC/MinGW) | Создан кроссплатформенный заголовок `aether_platform.h` (`QueryPerformanceCounter` + `_aligned_malloc` на Windows, `mach_absolute_time` на macOS, `clock_gettime` на Linux) |
| **v2** | В режиме Z-ODS оставался дубликат 24-байтного массива `s->vx`, а тест ориентации грани читал несжатый буфер | В v3/v4 оставлен чистый 8-байтный поток `ZodsVertex8B` без 24-байтных дубликатов |
| **v3** | Обновление счётчика покрытия Hi-Z внутри попиксельного цикла растеризации вызывало падение FPS на открытых сценах (`S1`, `S3`) | Реализован **Two-Pass Reprojection Hi-Z**: пирамида глубины строится из буфера предыдущего кадра отдельным параллельным проходом (< 0,25 мс) без единой ветки внутри растеризатора |
| **v1–v3** | Не было C/JNI воксельного мешера и контракта под OpenGL 4.6 | Добавлен `aether_v4_core.c` (C11 Greedy Meshing + AO + 8B `uint64_t` Z-ODS), `AetherVoxelBridge.java` и шейдер `voxel_zods8.vert.glsl` для `glMultiDrawElementsIndirect` |

---

## 2. Основные компоненты и как ими пользоваться

### 2.1. Язык правил видеокарты `AetherSL` (`.asl`) и компиляторы
- **`compiler/aetherc.py`** — компилирует файл `.asl` в бинарный байткод **AetherIR (`.air`)** и шейдеры Vulkan 1.3 (`.mesh.glsl`, `.frag.glsl`), автоматически синтезируя барьеры синхронизации и время жизни временных ресурсов (`VisBuffer`).
- **`v3_unified_profiles/compiler/aetherc_v3.py`** — генерирует 4 аппаратных профиля:
  - `RTX_MESH_WAVE32`: `VK_EXT_mesh_shader` + `VK_KHR_ray_query` (NVIDIA RTX).
  - `AMD_RDNA_WAVE64`: `VK_EXT_mesh_shader` + `Wave64` 64-битные битовые маски (AMD RDNA).
  - `GTX_COMPUTE_INDIRECT`: Compute-отсечение + `vkCmdDrawIndexedIndirectCount` (для GTX 10xx/16xx без Mesh Shaders).
  - `IGPU_LOW_BW`: агрессивный EGPTS (`0.18`) + 8-байтный Z-ODS (для встроенной графики).

### 2.2. Воксельный C/JNI мешер и 8-байтный формат `Z-ODS` (`uint64_t`)
Вместо 20–24 байт на вершину нативный мешер `aether_mesh_voxel_chunk_zods8` упаковывает каждую вершину воксельного квада в **одно 64-битное целое (`8 байт`)**:
- `[0..20]` — локальные координаты `(x, y, z)` внутри чанка (`6 + 9 + 6` бит).
- `[21..27]` — направление грани (`3` бита), Ambient Occlusion (`2` бита), угол UV (`2` бита).
- `[28..35]` — `skyLight` (`4` бита) и `blockLight` (`4` бита).
- `[36..57]` — `blockId` (`12` бит), ширина и высота greedy-квада `(w, h)` (`5 + 5` бит).
- `[58..63]` — флаги материала (`вода`, `листва`, `лёд`).

На тесте 100 чанков (`16×128×16`) это даёт:
- **15,8× меньше квадов** (294 вместо 4 634 за счёт Greedy Meshing).
- **39,3× меньше видеопамяти** (9,2 КБ вместо 362,0 КБ на чанк при 20-байтном формате).

### 2.3. Интеграция в ваш Java 17 / OpenGL движок
1. **Выделяйте память вне Java Heap** через `AetherArena` (`ByteBuffer.allocateDirect`, выравнивание 64 байта) — это убирает всплески `delta=+72..130 MB/s` и паузы GC.
2. **Генерируйте геометрию чанка в C/JNI** через `AetherVoxelBridge.nativeMeshVoxelChunkZods8(blocksBuf, lightBuf, outZods8Buf, outIdxBuf, stats)`. Внутренние грани листвы (`BLK_LEAVES`) и подводное/подлёдное дно сохраняются автоматически.
3. **Загружайте `outZods8Buf` в SSBO** (`binding = 0`) и рисуйте видимые чанки одним вызовом **`glMultiDrawElementsIndirect`**, подключив вершинный шейдер `v4_unified/shaders/voxel_zods8.vert.glsl` (распаковывает `uint64_t` на лету в регистры GPU).
4. **Выбирайте профиль видеокарты** на старте через `GpuCapabilityRouter.selectBestProfile(...)`.

---

## 3. Сборка и запуск

### Windows (CMD + MSYS2 UCRT64 или WinLibs MinGW-w64)
```cmd
:: 1. Добавить gcc в PATH (если установлен MSYS2)
set PATH=C:\msys64\ucrt64\bin;%PATH%

:: 2. Собрать и запустить бенчмарк v4.0 (воксельный мешер + Reprojection Hi-Z)
v4_unified\build_windows.bat
dist\aether_v4_bench.exe

:: 3. Скомпилировать Java 17 SDK
mkdir out_classes
javac --release 17 -d out_classes ^
  java17\src\main\java\com\aether\gfx\*.java ^
  v2_benchmarks\java17\src\main\java\com\aether\gfx\v2\*.java ^
  v3_unified_profiles\java17\src\main\java\com\aether\gfx\*.java ^
  v4_unified\java17\src\main\java\com\aether\gfx\v4\*.java
```

### Linux / WSL2
```bash
gcc -O3 -march=native -ffast-math -fopenmp v4_unified/native/aether_v4_core.c -lm -o dist/aether_v4_bench
./dist/aether_v4_bench
```

---

## 4. Источники и архитектурная база
- OpenGL — архитектура и эволюция до 4.6 / SPIR-V: https://ru.wikipedia.org/wiki/OpenGL
- Vulkan — низкоуровневый контроль GPU и SPIR-V: https://ru.wikipedia.org/wiki/Vulkan
- OpenGL `glMultiDrawElementsIndirect` (AZDO): https://community.khronos.org/t/how-to-implement-bindless-textures-efficiently/76109
- Two-Pass Hierarchical Z-Buffer Occlusion Culling: https://www.google.com/search?q=https://medium.com/%40Lucmomber/two-pass-occlusion-culling-93171c5a9808
- Hierarchical Raster Occlusion Culling (HROC): https://cg.skku.edu/pub/papers/2021-lee-eg-hroc-crc.pdf
- Кроссплатформенный тайминг (`QueryPerformanceCounter` / `clock_gettime`): https://gist.github.com/scivision/dbbbf33c2faf5a16f31fd6d144adc314
