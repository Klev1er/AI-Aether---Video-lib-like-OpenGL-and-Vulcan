package com.aether.gfx;

/**
 * OpenGL 4.5/4.6 AZDO (Approaching Zero Driver Overhead) Contract for Java 17 + LWJGL 3.
 * Replaces per-chunk glDrawElements + uniform Matrix4f uploads with a single
 * glMultiDrawElementsIndirect call reading 8-byte Z-ODS vertices and ChunkTransforms SSBO.
 */
public final class OpenGL46MdiBackend {
    public static final int INDIRECT_CMD_BYTES = 20; // 5 * uint32 (DrawElementsIndirectCommand)
    public static final int ZODS8_VERTEX_BYTES = 8;  // uint64_t packed vertex

    public record DrawElementsIndirectCommand(
        int count,
        int instanceCount,
        int firstIndex,
        int baseVertex,
        int baseInstance
    ) {}
}
