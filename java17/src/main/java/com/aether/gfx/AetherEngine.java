package com.aether.gfx;

import java.nio.ByteBuffer;

/**
 * Main Aether-17 Engine Facade (Java 17).
 * Coordinates zero-GC off-heap arena, GpuRuleSet validation, RenderGraph, and Native/Vulkan dispatch.
 */
public final class AetherEngine implements AutoCloseable {
    public record FrameTelemetry(
        int totalMeshlets, int culledMeshlets,
        int totalTriangles, int drawnTriangles,
        long visPixelsShaded,
        double cullMs, double visRasterMs, double deferredPbrMs, double totalFrameMs
    ) {
        public double fps() { return totalFrameMs > 0 ? 1000.0 / totalFrameMs : 0.0; }
        public double cullRatioPercent() { return totalMeshlets > 0 ? (100.0 * culledMeshlets / totalMeshlets) : 0.0; }
    }

    private final GpuRuleSet rules;
    private final AetherArena frameArena;

    public AetherEngine(GpuRuleSet rules, int arenaMegabytes) {
        this.rules = rules;
        this.frameArena = new AetherArena(arenaMegabytes * 1024 * 1024, rules.alignmentBytes());
    }

    public FrameTelemetry renderFrameNative(AethFormatLoader.SceneBuffer scene, int width, int height, float camAngleRad) {
        frameArena.reset();
        ByteBuffer rgbaOut = frameArena.alloc(width * height * 4);
        double[] raw = AetherNativeBridge.nativeRenderDirect(
            scene.directData(), scene.byteSize(), width, height, camAngleRad, rgbaOut
        );
        if (raw == null) throw new IllegalStateException("Native Aether-17 render returned error");
        return new FrameTelemetry(
            (int) raw[0], (int) raw[1], (int) raw[2], (int) raw[3],
            (long) raw[4], raw[5], raw[6], raw[7], raw[8]
        );
    }

    public GpuRuleSet rules() { return rules; }

    @Override
    public void close() {
        frameArena.close();
    }
}
