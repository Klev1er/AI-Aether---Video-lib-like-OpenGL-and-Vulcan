# Aether-17 Wiki: Полное руководство разработчика (Pure C11 + Java 17)

**Aether-17** — это высокопроизводительное графическое ядро на **чистом C11 (SIMD/OpenMP)** с нуль-копийным **JNI-мостом для Java 17**. Оно спроектировано так, чтобы убрать паузы сборщика мусора (GC), сжать видеопамять до **8 байт на вершину (`Z-ODS`)**, перенести тяжёлый воксельный мешинг и расчёт теней/света в нативный C-код и дать единый контракт как для **OpenGL 4.6 (`glMultiDrawElementsIndirect`)**, так и для **Vulkan 1.3 (`VK_EXT_mesh_shader` / `Compute Indirect`)**.

Разработчику **не нужно читать исходники классов ядра** — на этой странице собраны готовые рецепты подключения, пошаговые примеры кода и полный справочник API.

---

## 1. Архитектура и из чего состоит сборка

Внутри `Aether17_PureC` находятся четыре слоя:

| Слой | Где лежит | Назначение |
| :--- | :--- | :--- |
| **Нативное ядро (C11)** | `native/*.c`, `native/*.h` | Рендер `.aeth`, воксельный Greedy-мешер (8Б Z-ODS), 3-каскадный CSM + Cross-Light, компилятор `aetherc.c` (0% Python) |
| **JNI-библиотека** | `dist/libaethergfx.so` | Единая динамическая библиотека, которую Java 17 загружает через `System.load(...)` |
| **Java 17 SDK** | `java17/src/main/java/com/aether/gfx/` | Off-heap арена, загрузчики `.aeth`/`.air`, роутер GPU, граф рендера и JNI-мосты |
| **Шейдеры (GLSL 460)** | `shaders/*.glsl`, `dist/*.glsl` | Распаковщик 8-байтных вершин `voxel_zods8.vert.glsl`, CSM-тени 9-tap PCF и профили GPU |

---

## 2. Быстрый старт: сборка и запуск за 3 минуты

### Windows (CMD + MinGW-w64 / MSYS2 UCRT64 + JDK 17)
```cmd
:: 1. Добавьте gcc в PATH (если ставили MSYS2) и укажите путь к JDK 17
set PATH=C:\msys64\ucrt64\bin;%PATH%
set JAVA_HOME=C:\Program Files\Eclipse Adoptium\jdk-17.0.13.11-hotspot

:: 2. Перейдите в распакованную папку Aether17_PureC и запустите сборку
cd Aether17_PureC
build_windows.bat

:: 3. Запустите Java 17 демо-приложение
java -cp out_classes com.aether.gfx.AetherDemoApp dist
```

### Linux / WSL2 (Ubuntu)
```bash
export JAVA_HOME=$(dirname $(dirname $(readlink -f $(which javac))))
./build_linux.sh
javac --release 17 -d out_classes java17/src/main/java/com/aether/gfx/*.java
java -cp out_classes com.aether.gfx.AetherDemoApp dist
```

Что произойдёт при запуске `build_windows.bat` / `build_linux.sh`:
1. Скомпилируется `aetherc` — автономный компилятор языка `AetherSL` на чистом C11.
2. Скомпилируется `libaethergfx.so` — единая нативная библиотека (рендер + воксельный мешер + свет + JNI).
3. Скомпилируются утилиты `aether_cli` (тест рендера `.aeth`) и `aether_v4_bench` (бенчмарк воксельного мешера и Reprojection Hi-Z).
4. Соберутся `.class`-файлы Java 17 в папку `out_classes`.

---

## 3. Пошаговые рецепты использования из Java 17

### Рецепт 1: Инициализация ядра и Zero-GC Off-Heap памяти

Главное правило Aether-17 — **не выделять массивы и `Vector3f` в Java Heap на каждом кадре**. Вместо этого создаётся одна линейная off-heap арена `AetherArena`, выровненная по 64-байтной кэш-линии CPU:

```java
import com.aether.gfx.*;
import java.nio.ByteBuffer;
import java.nio.file.Path;

// 1. Загружаем нативную библиотеку ОДИН раз при старте движка
AetherNativeBridge.loadLibrary(Path.of("dist/libaethergfx.so"));

// 2. Создаём off-heap арену на 32 МБ с выравниванием 64 байта (0 нагрузок на GC)
try (var arena = new AetherArena(32 * 1024 * 1024, 64)) {
    // В начале кадра или задачи сбрасываем указатель за O(1):
    arena.reset();

    // Выделяем прямой буфер (DirectByteBuffer, Little-Endian)
    ByteBuffer scratch = arena.alloc(1024 * 1024);
}
```

### Рецепт 2: Как прогонять воксельные чанки через C/JNI Greedy-мешер (8 байт/вершина)

Вместо медленного мешинга в Java и 20-байтных вершин используйте `AetherVoxelBridge.nativeMeshVoxelChunkZods8(...)`. C-ядро само:
- объединяет плоские поверхности чанка (`16×128×16`) в крупные квады (Greedy Meshing);
- сохраняет пышную листву (не вырезает внутренние грани листьев) и подводное дно;
- рассчитывает Ambient Occlusion (`ao = 0..3`);
- упаковывает каждую вершину в **8 байт (`uint64_t`)**.

```java
import com.aether.gfx.*;
import java.nio.ByteBuffer;

// Входные буферы чанка 16x128x16 = 32 768 вокселей (выделяются один раз на поток мешинга!)
int volume = 16 * 128 * 16;
ByteBuffer blocksDirect = arena.alloc(volume * 2); // uint16_t[] (ID блока)
ByteBuffer lightDirect  = arena.alloc(volume);     // uint8_t[]  (hi nibble=skyLight, lo nibble=blockLight)

// Выходные буферы (хватает с запасом для любого чанка)
ByteBuffer outZods8Direct = arena.alloc(200_000 * 8); // uint64_t[] (8 байт на вершину)
ByteBuffer outIdxDirect   = arena.alloc(300_000 * 4); // uint32_t[] (индексы треугольников)
int[] outStats = new int[4];                          // [quadCount, vertexCount, indexCount, bytesUsed]

// Заполните blocksDirect (putShort) и lightDirect (put), затем вызовите C-ядро:
int rc = AetherVoxelBridge.nativeMeshVoxelChunkZods8(
    blocksDirect, lightDirect, outZods8Direct, outIdxDirect, outStats
);

int quadCount   = outStats[0];
int vertexCount = outStats[1];
int indexCount  = outStats[2];
int bytesUsed   = outStats[3]; // vertexCount * 8 байт!

// Отправляйте outZods8Direct (limit = bytesUsed) напрямую в OpenGL SSBO или Vulkan Buffer!
outZods8Direct.position(0).limit(bytesUsed);
outIdxDirect.position(0).limit(indexCount * 4);
```

### Рецепт 3: Как рисовать 8-байтные вершины в OpenGL 4.6 (`glMultiDrawElementsIndirect`)

Чтобы рисовать тысячи чанков за **один вызов OpenGL** без `glUniformMatrix4fv` на каждый чанк:
1. Загрузите `outZods8Direct` в общий **SSBO (`binding = 0`)**.
2. Загрузите координаты начал чанков (`vec4(chunkX, chunkY, chunkZ, 1.0)`) в **SSBO (`binding = 1`)**.
3. Соберите массив команд `OpenGL46MdiBackend.DrawElementsIndirectCommand` (по 20 байт каждая: `count`, `instanceCount=1`, `firstIndex`, `baseVertex`, `baseInstance`).
4. Подключите готовый шейдер `shaders/voxel_zods8.vert.glsl` (в нём уже написана побитовая распаковка `uint64_t` и растягивание greedy-квадов) и вызовите `glMultiDrawElementsIndirect`.

### Рецепт 4: Исправление теней (3-каскадный CSM + Texel Snapping) и света на стыках чанков

Используйте `AetherLightingBridge`, чтобы убрать дрожание теней на вертикальных стенах, shadow acne на низком солнце и швы света между чанками:

```java
import com.aether.gfx.AetherLightingBridge;
import java.nio.ByteBuffer;

// 1. Расчёт 3 каскадов теней (24м, 64м, 144м) с привязкой к мировым текселям
// Размер структуры AetherCascadeData = 21 float = 84 байта * 3 каскада = 252 байта
ByteBuffer cascadeBuf = arena.alloc(3 * 84);
AetherLightingBridge.nativeBuildCsmCascades(
    camX, camY, camZ,       // позиция камеры
    sunX, sunY, sunZ,       // направление на солнце
    2048,                   // разрешение карты теней (2048x2048)
    144.0f,                 // максимальный радиус теней (в блоках)
    cascadeBuf
);

// 2. Перенос света через границу соседних чанков (needsCrossLight)
// blocksOpaque: 1 = непрозрачный блок, 0 = воздух/вода/листва
int updatedVoxels = AetherLightingBridge.nativePropagateCrossLightX(
    blocksOpaqueA, lightA,
    blocksOpaqueB, lightB,
    128 // высота чанка Y
);
```

При рендере теней в OpenGL обязательно включайте `glPolygonOffset(2.25f, 4.0f)` и используйте шейдеры `shaders/aether_csm_lighting.vert.glsl` (даёт `normalOffset >= 0.095` блока) и `shaders/aether_csm_lighting.frag.glsl` (стабильный 9-tap PCF без шума `fwidth`).

### Рецепт 5: Автовыбор профиля под видеокарту игрока (RTX / GTX / AMD / iGPU)

```java
import com.aether.gfx.GpuCapabilityRouter;

var probe = new GpuCapabilityRouter.HardwareProbe(
    "NVIDIA GeForce GTX 1060", // имя GPU из драйвера
    0x10DE,                    // Vendor ID: 0x10DE=NVIDIA, 0x1002=AMD, 0x8086=Intel
    6144,                      // VRAM в мегабайтах
    32,                        // subgroupSize (32 для NVIDIA/Intel, 64 для AMD)
    false,                     // поддержка VK_EXT_mesh_shader
    false,                     // поддержка VK_KHR_ray_query
    true                       // поддержка VK_KHR_draw_indirect_count
);

var decision = GpuCapabilityRouter.selectBestProfile(probe);
// Вернёт: GTX_COMPUTE_INDIRECT, enableHiZ=true, enableZods8B=true, egptsThreshold=0.14f
```

### Рецепт 6: Работа с собственным языком `AetherSL`, форматом `.aeth` и `RenderGraph`

```java
import com.aether.gfx.*;
import java.nio.file.Path;
import java.util.List;

// 1. Загружаем скомпилированный AetherIR (.air) и .aeth сцену
var ir    = AetherIRLoader.load(Path.of("dist/monolith_pbr.air"));
var scene = AethFormatLoader.loadDirect(Path.of("dist/monolith_scene.aeth"));

// 2. Описываем правила железа и граф проходов (барьеры синтезируются автоматически!)
var rules = GpuRuleSet.ultraPerformanceDefault();
var graph = new RenderGraph()
    .registerTransient("VisBuffer")
    .addPass("MeshletCullAndBin", "mesh_compute", List.of("SceneAethBuffer"), List.of("VisBuffer"), () -> {})
    .addPass("DeferredVisResolve", "compute_resolve", List.of("VisBuffer"), List.of("ColorHDR"), () -> {});

var plan = graph.compile(rules);

// 3. Рендер кадра через нативный Visibility Buffer
try (var engine = new AetherEngine(rules, 16)) {
    var stats = engine.renderFrameNative(scene, 1280, 720, 0.55f);
    System.out.printf("FPS: %.1f | Отсечено мешлетов: %.1f%%%n", stats.fps(), stats.cullRatioPercent());
}
```

---

## 4. Полный справочник API (Java 17 и C11)

### Классы Java 17 (`package com.aether.gfx`)

| Класс / Record | Ключевые методы и поля | Назначение |
| :--- | :--- | :--- |
| **`AetherArena`** | `new AetherArena(capacityBytes, align)`, `alloc(size)`, `reset()`, `usedBytes()`, `close()` | Линейный off-heap аллокатор (Little-Endian, 0 GC) |
| **`AetherNativeBridge`** | `loadLibrary(Path)`, `nativeGenerateDemoScene(path)`, `nativeRenderDirect(aethBuf, size, w, h, angle, outRgba)` | Загрузка `.so`/`.dll` и вызов SIMD-рендера `.aeth` |
| **`AetherVoxelBridge`** | `nativeMeshVoxelChunkZods8(blocks, light, outZods8, outIdx, outStats4)` | C11 воксельный Greedy-мешер + упаковка в 8 байт |
| **`AetherLightingBridge`** | `nativeBuildCsmCascades(...)`, `nativePropagateCrossLightX(...)`, константы `CROSS_PX/NX/PZ/NZ` | 3-каскадные тени (CSM) и перенос света между чанками |
| **`GpuCapabilityRouter`** | `selectBestProfile(HardwareProbe)` → `RoutingDecision(profile, enableHiZ, enableZods8B, egptsThreshold, reason)` | Выбор пайплайна под RTX / AMD RDNA / GTX / iGPU / CPU |
| **`GpuRuleSet`** | `ultraPerformanceDefault()`, поля `waveSize`, `tileSize`, `meshletMaxVerts`, `meshletMaxTris`, `alignmentBytes` | Аппаратный контракт GPU (валидирует лимиты в конструкторе) |
| **`RenderGraph`** | `registerTransient(name)`, `addPass(name, stage, reads, writes, runnable)`, `compile(rules)`, `execute(plan)` | Автопостроение графа рендера и RAW-барьеров |
| **`AethFormatLoader`** | `loadDirect(Path)` → `SceneBuffer(header, directData, byteSize)` | Zero-copy чтение `.aeth` с диска в `DirectByteBuffer` |
| **`AetherIRLoader`** | `load(Path)` → `CompiledModule(version, flags, ruleCount, passCount, kernelCount, sourceHash64, irJsonPayload)` | Загрузка байткода `.air`, собранного компилятором `aetherc` |
| **`AetherEngine`** | `new AetherEngine(rules, arenaMB)`, `renderFrameNative(scene, w, h, angle)` → `FrameTelemetry` | Высокоуровневый фасад рендера со статистикой кадра |
| **`OpenGL46MdiBackend`** | `DrawElementsIndirectCommand(count, instanceCount, firstIndex, baseVertex, baseInstance)` | Контракт 20-байтных команд для `glMultiDrawElementsIndirect` |

### Битовая раскладка 8-байтной вершины Z-ODS (`uint64_t`)

| Биты | Поле | Диапазон / Смысл |
| :--- | :--- | :--- |
| `0..5` | `x` | Локальная координата X в чанке (`0..32`) |
| `6..14` | `y` | Локальная координата Y в чанке (`0..256`) |
| `15..20` | `z` | Локальная координата Z в чанке (`0..32`) |
| `21..23` | `face_dir` | Направление нормали (`0:+X, 1:-X, 2:+Y, 3:-Y, 4:+Z, 5:-Z`) |
| `24..25` | `ao` | Уровень Ambient Occlusion (`0..3`) |
| `26..27` | `uv_corner` | Индекс угла квада (`0..3`) для растяжения `qw × qh` в шейдере |
| `28..31` | `sky_light` | Небесный свет (`0..15`) |
| `32..35` | `block_light` | Свет от факелов/блоков (`0..15`) |
| `36..47` | `block_id` | Идентификатор блока/текстуры (`0..4095`) |
| `48..52` | `quad_w` | Ширина greedy-квада минус 1 (`0..31` → `1..32`) |
| `53..57` | `quad_h` | Высота greedy-квада минус 1 (`0..31` → `1..32`) |
| `58..63` | `flags` | Флаги (`bit 0` = вода, `bit 1` = листва, `bit 2` = лёд/полупрозрачный) |

---

## 5. Утилита компилятора `aetherc` (Pure C11)

Компилятор `dist/aetherc` (или `dist\aetherc.exe` на Windows) переводит ваш файл `.asl` в байткод `.air` и набор профильных шейдеров GLSL 460:

```bash
./dist/aetherc examples/monolith_pbr.asl dist
```

В папке `dist/` автоматически появятся:
- `monolith_pbr.air` — бинарный модуль для `AetherIRLoader`.
- `aether_v4_rtx_mesh_wave32.mesh.glsl` — для NVIDIA RTX.
- `aether_v4_amd_rdna_wave64.mesh.glsl` — для AMD RDNA.
- `aether_v4_gtx_compute_indirect.comp.glsl` — фолбэк для NVIDIA GTX (без `VK_EXT_mesh_shader`).
- `aether_v4_igpu_low_bw.comp.glsl` — профиль для встроенной графики.
- `voxel_zods8.vert.glsl` — вершинный шейдер для OpenGL 4.6 MDI.

---

## 6. Частые ошибки и диагностика

* **`UnsatisfiedLinkError` при запуске Java**: проверьте, что путь в `AetherNativeBridge.loadLibrary(...)` указывает именно на `dist/libaethergfx.so` и библиотека пересобрана под вашу ОС (`build_windows.bat` на Windows, `build_linux.sh` на Linux).
* **Пропадает часть JNI-методов (`AetherVoxelBridge` / `AetherLightingBridge`)**: убедитесь, что `JAVA_HOME` был задан *до* запуска `build_windows.bat` / `build_linux.sh`, иначе C-компилятор пропустит блок `#ifdef AETHER_HAS_JNI`.
* **`OutOfMemoryError: AetherArena exhausted`**: увеличьте стартовый размер арены (например, с 16 до 64 МБ) и не забывайте вызывать `arena.reset()` в начале каждого кадра.
* **Швы света или дыры под водой**: передавайте в `nativeMeshVoxelChunkZods8` корректный `lightDirect`, а при асинхронной догрузке соседнего чанка вызывайте `nativePropagateCrossLightX` для обновления граничных 15 вокселей.
