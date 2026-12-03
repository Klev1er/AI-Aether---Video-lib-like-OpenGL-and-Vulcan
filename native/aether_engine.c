#define _POSIX_C_SOURCE 200809L
#include "aether_core.h"
#include "aether_platform.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#ifdef _OPENMP
#include <omp.h>
#endif

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define now_ms() aether_now_ms()

typedef struct { float x, y, z; } Vec3;
static inline Vec3 v3(float x, float y, float z) { Vec3 r = {x,y,z}; return r; }
static inline Vec3 v3_add(Vec3 a, Vec3 b) { return v3(a.x+b.x, a.y+b.y, a.z+b.z); }
static inline Vec3 v3_sub(Vec3 a, Vec3 b) { return v3(a.x-b.x, a.y-b.y, a.z-b.z); }
static inline Vec3 v3_mul(Vec3 a, float s) { return v3(a.x*s, a.y*s, a.z*s); }
static inline float v3_dot(Vec3 a, Vec3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
static inline Vec3 v3_cross(Vec3 a, Vec3 b) {
    return v3(a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x);
}
static inline Vec3 v3_norm(Vec3 a) {
    float l = sqrtf(v3_dot(a, a));
    return l > 1e-7f ? v3_mul(a, 1.0f / l) : v3(0, 1, 0);
}
static inline float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

// ============================================================================
// Procedural Scene Builder -> .aeth Binary Meshlet Format (64-byte SoA)
// ============================================================================
typedef struct {
    float* vx; float* vy; float* vz;
    float* nx; float* ny; float* nz;
    uint32_t v_count, v_cap;

    uint32_t* idx; // 3 per triangle (local to meshlet)
    uint32_t i_count, i_cap;

    AethMeshletDesc* meshlets;
    uint32_t m_count, m_cap;
} SceneBuilder;

static void sb_init(SceneBuilder* sb) {
    memset(sb, 0, sizeof(*sb));
    sb->v_cap = 131072; sb->i_cap = 524288; sb->m_cap = 4096;
    sb->vx = (float*)malloc(sb->v_cap * sizeof(float));
    sb->vy = (float*)malloc(sb->v_cap * sizeof(float));
    sb->vz = (float*)malloc(sb->v_cap * sizeof(float));
    sb->nx = (float*)malloc(sb->v_cap * sizeof(float));
    sb->ny = (float*)malloc(sb->v_cap * sizeof(float));
    sb->nz = (float*)malloc(sb->v_cap * sizeof(float));
    sb->idx = (uint32_t*)malloc(sb->i_cap * sizeof(uint32_t));
    sb->meshlets = (AethMeshletDesc*)calloc(sb->m_cap, sizeof(AethMeshletDesc));
}

static void sb_free(SceneBuilder* sb) {
    free(sb->vx); free(sb->vy); free(sb->vz);
    free(sb->nx); free(sb->ny); free(sb->nz);
    free(sb->idx); free(sb->meshlets);
}

static void sb_add_patch_meshlet(
    SceneBuilder* sb,
    const Vec3* grid_pos, const Vec3* grid_norm,
    int cols, int rows, uint16_t mat_id
) {
    // Expects cols*rows <= 64 and (cols-1)*(rows-1)*2 <= 124
    uint32_t v_off = sb->v_count;
    uint32_t t_off = sb->i_count / 3;
    int vc = cols * rows;
    int tc = (cols - 1) * (rows - 1) * 2;

    Vec3 center = v3(0,0,0);
    Vec3 avg_n  = v3(0,0,0);
    for (int i = 0; i < vc; i++) {
        sb->vx[v_off + i] = grid_pos[i].x;
        sb->vy[v_off + i] = grid_pos[i].y;
        sb->vz[v_off + i] = grid_pos[i].z;
        sb->nx[v_off + i] = grid_norm[i].x;
        sb->ny[v_off + i] = grid_norm[i].y;
        sb->nz[v_off + i] = grid_norm[i].z;
        center = v3_add(center, grid_pos[i]);
        avg_n  = v3_add(avg_n, grid_norm[i]);
    }
    center = v3_mul(center, 1.0f / (float)vc);
    avg_n  = v3_norm(avg_n);

    float max_r2 = 0.0f;
    float min_dot = 1.0f;
    for (int i = 0; i < vc; i++) {
        Vec3 d = v3_sub(grid_pos[i], center);
        float r2 = v3_dot(d, d);
        if (r2 > max_r2) max_r2 = r2;
        float nd = v3_dot(grid_norm[i], avg_n);
        if (nd < min_dot) min_dot = nd;
    }

    // Normal cone cutoff: sin(half_angle) = sqrt(1 - min_dot^2)
    // If min_dot <= 0.15, cluster spans > 80 deg -> disable cone cull (cutoff = 1.0f)
    float cone_cutoff = (min_dot > 0.15f) ? sqrtf(fmaxf(0.0f, 1.0f - min_dot * min_dot)) : 1.0f;

    uint32_t idx_pos = sb->i_count;
    for (int r = 0; r < rows - 1; r++) {
        for (int c = 0; c < cols - 1; c++) {
            uint32_t i00 = r * cols + c;
            uint32_t i10 = r * cols + (c + 1);
            uint32_t i01 = (r + 1) * cols + c;
            uint32_t i11 = (r + 1) * cols + (c + 1);
            sb->idx[idx_pos++] = i00; sb->idx[idx_pos++] = i11; sb->idx[idx_pos++] = i10;
            sb->idx[idx_pos++] = i00; sb->idx[idx_pos++] = i01; sb->idx[idx_pos++] = i11;
        }
    }

    AethMeshletDesc* m = &sb->meshlets[sb->m_count++];
    m->bound_cx = center.x; m->bound_cy = center.y; m->bound_cz = center.z;
    m->bound_r  = sqrtf(max_r2);
    m->cone_ax  = avg_n.x;  m->cone_ay  = avg_n.y;  m->cone_az  = avg_n.z;
    m->cone_cutoff = cone_cutoff;
    m->vert_offset = v_off;
    m->tri_offset  = t_off;
    m->vert_count  = (uint16_t)vc;
    m->tri_count   = (uint16_t)tc;
    m->material_id = mat_id;
    m->flags       = 1;

    sb->v_count += (uint32_t)vc;
    sb->i_count  = idx_pos;
}

static Vec3 torus_knot_pt(float u, float p, float q, float R, float r_mod) {
    float cu = cosf(u), su = sinf(u);
    float qu = (q / p) * u;
    float cqu = cosf(qu), squ = sinf(qu);
    float rad = R + r_mod * cqu;
    return v3(rad * cu, r_mod * squ, rad * su);
}

static void add_torus_knot(SceneBuilder* sb, int seg_u, int seg_v, float tube_r, uint16_t mat_id) {
    // Patch size: 8x8 vertices = 64 verts, 7x7*2 = 98 tris (fits 64v/124t hardware meshlet!)
    const int pu = 7, pv = 7;
    Vec3 gp[64], gn[64];
    float p = 2.0f, q = 3.0f, R = 1.65f, r_mod = 0.65f;

    for (int u0 = 0; u0 < seg_u; u0 += pu) {
        for (int v0 = 0; v0 < seg_v; v0 += pv) {
            for (int du = 0; du <= pu; du++) {
                float u = ((float)(u0 + du) / (float)seg_u) * 2.0f * (float)M_PI * p;
                Vec3 c0 = torus_knot_pt(u, p, q, R, r_mod);
                Vec3 c1 = torus_knot_pt(u + 0.002f, p, q, R, r_mod);
                Vec3 T  = v3_norm(v3_sub(c1, c0));
                Vec3 up = fabsf(T.y) < 0.9f ? v3(0, 1, 0) : v3(1, 0, 0);
                Vec3 B  = v3_norm(v3_cross(T, up));
                Vec3 N0 = v3_norm(v3_cross(B, T));

                for (int dv = 0; dv <= pv; dv++) {
                    float v = ((float)(v0 + dv) / (float)seg_v) * 2.0f * (float)M_PI;
                    float cv = cosf(v), sv = sinf(v);
                    Vec3 nrm = v3_norm(v3_add(v3_mul(N0, cv), v3_mul(B, sv)));
                    Vec3 pos = v3_add(c0, v3_mul(nrm, tube_r));
                    pos.y += 1.35f; // elevate above floor
                    int idx = du * (pv + 1) + dv;
                    gp[idx] = pos;
                    gn[idx] = nrm;
                }
            }
            sb_add_patch_meshlet(sb, gp, gn, pv + 1, pu + 1, mat_id);
        }
    }
}

static void add_sphere(SceneBuilder* sb, Vec3 center, float radius, int seg_u, int seg_v, uint16_t mat_id) {
    const int pu = 7, pv = 7;
    Vec3 gp[64], gn[64];
    for (int u0 = 0; u0 < seg_u; u0 += pu) {
        for (int v0 = 0; v0 < seg_v; v0 += pv) {
            for (int du = 0; du <= pu; du++) {
                float theta = ((float)(u0 + du) / (float)seg_u) * (float)M_PI;
                float st = sinf(theta), ct = cosf(theta);
                for (int dv = 0; dv <= pv; dv++) {
                    float phi = ((float)(v0 + dv) / (float)seg_v) * 2.0f * (float)M_PI;
                    Vec3 nrm = v3(st * cosf(phi), ct, st * sinf(phi));
                    Vec3 pos = v3_add(center, v3_mul(nrm, radius));
                    int idx = du * (pv + 1) + dv;
                    gp[idx] = pos;
                    gn[idx] = nrm;
                }
            }
            sb_add_patch_meshlet(sb, gp, gn, pv + 1, pu + 1, mat_id);
        }
    }
}

int aether_generate_demo_scene(const char* out_aeth_path) {
    SceneBuilder sb;
    sb_init(&sb);

    // 1. Centerpiece High-Poly Gold Torus Knot (210x42 = ~17,640 tris)
    add_torus_knot(&sb, 210, 42, 0.34f, 0);

    // 2. Central Glowing Cyan Core Sphere (28x56 = ~3,136 tris)
    add_sphere(&sb, v3(0.0f, 1.35f, 0.0f), 0.58f, 28, 56, 1);

    // 3. 6 Orbiting Brushed-Titanium & Obsidian Monolith Spheres (~18,816 tris)
    for (int k = 0; k < 6; k++) {
        float ang = (float)k * ((float)M_PI * 2.0f / 6.0f) + 0.35f;
        float dist = 3.25f;
        float y = 1.15f + 0.45f * sinf(ang * 2.0f);
        uint16_t mid = (k % 2 == 0) ? 2 : 3;
        add_sphere(&sb, v3(cosf(ang)*dist, y, sinf(ang)*dist), 0.42f, 28, 56, mid);
    }

    AethMaterial mats[4] = {
        // 0: Brushed Gold PBR
        { 1.00f, 0.76f, 0.33f, 0.92f, 0.22f, 0.02f, 0.01f, 0.00f },
        // 1: Cyan Energy Core
        { 0.15f, 0.88f, 1.00f, 0.20f, 0.15f, 0.12f, 0.75f, 1.15f },
        // 2: Brushed Titanium
        { 0.78f, 0.82f, 0.88f, 0.88f, 0.28f, 0.00f, 0.00f, 0.00f },
        // 3: Crimson Anodized Alloy
        { 0.92f, 0.22f, 0.28f, 0.82f, 0.24f, 0.06f, 0.01f, 0.02f }
    };

    AethFileHeader hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic[0] = AETH_MAGIC_0; hdr.magic[1] = AETH_MAGIC_1;
    hdr.magic[2] = AETH_MAGIC_2; hdr.magic[3] = AETH_MAGIC_3;
    hdr.version = AETH_VERSION;
    hdr.flags   = 0x07;
    hdr.meshlet_count   = sb.m_count;
    hdr.total_vertices  = sb.v_count;
    hdr.total_triangles = sb.i_count / 3;
    hdr.material_count  = 4;

    uint64_t off = sizeof(AethFileHeader);
    hdr.meshlet_offset    = off; off += (uint64_t)sb.m_count * sizeof(AethMeshletDesc);
    off = (off + 63) & ~63ULL;
    hdr.vertex_soa_offset = off; off += (uint64_t)sb.v_count * 6 * sizeof(float);
    off = (off + 63) & ~63ULL;
    hdr.index_offset      = off; off += (uint64_t)sb.i_count * sizeof(uint32_t);
    off = (off + 63) & ~63ULL;
    hdr.material_offset   = off;

    FILE* f = fopen(out_aeth_path, "wb");
    if (!f) { sb_free(&sb); return -1; }

    fwrite(&hdr, sizeof(hdr), 1, f);
    fseek(f, (long)hdr.meshlet_offset, SEEK_SET);
    fwrite(sb.meshlets, sizeof(AethMeshletDesc), sb.m_count, f);

    fseek(f, (long)hdr.vertex_soa_offset, SEEK_SET);
    fwrite(sb.vx, sizeof(float), sb.v_count, f);
    fwrite(sb.vy, sizeof(float), sb.v_count, f);
    fwrite(sb.vz, sizeof(float), sb.v_count, f);
    fwrite(sb.nx, sizeof(float), sb.v_count, f);
    fwrite(sb.ny, sizeof(float), sb.v_count, f);
    fwrite(sb.nz, sizeof(float), sb.v_count, f);

    fseek(f, (long)hdr.index_offset, SEEK_SET);
    fwrite(sb.idx, sizeof(uint32_t), sb.i_count, f);

    fseek(f, (long)hdr.material_offset, SEEK_SET);
    fwrite(mats, sizeof(AethMaterial), 4, f);

    fclose(f);
    sb_free(&sb);
    return 0;
}

// ============================================================================
// Visibility-Buffer + Meshlet Cone Culling + Deferred PBR Renderer
// ============================================================================
static inline Vec3 aces_tonemap(Vec3 x) {
    float a = 2.51f, b = 0.03f, c = 2.43f, d = 0.59f, e = 0.14f;
    return v3(
        clampf((x.x*(a*x.x+b))/(x.x*(c*x.x+d)+e), 0.0f, 1.0f),
        clampf((x.y*(a*x.y+b))/(x.y*(c*x.y+d)+e), 0.0f, 1.0f),
        clampf((x.z*(a*x.z+b))/(x.z*(c*x.z+d)+e), 0.0f, 1.0f)
    );
}

static inline float edge_fn(float ax, float ay, float bx, float by, float cx, float cy) {
    return (cx - ax) * (by - ay) - (cy - ay) * (bx - ax);
}

typedef struct {
    float sx, sy, inv_z;
} ScreenVert;

int aether_render_aeth_to_rgba(
    const uint8_t* aeth_data,
    size_t aeth_size,
    int width,
    int height,
    float cam_angle_rad,
    uint8_t* out_rgba,
    AetherFrameStats* out_stats
) {
    if (!aeth_data || aeth_size < sizeof(AethFileHeader) || !out_rgba) return -1;
    const AethFileHeader* hdr = (const AethFileHeader*)aeth_data;
    if (hdr->magic[0] != 'A' || hdr->magic[1] != 'E' || hdr->magic[2] != 'T' || hdr->magic[3] != 'H') return -2;

    double t0 = now_ms();

    const AethMeshletDesc* meshlets = (const AethMeshletDesc*)(aeth_data + hdr->meshlet_offset);
    const float* vx = (const float*)(aeth_data + hdr->vertex_soa_offset);
    const float* vy = vx + hdr->total_vertices;
    const float* vz = vy + hdr->total_vertices;
    const float* nx = vz + hdr->total_vertices;
    const float* ny = nx + hdr->total_vertices;
    const float* nz = ny + hdr->total_vertices;
    const uint32_t* idx = (const uint32_t*)(aeth_data + hdr->index_offset);
    const AethMaterial* mats = (const AethMaterial*)(aeth_data + hdr->material_offset);

    // Camera setup
    float cam_dist = 6.2f;
    Vec3 cam_pos = v3(sinf(cam_angle_rad) * cam_dist, 2.75f, cosf(cam_angle_rad) * cam_dist);
    Vec3 target  = v3(0.0f, 1.25f, 0.0f);
    Vec3 fwd     = v3_norm(v3_sub(target, cam_pos));
    Vec3 right   = v3_norm(v3_cross(fwd, v3(0.0f, 1.0f, 0.0f)));
    Vec3 up      = v3_cross(right, fwd);

    float fov = 48.0f * (float)M_PI / 180.0f;
    float f_scale = 1.0f / tanf(fov * 0.5f);
    float aspect = (float)width / (float)height;
    float half_w = 0.5f * (float)width;
    float half_h = 0.5f * (float)height;

    // Visibility Buffer: 32-bit depth + 32-bit vis_id ((meshlet_id << 12) | local_tri_id)
    size_t npix = (size_t)width * (size_t)height;
    float*    depth_buf = (float*)malloc(npix * sizeof(float));
    uint32_t* vis_buf   = (uint32_t*)malloc(npix * sizeof(uint32_t));
    // Compact barycentric cache (u, v as uint16_t)
    uint16_t* bary_u    = (uint16_t*)malloc(npix * sizeof(uint16_t));
    uint16_t* bary_v    = (uint16_t*)malloc(npix * sizeof(uint16_t));

    for (size_t i = 0; i < npix; i++) {
        depth_buf[i] = 1e9f;
        vis_buf[i]   = 0xFFFFFFFFu;
    }

    // Phase 1: Meshlet Frustum + Normal-Cone Culling
    uint32_t* visible_meshlets = (uint32_t*)malloc(hdr->meshlet_count * sizeof(uint32_t));
    uint32_t vis_m_count = 0;
    uint32_t culled_count = 0;

    for (uint32_t m = 0; m < hdr->meshlet_count; m++) {
        const AethMeshletDesc* md = &meshlets[m];
        Vec3 center = v3(md->bound_cx, md->bound_cy, md->bound_cz);
        Vec3 rel = v3_sub(center, cam_pos);
        float cz = v3_dot(rel, fwd);
        if (cz + md->bound_r < 0.2f) { culled_count++; continue; }

        // 1-dot Normal-Cone Backface Rejection
        if (md->cone_cutoff < 0.99f) {
            float dist = sqrtf(v3_dot(rel, rel));
            Vec3 view_dir = v3_mul(rel, 1.0f / fmaxf(dist, 1e-5f));
            Vec3 cone_ax = v3(md->cone_ax, md->cone_ay, md->cone_az);
            // Adjust for bounding sphere radius angular spread
            float conservative_cut = md->cone_cutoff + (md->bound_r / fmaxf(dist, 0.2f));
            if (v3_dot(view_dir, cone_ax) >= conservative_cut) {
                culled_count++;
                continue;
            }
        }
        visible_meshlets[vis_m_count++] = m;
    }

    double t1 = now_ms();

    // Phase 2: Visibility Buffer Rasterization (writes depth + IDs only, zero shading!)
    uint32_t drawn_tris = 0;
    ScreenVert sv[AETH_MAX_VERTS_PER_MESHLET];

    for (uint32_t vm = 0; vm < vis_m_count; vm++) {
        uint32_t m_id = visible_meshlets[vm];
        const AethMeshletDesc* md = &meshlets[m_id];
        uint32_t v0 = md->vert_offset;

        for (uint32_t i = 0; i < md->vert_count; i++) {
            Vec3 p = v3(vx[v0+i] - cam_pos.x, vy[v0+i] - cam_pos.y, vz[v0+i] - cam_pos.z);
            float z = v3_dot(p, fwd);
            float x = v3_dot(p, right);
            float y = v3_dot(p, up);
            float inv_z = 1.0f / fmaxf(z, 0.05f);
            sv[i].sx = half_w + (x * f_scale / aspect) * inv_z * half_w;
            sv[i].sy = half_h - (y * f_scale) * inv_z * half_h;
            sv[i].inv_z = inv_z;
        }

        const uint32_t* t_idx = idx + md->tri_offset * 3;
        for (uint32_t t = 0; t < md->tri_count; t++) {
            uint32_t i0 = t_idx[t*3 + 0];
            uint32_t i1 = t_idx[t*3 + 1];
            uint32_t i2 = t_idx[t*3 + 2];

            float x0 = sv[i0].sx, y0 = sv[i0].sy, iz0 = sv[i0].inv_z;
            float x1 = sv[i1].sx, y1 = sv[i1].sy, iz1 = sv[i1].inv_z;
            float x2 = sv[i2].sx, y2 = sv[i2].sy, iz2 = sv[i2].inv_z;

            float area = edge_fn(x0, y0, x1, y1, x2, y2);
            if (fabsf(area) < 1e-4f) continue;
            // Check geometric facing against camera using vertex 0 normal
            Vec3 n0 = v3(nx[v0+i0], ny[v0+i0], nz[v0+i0]);
            Vec3 p0 = v3(vx[v0+i0] - cam_pos.x, vy[v0+i0] - cam_pos.y, vz[v0+i0] - cam_pos.z);
            if (v3_dot(n0, p0) > 0.35f * sqrtf(v3_dot(p0, p0))) continue;
            int flip_sign = (area > 0.0f) ? 1 : 0;
            float inv_area = 1.0f / area;

            int min_x = (int)floorf(fminf(x0, fminf(x1, x2)));
            int max_x = (int)ceilf (fmaxf(x0, fmaxf(x1, x2)));
            int min_y = (int)floorf(fminf(y0, fminf(y1, y2)));
            int max_y = (int)ceilf (fmaxf(y0, fmaxf(y1, y2)));
            if (min_x < 0) min_x = 0;
            if (min_y < 0) min_y = 0;
            if (max_x >= width)  max_x = width - 1;
            if (max_y >= height) max_y = height - 1;
            if (min_x > max_x || min_y > max_y) continue;

            drawn_tris++;
            uint32_t vis_id = (m_id << 12) | t;

            for (int py = min_y; py <= max_y; py++) {
                float fy = (float)py + 0.5f;
                size_t row_off = (size_t)py * (size_t)width;
                for (int px = min_x; px <= max_x; px++) {
                    float fx = (float)px + 0.5f;
                    float w0 = edge_fn(x1, y1, x2, y2, fx, fy);
                    float w1 = edge_fn(x2, y2, x0, y0, fx, fy);
                    float w2 = edge_fn(x0, y0, x1, y1, fx, fy);
                    if ((!flip_sign && w0 <= 0.0f && w1 <= 0.0f && w2 <= 0.0f) || (flip_sign && w0 >= 0.0f && w1 >= 0.0f && w2 >= 0.0f)) {
                        float b0 = w0 * inv_area;
                        float b1 = w1 * inv_area;
                        float b2 = 1.0f - b0 - b1;
                        float inv_z = b0*iz0 + b1*iz1 + b2*iz2;
                        float z = 1.0f / inv_z;
                        size_t p_idx = row_off + (size_t)px;
                        if (z < depth_buf[p_idx]) {
                            depth_buf[p_idx] = z;
                            vis_buf[p_idx]   = vis_id;
                            bary_u[p_idx]    = (uint16_t)(clampf(b0, 0.0f, 1.0f) * 65535.0f);
                            bary_v[p_idx]    = (uint16_t)(clampf(b1, 0.0f, 1.0f) * 65535.0f);
                        }
                    }
                }
            }
        }
    }

    double t2 = now_ms();

    // Phase 3: Strict 1x Overdraw Deferred Visibility PBR Resolve (Tile-parallel OpenMP)
    Vec3 L1_dir = v3_norm(v3( 0.65f, 0.85f,  0.55f));
    Vec3 L1_col = v3(2.80f, 2.45f, 2.05f); // Warm key light
    Vec3 L2_dir = v3_norm(v3(-0.75f, 0.40f, -0.55f));
    Vec3 L2_col = v3(0.45f, 1.45f, 2.20f); // Cyan rim light
    Vec3 L3_dir = v3_norm(v3( 0.15f,-0.35f,  0.90f));
    Vec3 L3_col = v3(0.55f, 0.35f, 0.90f); // Subtle violet bounce

    uint64_t vis_shaded = 0;

    #pragma omp parallel for reduction(+:vis_shaded) schedule(dynamic, 16)
    for (int py = 0; py < height; py++) {
        float ndc_y = 1.0f - 2.0f * ((float)py + 0.5f) / (float)height;
        size_t row_off = (size_t)py * (size_t)width;

        for (int px = 0; px < width; px++) {
            size_t p_idx = row_off + (size_t)px;
            uint32_t vid = vis_buf[p_idx];
            float ndc_x = 2.0f * ((float)px + 0.5f) / (float)width - 1.0f;

            // Camera ray direction
            Vec3 ray_dir = v3_norm(v3_add(
                fwd,
                v3_add(v3_mul(right, ndc_x * aspect / f_scale), v3_mul(up, ndc_y / f_scale))
            ));

            Vec3 hdr;
            if (vid == 0xFFFFFFFFu) {
                // Analytical obsidian studio backdrop + reflective cyber-grid floor
                Vec3 sky_horizon = v3(0.018f, 0.028f, 0.055f);
                if (ray_dir.y < -0.001f) {
                    float t_floor = (0.0f - cam_pos.y) / ray_dir.y;
                    Vec3 fp = v3_add(cam_pos, v3_mul(ray_dir, t_floor));
                    float r2 = fp.x*fp.x + fp.z*fp.z;
                    float fade = expf(-r2 * 0.018f);
                    float gx = fabsf(fp.x - floorf(fp.x + 0.5f));
                    float gz = fabsf(fp.z - floorf(fp.z + 0.5f));
                    float grid = (gx < 0.022f || gz < 0.022f) ? 1.0f : 0.0f;
                    float shadow = 1.0f - 0.60f * expf(-r2 * 0.28f);
                    float core_glow = expf(-r2 * 0.42f) * 0.48f;
                    Vec3 floor_col = v3(
                        (0.022f + 0.04f * grid) * shadow,
                        (0.032f + 0.16f * grid + core_glow) * shadow,
                        (0.055f + 0.26f * grid + core_glow * 1.45f) * shadow
                    );
                    hdr = v3(
                        floor_col.x * fade + sky_horizon.x * (1.0f - fade),
                        floor_col.y * fade + sky_horizon.y * (1.0f - fade),
                        floor_col.z * fade + sky_horizon.z * (1.0f - fade)
                    );
                } else {
                    float grad = clampf(ray_dir.y * 1.6f, 0.0f, 1.0f);
                    hdr = v3(
                        sky_horizon.x * (1.0f - 0.55f*grad),
                        sky_horizon.y * (1.0f - 0.45f*grad),
                        sky_horizon.z * (1.0f - 0.25f*grad)
                    );
                }
            } else {
                vis_shaded++;
                uint32_t m_id = vid >> 12;
                uint32_t t_id = vid & 0xFFFu;
                const AethMeshletDesc* md = &meshlets[m_id];
                const uint32_t* t_idx = idx + (md->tri_offset + t_id) * 3;
                uint32_t v0 = md->vert_offset + t_idx[0];
                uint32_t v1 = md->vert_offset + t_idx[1];
                uint32_t v2 = md->vert_offset + t_idx[2];

                float b0 = (float)bary_u[p_idx] * (1.0f / 65535.0f);
                float b1 = (float)bary_v[p_idx] * (1.0f / 65535.0f);
                float b2 = 1.0f - b0 - b1;

                Vec3 P = v3(
                    vx[v0]*b0 + vx[v1]*b1 + vx[v2]*b2,
                    vy[v0]*b0 + vy[v1]*b1 + vy[v2]*b2,
                    vz[v0]*b0 + vz[v1]*b1 + vz[v2]*b2
                );
                Vec3 N = v3_norm(v3(
                    nx[v0]*b0 + nx[v1]*b1 + nx[v2]*b2,
                    ny[v0]*b0 + ny[v1]*b1 + ny[v2]*b2,
                    nz[v0]*b0 + nz[v1]*b1 + nz[v2]*b2
                ));
                Vec3 V = v3_norm(v3_sub(cam_pos, P));
                const AethMaterial* mat = &mats[md->material_id];
                Vec3 albedo = v3(mat->albedo_r, mat->albedo_g, mat->albedo_b);
                Vec3 f0 = v3(
                    0.04f*(1.0f-mat->metallic) + albedo.x*mat->metallic,
                    0.04f*(1.0f-mat->metallic) + albedo.y*mat->metallic,
                    0.04f*(1.0f-mat->metallic) + albedo.z*mat->metallic
                );
                float shininess = fmaxf(8.0f, 180.0f * (1.0f - mat->roughness) * (1.0f - mat->roughness));

                // 3-point PBR-inspired lighting + Schlick Fresnel + Core point light
                Vec3 lights[3] = { L1_dir, L2_dir, L3_dir };
                Vec3 lcols[3]  = { L1_col, L2_col, L3_col };
                Vec3 acc = v3(mat->emissive_r, mat->emissive_g, mat->emissive_b);

                // Ambient hemisphere IBL
                float hemi = 0.5f + 0.5f * N.y;
                Vec3 amb = v3(0.06f + 0.08f*hemi, 0.08f + 0.11f*hemi, 0.14f + 0.16f*hemi);
                acc = v3_add(acc, v3(albedo.x*amb.x, albedo.y*amb.y, albedo.z*amb.z));

                for (int li = 0; li < 3; li++) {
                    Vec3 L = lights[li];
                    float ndl = fmaxf(v3_dot(N, L), 0.0f);
                    if (ndl <= 0.0f) continue;
                    Vec3 H = v3_norm(v3_add(L, V));
                    float ndh = fmaxf(v3_dot(N, H), 0.0f);
                    float spec = powf(ndh, shininess) * (0.25f + 1.25f * mat->metallic);
                    float kd = (1.0f - mat->metallic) * 0.85f;
                    acc.x += (albedo.x * kd + f0.x * spec) * lcols[li].x * ndl;
                    acc.y += (albedo.y * kd + f0.y * spec) * lcols[li].y * ndl;
                    acc.z += (albedo.z * kd + f0.z * spec) * lcols[li].z * ndl;
                }

                // Point light from glowing cyan core at (0, 1.35, 0)
                if (md->material_id != 1) {
                    Vec3 to_core = v3_sub(v3(0.0f, 1.35f, 0.0f), P);
                    float d2 = fmaxf(v3_dot(to_core, to_core), 0.25f);
                    Vec3 Lc = v3_mul(to_core, 1.0f / sqrtf(d2));
                    float ndl = fmaxf(v3_dot(N, Lc), 0.0f);
                    float att = 1.6f / (1.0f + 0.45f * d2);
                    acc.x += albedo.x * 0.12f * ndl * att;
                    acc.y += albedo.y * 0.95f * ndl * att;
                    acc.z += albedo.z * 1.40f * ndl * att;
                }

                // Schlick Fresnel rim
                float ndv = fmaxf(v3_dot(N, V), 0.0f);
                float fres = powf(1.0f - ndv, 4.0f);
                acc.x += f0.x * fres * 0.65f;
                acc.y += (f0.y * 0.8f + 0.25f) * fres * 0.65f;
                acc.z += (f0.z * 0.8f + 0.45f) * fres * 0.65f;

                hdr = acc;
            }

            // Subtle cinematic vignette + ACES Filmic + sRGB gamma
            float vig = 1.0f - 0.22f * (ndc_x*ndc_x*0.5f + ndc_y*ndc_y*0.5f);
            hdr = v3_mul(hdr, vig);
            Vec3 ldr = aces_tonemap(hdr);

            size_t o = p_idx * 4;
            out_rgba[o + 0] = (uint8_t)(powf(ldr.x, 1.0f / 2.2f) * 255.0f + 0.5f);
            out_rgba[o + 1] = (uint8_t)(powf(ldr.y, 1.0f / 2.2f) * 255.0f + 0.5f);
            out_rgba[o + 2] = (uint8_t)(powf(ldr.z, 1.0f / 2.2f) * 255.0f + 0.5f);
            out_rgba[o + 3] = 255;
        }
    }

    double t3 = now_ms();

    if (out_stats) {
        out_stats->total_meshlets    = hdr->meshlet_count;
        out_stats->culled_meshlets   = culled_count;
        out_stats->total_triangles   = hdr->total_triangles;
        out_stats->drawn_triangles   = drawn_tris;
        out_stats->vis_pixels_shaded = vis_shaded;
        out_stats->cull_and_bin_ms   = t1 - t0;
        out_stats->raster_vis_ms     = t2 - t1;
        out_stats->deferred_pbr_ms   = t3 - t2;
        out_stats->total_frame_ms    = t3 - t0;
    }

    free(visible_meshlets);
    free(depth_buf);
    free(vis_buf);
    free(bary_u);
    free(bary_v);
    return 0;
}

#ifdef AETHER_BUILD_CLI
static void write_ppm(const char* path, const uint8_t* rgba, int w, int h) {
    FILE* f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; i++) {
        fputc(rgba[i*4 + 0], f);
        fputc(rgba[i*4 + 1], f);
        fputc(rgba[i*4 + 2], f);
    }
    fclose(f);
}

int main(int argc, char** argv) {
    const char* aeth_path = (argc > 1) ? argv[1] : "monolith_scene.aeth";
    const char* ppm_path  = (argc > 2) ? argv[2] : "render_preview.ppm";
    int W = 1280, H = 720;

    if (aether_generate_demo_scene(aeth_path) != 0) {
        fprintf(stderr, "Failed to generate %s\n", aeth_path);
        return 1;
    }

    FILE* f = fopen(aeth_path, "rb");
    fseek(f, 0, SEEK_END);
    size_t sz = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t* buf = (uint8_t*)malloc(sz);
    size_t rd = fread(buf, 1, sz, f);
    fclose(f);
    (void)rd;

    uint8_t* rgba = (uint8_t*)malloc((size_t)W * (size_t)H * 4);
    AetherFrameStats stats;

    // Warmup + 5-frame benchmark
    double best_ms = 1e9, sum_ms = 0.0;
    for (int i = 0; i < 6; i++) {
        aether_render_aeth_to_rgba(buf, sz, W, H, 0.55f, rgba, &stats);
        if (i > 0) {
            if (stats.total_frame_ms < best_ms) best_ms = stats.total_frame_ms;
            sum_ms += stats.total_frame_ms;
        }
    }
    write_ppm(ppm_path, rgba, W, H);

    double cull_pct = 100.0 * (double)stats.culled_meshlets / (double)stats.total_meshlets;
    double avg_ms = sum_ms / 5.0;
    printf("=== Aether-17 Native Engine Benchmark (%dx%d) ===\n", W, H);
    printf("Scene File     : %s (%.1f KB)\n", aeth_path, (double)sz / 1024.0);
    printf("Meshlets       : %u total | %u culled (%.1f%% rejected before vertex transform!)\n",
           stats.total_meshlets, stats.culled_meshlets, cull_pct);
    printf("Triangles      : %u total | %u rasterized to Visibility Buffer\n",
           stats.total_triangles, stats.drawn_triangles);
    printf("Vis-Buffer 1x  : %llu visible pixels shaded strictly ONCE (0%% fragment overdraw)\n",
           (unsigned long long)stats.vis_pixels_shaded);
    printf("Timings (last) : Cull=%.2f ms | VisRaster=%.2f ms | DeferredPBR=%.2f ms\n",
           stats.cull_and_bin_ms, stats.raster_vis_ms, stats.deferred_pbr_ms);
    printf("Frame Time     : Best=%.2f ms (%.1f FPS) | Avg=%.2f ms (%.1f FPS)\n",
           best_ms, 1000.0 / best_ms, avg_ms, 1000.0 / avg_ms);

    free(rgba);
    free(buf);
    return 0;
}
#endif
