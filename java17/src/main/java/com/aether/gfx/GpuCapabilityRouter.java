package com.aether.gfx;

/**
 * Runtime Hardware Capability Router for Java 17 (Aether-17 v3.0 Unified).
 * Automatically selects the optimal safe pipeline for GTX, RTX, AMD RDNA, iGPU, or CPU SIMD
 * without crashing when VK_EXT_mesh_shader or VK_KHR_ray_query are absent.
 */
public final class GpuCapabilityRouter {
    public enum BackendProfile {
        RTX_MESH_WAVE32,
        AMD_RDNA_WAVE64,
        GTX_COMPUTE_INDIRECT,
        IGPU_LOW_BW,
        CPU_SIMD_FALLBACK
    }

    public record HardwareProbe(
        String deviceName,
        int vendorId,          // 0x10DE=NVIDIA, 0x1002=AMD, 0x8086=Intel
        long vramMegabytes,
        int subgroupSize,
        boolean hasMeshShaderExt,
        boolean hasRayQueryExt,
        boolean hasDrawIndirectCount
    ) {}

    public record RoutingDecision(
        BackendProfile profile,
        boolean enableHiZ,
        boolean enableZods8B,
        float egptsThreshold,
        String reason
    ) {}

    public static RoutingDecision selectBestProfile(HardwareProbe hw) {
        if (hw.hasMeshShaderExt() && hw.vendorId() == 0x10DE) {
            return new RoutingDecision(
                BackendProfile.RTX_MESH_WAVE32, true, true, 0.12f,
                "NVIDIA RTX detected: VK_EXT_mesh_shader (Wave32) + Hi-Z + Z-ODS"
            );
        }
        if (hw.hasMeshShaderExt() && hw.vendorId() == 0x1002) {
            return new RoutingDecision(
                BackendProfile.AMD_RDNA_WAVE64, true, true, 0.13f,
                "AMD RDNA detected: VK_EXT_mesh_shader (Wave64 64-bit ballot) + Hi-Z + Z-ODS"
            );
        }
        if (hw.hasDrawIndirectCount() && hw.vramMegabytes() >= 3072) {
            return new RoutingDecision(
                BackendProfile.GTX_COMPUTE_INDIRECT, true, true, 0.14f,
                "GTX / Non-Mesh GPU detected: Compute Culler + vkCmdDrawIndexedIndirectCount"
            );
        }
        if (hw.vramMegabytes() > 0) {
            return new RoutingDecision(
                BackendProfile.IGPU_LOW_BW, true, true, 0.18f,
                "Integrated / Low-BW GPU detected: Z-ODS 8B + Aggressive EGPTS (0.18)"
            );
        }
        return new RoutingDecision(
            BackendProfile.CPU_SIMD_FALLBACK, true, true, 0.14f,
            "No Vulkan GPU available: Native C11/OpenMP SIMD Visibility-Buffer fallback"
        );
    }
}
