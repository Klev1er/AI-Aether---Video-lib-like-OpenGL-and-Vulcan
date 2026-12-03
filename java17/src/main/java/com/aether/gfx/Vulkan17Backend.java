package com.aether.gfx;

import java.nio.ByteBuffer;
import java.util.List;

/**
 * Vulkan 1.3 Mesh-Shader & Visibility-Buffer Backend Contract for Java 17 (LWJGL 3 ready).
 * Maps AetherSL GpuRuleSet + .aeth SoA Meshlet Buffers directly onto Vulkan 1.3 descriptors:
 *   - Binding 0: AethMeshletDesc[] SSBO (64-byte aligned)
 *   - Binding 1: SoA Vertex Positions/Normals SSBO
 *   - Binding 2: Packed Local Meshlet Indices SSBO
 *   - Push Constants: 64B ViewProj + 16B CamPos
 *   - Dispatch: vkCmdDrawMeshTasksEXT(cmd, meshletCount, 1, 1)
 */
public final class Vulkan17Backend {
    public record DeviceCapabilities(
        boolean supportsMeshShaderEXT,
        boolean supportsSubgroupBallot,
        boolean supportsDynamicRendering,
        int subgroupSize
    ) {}

    public record DrawDispatch(int groupCountX, int groupCountY, int groupCountZ, int barrierCount) {}

    private final GpuRuleSet rules;
    private final DeviceCapabilities caps;

    public Vulkan17Backend(GpuRuleSet rules, DeviceCapabilities caps) {
        this.rules = rules;
        this.caps = caps;
    }

    public DrawDispatch planMeshDispatch(AethFormatLoader.SceneBuffer scene, RenderGraph.CompiledPlan plan) {
        if (!caps.supportsMeshShaderEXT()) {
            throw new UnsupportedOperationException(
                "GPU lacks VK_EXT_mesh_shader; fall back to AetherNativeBridge SIMD Visibility Pipeline.");
        }
        int meshlets = scene.header().meshletCount();
        return new DrawDispatch(meshlets, 1, 1, plan.barriers().size());
    }

    public List<String> requiredVulkanExtensions() {
        return List.of(
            "VK_EXT_mesh_shader",
            "VK_KHR_dynamic_rendering",
            "VK_KHR_synchronization2",
            "VK_EXT_descriptor_indexing"
        );
    }

    public GpuRuleSet rules() { return rules; }
}
