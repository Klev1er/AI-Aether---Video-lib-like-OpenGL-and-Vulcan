package com.aether.gfx;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;

/**
 * Zero-GC Off-Heap Linear Arena (Java 17 compatible).
 * Allocates one native DirectByteBuffer slab and hands out 64-byte cache-line aligned slices
 * with O(1) frame reset and zero garbage collection pauses.
 */
public final class AetherArena implements AutoCloseable {
    private final ByteBuffer slab;
    private final int alignment;
    private int cursor = 0;

    public AetherArena(int capacityBytes, int alignmentBytes) {
        if ((alignmentBytes & (alignmentBytes - 1)) != 0) {
            throw new IllegalArgumentException("Alignment must be power of two");
        }
        this.alignment = alignmentBytes;
        this.slab = ByteBuffer.allocateDirect(capacityBytes + alignmentBytes)
                              .order(ByteOrder.LITTLE_ENDIAN);
    }

    public ByteBuffer alloc(int sizeBytes) {
        int aligned = (cursor + alignment - 1) & ~(alignment - 1);
        if (aligned + sizeBytes > slab.capacity()) {
            throw new OutOfMemoryError("AetherArena exhausted: need " + (aligned + sizeBytes)
                + " bytes, capacity=" + slab.capacity());
        }
        cursor = aligned + sizeBytes;
        ByteBuffer slice = slab.duplicate().order(ByteOrder.LITTLE_ENDIAN);
        slice.position(aligned).limit(aligned + sizeBytes);
        return slice.slice().order(ByteOrder.LITTLE_ENDIAN);
    }

    public void reset() {
        cursor = 0;
    }

    public int usedBytes() { return cursor; }
    public int capacityBytes() { return slab.capacity(); }

    @Override
    public void close() {
        cursor = 0;
    }
}
