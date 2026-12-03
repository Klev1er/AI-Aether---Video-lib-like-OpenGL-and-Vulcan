// ============================================================================
// AetherSL v1.0 — Experimental GPU-Rule & Meshlet Shading Language
// Target: Aether-17 Engine (Java 17 + Vulkan 1.3 / Native SIMD Visibility Pipe)
// ============================================================================

@rule GpuHardwareContract {
    wave_size          = 32;
    tile_size          = 16;
    meshlet_max_verts  = 64;
    meshlet_max_tris   = 124;
    alignment_bytes    = 64;
    zero_gc_offheap    = true;
    memory_aliasing    = "aggressive_transient";
    barrier_mode       = "auto_split_async";
    culling_pipeline   = "frustum_sphere_normal_cone";
    overdraw_policy    = "visibility_buffer_strict_1x";
}

@resource VisBuffer {
    format = "R64_UINT";
    scope  = "transient";
    layout = "tile_local_l1";
}

@resource ColorHDR {
    format = "RGBA16_FLOAT";
    scope  = "persistent";
    layout = "optimal_present";
}

@pass MeshletCullAndBin {
    stage   = "mesh_compute";
    reads   = ["SceneAethBuffer", "CameraUBO"];
    writes  = ["VisBuffer"];
    rule    = "GpuHardwareContract";
    kernel  = "meshlet_vis_raster";
}

@pass DeferredVisResolve {
    stage   = "compute_resolve";
    reads   = ["VisBuffer", "SceneAethBuffer", "MaterialTable"];
    writes  = ["ColorHDR"];
    rule    = "GpuHardwareContract";
    kernel  = "pbr_aces_resolve";
}

@kernel meshlet_vis_raster(meshlet: AethMeshlet, cam: CameraState) -> VisPixel {
    // 1. Cluster-level frustum + normal-cone backface rejection (1 dot product)
    if (!sphere_in_frustum(meshlet.bounds, cam.frustum)) discard_cluster;
    if (dot(normalize(meshlet.cone_apex - cam.pos), meshlet.cone_axis) >= meshlet.cone_cutoff) discard_cluster;

    // 2. Transform SoA vertices & pack 64-bit Visibility ID: (depth32 | meshlet16 | tri16)
    emit_vis64(depth_f32, meshlet.id, tri.id);
}

@kernel pbr_aces_resolve(vis: VisPixel, mat: PbrMaterial) -> ColorHDR {
    // Shade every visible screen pixel strictly ONCE (0% wasted fragment overdraw)
    let N = unpack_oct16(vis.normal_oct);
    let brdf = ggx_smith_brdf(N, V, L, mat.albedo, mat.metallic, mat.roughness);
    let rim  = fresnel_schlick(max(dot(N, V), 0.0), mat.f0) * mat.rim_boost;
    return aces_filmic_tonemap(brdf + rim + mat.emissive);
}
