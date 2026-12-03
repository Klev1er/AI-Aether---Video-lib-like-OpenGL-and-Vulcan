package com.aether.gfx;

/**
 * Strongly-typed GPU Hardware Rules & Memory Contracts (Java 17).
 * Mirrors @rule blocks from AetherSL (.asl) and enforces hardware invariants at runtime.
 */
public record GpuRuleSet(
    int waveSize,
    int tileSize,
    int meshletMaxVerts,
    int meshletMaxTris,
    int alignmentBytes,
    boolean zeroGcOffHeap,
    MemoryAliasingPolicy memoryAliasing,
    BarrierPolicy barrierPolicy,
    CullingPipeline cullingPipeline,
    OverdrawPolicy overdrawPolicy
) {
    public sealed interface MemoryAliasingPolicy permits AggressiveTransient, ConservativePool, Dedicated {}
    public record AggressiveTransient() implements MemoryAliasingPolicy {}
    public record ConservativePool()    implements MemoryAliasingPolicy {}
    public record Dedicated()           implements MemoryAliasingPolicy {}

    public sealed interface BarrierPolicy permits AutoSplitAsync, StrictSequential {}
    public record AutoSplitAsync()   implements BarrierPolicy {}
    public record StrictSequential() implements BarrierPolicy {}

    public enum CullingPipeline { FRUSTUM_ONLY, FRUSTUM_SPHERE_NORMAL_CONE, HI_Z_TWO_PHASE }
    public enum OverdrawPolicy  { LEGACY_FORWARD, VISIBILITY_BUFFER_STRICT_1X }

    public GpuRuleSet {
        if (alignmentBytes <= 0 || (alignmentBytes & (alignmentBytes - 1)) != 0) {
            throw new IllegalArgumentException("alignmentBytes must be a power of 2: " + alignmentBytes);
        }
        if (meshletMaxVerts > 64 || meshletMaxTris > 124) {
            throw new IllegalArgumentException("Hardware meshlet limit exceeded (max 64v / 124t)");
        }
        if (waveSize != 32 && waveSize != 64) {
            throw new IllegalArgumentException("waveSize must be 32 (NVIDIA/Apple) or 64 (AMD): " + waveSize);
        }
    }

    public static GpuRuleSet ultraPerformanceDefault() {
        return new GpuRuleSet(
            32, 16, 64, 124, 64, true,
            new AggressiveTransient(),
            new AutoSplitAsync(),
            CullingPipeline.FRUSTUM_SPHERE_NORMAL_CONE,
            OverdrawPolicy.VISIBILITY_BUFFER_STRICT_1X
        );
    }
}
