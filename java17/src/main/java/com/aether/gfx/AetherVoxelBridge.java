package com.aether.gfx;

import java.nio.ByteBuffer;

/**
 * Zero-GC JNI bridge for native C11/SIMD Voxel Greedy Meshing -> 8-byte Z-ODS (uint64_t).
 * Pass pre-allocated DirectByteBuffers from AetherArena to eliminate heap/GC churn.
 */
public final class AetherVoxelBridge {
    public record MeshStats(int quadCount, int vertexCount, int indexCount, int zodsBytesUsed) {}

    public static native int nativeMeshVoxelChunkZods8(
        ByteBuffer blocksDirect,   // uint16_t[16*128*16]
        ByteBuffer lightDirect,    // uint8_t[16*128*16]
        ByteBuffer outZods8Direct, // uint64_t[] (8 bytes/vertex)
        ByteBuffer outIdxDirect,   // uint32_t[]
        int[] outStats4            // [quads, verts, indices, bytesUsed]
    );
}
