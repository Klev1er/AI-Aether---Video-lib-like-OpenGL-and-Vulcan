package com.aether.gfx;

import java.nio.ByteBuffer;
import java.nio.file.Path;

/**
 * Zero-copy JNI bridge to libaethergfx.so / aethergfx.dll.
 * Passes DirectByteBuffer pointers straight to C11/SIMD OpenMP kernels.
 */
public final class AetherNativeBridge {
    private static volatile boolean loaded = false;

    public static void loadLibrary(Path nativeLibPath) {
        if (!loaded) {
            System.load(nativeLibPath.toAbsolutePath().toString());
            loaded = true;
        }
    }

    public static native int nativeGenerateDemoScene(String outPath);

    /**
     * Renders an off-heap .aeth scene directly into an off-heap RGBA8 framebuffer.
     * Returns telemetry array: [totalMeshlets, culledMeshlets, totalTris, drawnTris,
     * visPixelsShaded, cullMs, visRasterMs, deferredPbrMs, totalFrameMs].
     */
    public static native double[] nativeRenderDirect(
        ByteBuffer aethDirectBuf, int aethSize,
        int width, int height, float camAngleRad,
        ByteBuffer outRgbaDirectBuf
    );
}
