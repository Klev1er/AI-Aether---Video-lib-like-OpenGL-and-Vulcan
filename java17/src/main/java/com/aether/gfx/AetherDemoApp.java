package com.aether.gfx;

import java.nio.file.Path;
import java.util.List;

/**
 * Ready-to-run Java 17 entry point demonstrating Aether-17 Engine,
 * AetherSL (.air) bytecode loading, .aeth zero-copy streaming, and RenderGraph compilation.
 */
public final class AetherDemoApp {
    public static void main(String[] args) throws Exception {
        Path dist = Path.of(args.length > 0 ? args[0] : "dist");

        // 1. Load compiled AetherSL bytecode (.air)
        var ir = AetherIRLoader.load(dist.resolve("monolith_pbr.air"));
        System.out.printf("[Aether-17] Loaded AetherIR v0x%04X | rules=%d passes=%d kernels=%d%n",
            ir.version(), ir.ruleCount(), ir.passCount(), ir.kernelCount());

        // 2. Load zero-copy off-heap .aeth Meshlet scene
        var scene = AethFormatLoader.loadDirect(dist.resolve("monolith_scene.aeth"));
        System.out.printf("[Aether-17] Loaded .aeth scene | meshlets=%d tris=%d verts=%d%n",
            scene.header().meshletCount(), scene.header().totalTriangles(), scene.header().totalVertices());

        // 3. Compile RenderGraph with GPU hardware rules
        var rules = GpuRuleSet.ultraPerformanceDefault();
        var graph = new RenderGraph()
            .registerTransient("VisBuffer")
            .addPass("MeshletCullAndBin", "mesh_compute", List.of("SceneAethBuffer"), List.of("VisBuffer"), () -> {})
            .addPass("DeferredVisResolve", "compute_resolve", List.of("VisBuffer", "SceneAethBuffer"), List.of("ColorHDR"), () -> {});
        var plan = graph.compile(rules);
        System.out.printf("[Aether-17] RenderGraph compiled | barriers=%d transientResources=%s%n",
            plan.barriers().size(), plan.transientLifetimes().keySet());

        // 4. Execute native SIMD Visibility Buffer render via zero-copy JNI
        AetherNativeBridge.loadLibrary(dist.resolve("libaethergfx.so"));
        try (var engine = new AetherEngine(rules, 16)) {
            var stats = engine.renderFrameNative(scene, 1280, 720, 0.55f);
            System.out.printf("[Aether-17] Frame rendered in %.2f ms (%.1f FPS) | Meshlets culled: %.1f%% | 1x VisPixels: %d%n",
                stats.totalFrameMs(), stats.fps(), stats.cullRatioPercent(), stats.visPixelsShaded());
        }
    }
}
