#ifndef AETHER_CORE_H
#define AETHER_CORE_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AETH_MAGIC_0 'A'
#define AETH_MAGIC_1 'E'
#define AETH_MAGIC_2 'T'
#define AETH_MAGIC_3 'H'
#define AETH_VERSION 0x1701

#define AETH_MAX_VERTS_PER_MESHLET 64
#define AETH_MAX_TRIS_PER_MESHLET  124
#define AETH_TILE_SIZE             16

// 64-byte cache-line aligned .aeth file header
typedef struct  {
    uint8_t  magic[4];         // "AETH"
    uint16_t version;          // 0x1701 (Java 17 compatible v1)
    uint16_t flags;            // bit0=SoA, bit1=NormalCones, bit2=PBRMaterials
    uint32_t meshlet_count;
    uint32_t total_vertices;
    uint32_t total_triangles;
    uint32_t material_count;
    uint64_t meshlet_offset;
    uint64_t vertex_soa_offset;
    uint64_t index_offset;
    uint64_t material_offset;
} AethFileHeader;

// 64-byte cache-line aligned Meshlet Descriptor (Hardware-friendly)
typedef struct  {
    float    bound_cx, bound_cy, bound_cz, bound_r;   // Bounding sphere
    float    cone_ax, cone_ay, cone_az, cone_cutoff;  // Normal cone for 1-dot backface cull
    uint32_t vert_offset;
    uint32_t tri_offset;
    uint16_t vert_count;
    uint16_t tri_count;
    uint16_t material_id;
    uint16_t flags;
    uint32_t pad[4];
} AethMeshletDesc;

// PBR Material (32 bytes aligned)
typedef struct  {
    float albedo_r, albedo_g, albedo_b;
    float metallic;
    float roughness;
    float emissive_r, emissive_g, emissive_b;
} AethMaterial;

// Per-frame telemetry returned to Java 17
typedef struct {
    uint32_t total_meshlets;
    uint32_t culled_meshlets;
    uint32_t total_triangles;
    uint32_t drawn_triangles;
    uint64_t vis_pixels_shaded;
    double   cull_and_bin_ms;
    double   raster_vis_ms;
    double   deferred_pbr_ms;
    double   total_frame_ms;
} AetherFrameStats;

// Core C API (also exposed via JNI to Java 17)
int aether_generate_demo_scene(const char* out_aeth_path);
int aether_render_aeth_to_rgba(
    const uint8_t* aeth_data,
    size_t aeth_size,
    int width,
    int height,
    float cam_angle_rad,
    uint8_t* out_rgba,
    AetherFrameStats* out_stats
);

#ifdef __cplusplus
}
#endif

#endif // AETHER_CORE_H
