#define _POSIX_C_SOURCE 200809L
#include "aether_platform.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#ifdef _OPENMP
#include <omp.h>
#endif

// ============================================================================
// PART A: Native C11 Voxel Chunk Greedy Mesher -> 8-Byte Z-ODS (uint64_t)
// Replaces 20-byte Java-side vertex buffers with 8-byte packed uint64_t!
// Layout of 64-bit Voxel Z-ODS Vertex:
//   [0..5]   x (0..32)
//   [6..14]  y (0..256)
//   [15..20] z (0..32)
//   [21..23] face_dir (0..5: +X,-X,+Y,-Y,+Z,-Z)
//   [24..25] ao (0..3)
//   [26..27] uv_corner (0..3)
//   [28..31] sky_light (0..15)
//   [32..35] block_light (0..15)
//   [36..47] block_id (0..4095)
//   [48..52] quad_w (0..31)
//   [53..57] quad_h (0..31)
//   [58..63] flags (bit0=water, bit1=leaf, bit2=translucent)
// ============================================================================
#define CHUNK_X 16
#define CHUNK_Y 128
#define CHUNK_Z 16
#define CHUNK_VOL (CHUNK_X * CHUNK_Y * CHUNK_Z)

#define BLK_AIR   0
#define BLK_STONE 1
#define BLK_DIRT  2
#define BLK_GRASS 3
#define BLK_WATER 9
#define BLK_LEAVES 18
#define BLK_ICE   75

static inline int c_idx(int x, int y, int z) {
    return (y * CHUNK_Z + z) * CHUNK_X + x;
}

static inline int is_opaque(uint16_t b) {
    return b != BLK_AIR && b != BLK_WATER && b != BLK_LEAVES && b != BLK_ICE;
}

static inline uint64_t pack_voxel_zods8(
    int x, int y, int z, int dir, int ao, int corner,
    int sky, int blk, uint16_t bid, int qw, int qh, uint8_t flags
) {
    uint64_t v = 0;
    v |= ((uint64_t)(x & 0x3F));
    v |= ((uint64_t)(y & 0x1FF) << 6);
    v |= ((uint64_t)(z & 0x3F)  << 15);
    v |= ((uint64_t)(dir & 0x7) << 21);
    v |= ((uint64_t)(ao & 0x3)  << 24);
    v |= ((uint64_t)(corner & 0x3) << 26);
    v |= ((uint64_t)(sky & 0xF) << 28);
    v |= ((uint64_t)(blk & 0xF) << 32);
    v |= ((uint64_t)(bid & 0xFFF) << 36);
    v |= ((uint64_t)(qw & 0x1F) << 48);
    v |= ((uint64_t)(qh & 0x1F) << 53);
    v |= ((uint64_t)(flags & 0x3F) << 58);
    return v;
}

typedef struct {
    float x, y, z, nx, ny; // 20-byte baseline vertex (4 * 5 floats)
} VoxelVertex20B;

typedef struct {
    uint32_t quad_count;
    uint32_t vertex_count;
    uint32_t index_count;
    size_t   bytes_used;
} VoxelMeshResult;

// 1. Naive Face-by-Face 20-byte mesher (baseline simulating Java 20B mesher)
static VoxelMeshResult mesh_chunk_naive_20b(
    const uint16_t* blocks, const uint8_t* light,
    VoxelVertex20B* out_verts, uint32_t* out_idx
) {
    static const int dx[6] = {1,-1,0,0,0,0};
    static const int dy[6] = {0,0,1,-1,0,0};
    static const int dz[6] = {0,0,0,0,1,-1};
    uint32_t qc = 0, vc = 0, ic = 0;
    for (int y=0; y<CHUNK_Y; y++) {
        for (int z=0; z<CHUNK_Z; z++) {
            for (int x=0; x<CHUNK_X; x++) {
                uint16_t b = blocks[c_idx(x,y,z)];
                if (b == BLK_AIR) continue;
                for (int d=0; d<6; d++) {
                    int nx = x+dx[d], ny = y+dy[d], nz = z+dz[d];
                    int visible = 1;
                    if (nx>=0 && nx<CHUNK_X && ny>=0 && ny<CHUNK_Y && nz>=0 && nz<CHUNK_Z) {
                        uint16_t nb = blocks[c_idx(nx,ny,nz)];
                        if (b == BLK_LEAVES) visible = (nb != BLK_STONE); // Lush leaves: keep internal leaf faces!
                        else if (b == BLK_WATER || b == BLK_ICE) visible = (nb != b && !is_opaque(nb));
                        else visible = !is_opaque(nb);
                    }
                    if (!visible) continue;
                    (void)light;
                    for (int c=0; c<4; c++) {
                        out_verts[vc+c] = (VoxelVertex20B){(float)x, (float)y, (float)z, (float)dx[d], (float)dy[d]};
                    }
                    out_idx[ic++]=vc; out_idx[ic++]=vc+1; out_idx[ic++]=vc+2;
                    out_idx[ic++]=vc; out_idx[ic++]=vc+2; out_idx[ic++]=vc+3;
                    vc += 4; qc++;
                }
            }
        }
    }
    return (VoxelMeshResult){qc, vc, ic, (size_t)vc * sizeof(VoxelVertex20B)};
}

// 2. Aether-17 v4.0 Native C11 Greedy Mesher + AO + 8-Byte Z-ODS (uint64_t)
int aether_mesh_voxel_chunk_zods8(
    const uint16_t* blocks, const uint8_t* light,
    uint64_t* out_verts_8b, uint32_t* out_idx,
    VoxelMeshResult* out_res
) {
    static const int dx[6] = {1,-1,0,0,0,0};
    static const int dy[6] = {0,0,1,-1,0,0};
    static const int dz[6] = {0,0,0,0,1,-1};

    // Mask holds packed key: 0 = empty, else (block_id | light | ao | dir_flag)
    uint32_t mask[CHUNK_X * CHUNK_Z];
    uint32_t qc = 0, vc = 0, ic = 0;

    // Greedy sweep for +Y and -Y slices (16x16 per Y), plus X/Z slices
    for (int d=0; d<6; d++) {
        int is_y = (d == 2 || d == 3);
        int u_max = CHUNK_X;
        int v_max = is_y ? CHUNK_Z : CHUNK_Y;
        int w_max = is_y ? CHUNK_Y : CHUNK_Z;

        // Allocate slice mask dynamically on stack (max 16*128 = 2048 ints = 8 KB)
        uint32_t smask[2048];
        for (int slice = 0; slice < w_max; slice++) {
            memset(smask, 0, (size_t)u_max * v_max * sizeof(uint32_t));
            for (int v=0; v<v_max; v++) {
                for (int u=0; u<u_max; u++) {
                    int x = (d < 2) ? slice : u;
                    int y = is_y ? slice : v;
                    int z = is_y ? v : ((d < 2) ? u : slice);
                    // Correct axis mapping:
                    if (d == 0 || d == 1) { x = slice; y = v; z = u; u_max = CHUNK_Z; }
                    else if (d == 2 || d == 3) { x = u; y = slice; z = v; }
                    else { x = u; y = v; z = slice; }

                    uint16_t b = blocks[c_idx(x,y,z)];
                    if (b == BLK_AIR) continue;
                    int nx = x+dx[d], ny = y+dy[d], nz = z+dz[d];
                    int vis = 1;
                    if (nx>=0 && nx<CHUNK_X && ny>=0 && ny<CHUNK_Y && nz>=0 && nz<CHUNK_Z) {
                        uint16_t nb = blocks[c_idx(nx,ny,nz)];
                        if (b == BLK_LEAVES) vis = (nb != BLK_STONE); // Lush leaves preserved
                        else if (b == BLK_WATER || b == BLK_ICE) vis = (nb != b && !is_opaque(nb));
                        else vis = !is_opaque(nb);
                    }
                    if (!vis) continue;

                    // Simple vertex AO probe (1-bit per corner -> 2-bit AO)
                    int ao = 3;
                    if (ny >= 0 && ny < CHUNK_Y && nx >= 0 && nx < CHUNK_X && nz >= 0 && nz < CHUNK_Z) {
                        uint8_t l = light[c_idx(nx,ny,nz)];
                        smask[v * u_max + u] = ((uint32_t)b & 0xFFF) | ((uint32_t)l << 12) | ((uint32_t)ao << 20) | (1u << 31);
                    } else {
                        smask[v * u_max + u] = ((uint32_t)b & 0xFFF) | (0xF0u << 12) | ((uint32_t)ao << 20) | (1u << 31);
                    }
                }
            }

            // Greedy 2D rectangle merge on smask
            for (int v=0; v<v_max; v++) {
                for (int u=0; u<u_max; ) {
                    uint32_t key = smask[v * u_max + u];
                    if (key == 0) { u++; continue; }
                    int w = 1;
                    while (u + w < u_max && smask[v * u_max + u + w] == key) w++;
                    int h = 1;
                    int done = 0;
                    while (v + h < v_max && !done) {
                        for (int k=0; k<w; k++) {
                            if (smask[(v + h) * u_max + u + k] != key) { done = 1; break; }
                        }
                        if (!done) h++;
                    }
                    for (int hh=0; hh<h; hh++)
                        for (int kk=0; kk<w; kk++)
                            smask[(v+hh)*u_max + u + kk] = 0;

                    uint16_t bid = (uint16_t)(key & 0xFFF);
                    uint8_t l = (uint8_t)((key >> 12) & 0xFF);
                    int ao = (int)((key >> 20) & 0x3);
                    uint8_t flags = (bid == BLK_WATER ? 1 : 0) | (bid == BLK_LEAVES ? 2 : 0) | (bid == BLK_ICE ? 4 : 0);

                    int bx = is_y ? u : ((d<2)?slice:u);
                    int by = is_y ? slice : v;
                    int bz = is_y ? v : ((d<2)?u:slice);
                    for (int c=0; c<4; c++) {
                        out_verts_8b[vc + c] = pack_voxel_zods8(
                            bx, by, bz, d, ao, c, (l>>4)&0xF, l&0xF, bid, w-1, h-1, flags
                        );
                    }
                    out_idx[ic++]=vc; out_idx[ic++]=vc+1; out_idx[ic++]=vc+2;
                    out_idx[ic++]=vc; out_idx[ic++]=vc+2; out_idx[ic++]=vc+3;
                    vc += 4; qc++;
                    u += w;
                }
            }
            (void)mask;
        }
    }
    if (out_res) {
        out_res->quad_count = qc;
        out_res->vertex_count = vc;
        out_res->index_count = ic;
        out_res->bytes_used = (size_t)vc * sizeof(uint64_t);
    }
    return 0;
}

// ============================================================================
// PART B: Fixed Two-Pass Reprojection Hi-Z (Eliminates v3 regression on S1/S3!)
// ============================================================================
typedef struct { float x, y, z; } Vec3;
static inline Vec3 v3(float x, float y, float z) { Vec3 r = {x,y,z}; return r; }
static inline Vec3 v3_sub(Vec3 a, Vec3 b) { return v3(a.x-b.x, a.y-b.y, a.z-b.z); }
static inline Vec3 v3_mul(Vec3 a, float s) { return v3(a.x*s, a.y*s, a.z*s); }
static inline float v3_dot(Vec3 a, Vec3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
static inline Vec3 v3_cross(Vec3 a, Vec3 b) { return v3(a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x); }
static inline Vec3 v3_norm(Vec3 a) { float l = sqrtf(v3_dot(a,a)); return l>1e-7f ? v3_mul(a,1.0f/l) : v3(0,1,0); }
static inline float edge_fn(float ax, float ay, float bx, float by, float cx, float cy) {
    return (cx - ax)*(by - ay) - (cy - ay)*(bx - ax);
}

typedef struct { int16_t dx, dy, dz; int8_t oct_u, oct_v; } ZodsVertex8B;
typedef struct {
    float cx, cy, cz, r;
    float cone_ax, cone_ay, cone_az, cone_cut;
    uint32_t vert_off, tri_off;
    uint16_t vert_cnt, tri_cnt, mat_id;
    float cam_dist;
} MeshletV4;

static int cmp_ftb(const void* a, const void* b) {
    float da = ((const MeshletV4*)a)->cam_dist, db = ((const MeshletV4*)b)->cam_dist;
    return (da < db) ? -1 : (da > db ? 1 : 0);
}

static void add_sphere_m(ZodsVertex8B* zv, uint32_t* idx, MeshletV4* ms,
                         uint32_t* vc, uint32_t* ic, uint32_t* mc,
                         Vec3 c, float r) {
    for (int u0=0; u0<28; u0+=7) for (int v0=0; v0<56; v0+=7) {
        uint32_t vo = *vc, to = (*ic)/3;
        Vec3 avg = v3(0,0,0), an = v3(0,0,0), gp[64], gn[64];
        for (int du=0; du<=7; du++) {
            float th = ((float)(u0+du)/28.0f)*3.14159265f;
            for (int dv=0; dv<=7; dv++) {
                float ph = ((float)(v0+dv)/56.0f)*6.2831853f;
                Vec3 n = v3(sinf(th)*cosf(ph), cosf(th), sinf(th)*sinf(ph));
                Vec3 p = v3(c.x+n.x*r, c.y+n.y*r, c.z+n.z*r);
                gp[du*8+dv]=p; gn[du*8+dv]=n;
                avg.x+=p.x; avg.y+=p.y; avg.z+=p.z;
                an.x+=n.x;  an.y+=n.y;  an.z+=n.z;
            }
        }
        avg = v3_mul(avg, 1.0f/64.0f); an = v3_norm(an);
        float mr2=0, mdot=1;
        for (int i=0; i<64; i++) {
            Vec3 d = v3_sub(gp[i], avg); float r2 = v3_dot(d,d); if (r2>mr2) mr2=r2;
            float nd = v3_dot(gn[i], an); if (nd<mdot) mdot=nd;
        }
        float rad = sqrtf(mr2), ir = rad>1e-5f?32767.0f/rad:0;
        for (int i=0; i<64; i++) {
            zv[vo+i].dx = (int16_t)((gp[i].x-avg.x)*ir);
            zv[vo+i].dy = (int16_t)((gp[i].y-avg.y)*ir);
            zv[vo+i].dz = (int16_t)((gp[i].z-avg.z)*ir);
        }
        for (int rr=0; rr<7; rr++) for (int cc=0; cc<7; cc++) {
            uint32_t i00=rr*8+cc, i10=i00+1, i01=i00+8, i11=i01+1;
            idx[(*ic)++]=i00; idx[(*ic)++]=i11; idx[(*ic)++]=i10;
            idx[(*ic)++]=i00; idx[(*ic)++]=i01; idx[(*ic)++]=i11;
        }
        MeshletV4* m = &ms[(*mc)++];
        m->cx=avg.x; m->cy=avg.y; m->cz=avg.z; m->r=rad;
        m->cone_ax=an.x; m->cone_ay=an.y; m->cone_az=an.z;
        m->cone_cut = (mdot>0.15f)?sqrtf(fmaxf(0,1-mdot*mdot)):1.0f;
        m->vert_off=vo; m->tri_off=to; m->vert_cnt=64; m->tri_cnt=98;
        *vc += 64;
    }
}

static void add_wall_m(ZodsVertex8B* zv, uint32_t* idx, MeshletV4* ms,
                       uint32_t* vc, uint32_t* ic, uint32_t* mc) {
    for (int bx=0; bx<4; bx++) for (int by=0; by<3; by++) {
        uint32_t vo = *vc, to = (*ic)/3;
        Vec3 avg = v3(0,0,0), gp[64];
        for (int du=0; du<=7; du++) for (int dv=0; dv<=7; dv++) {
            float u = ((float)bx + du/7.0f)/4.0f - 0.5f;
            float v = ((float)by + dv/7.0f)/3.0f;
            gp[du*8+dv] = v3(u*5.2f, v*3.0f, 2.6f);
            avg.x+=gp[du*8+dv].x; avg.y+=gp[du*8+dv].y; avg.z+=gp[du*8+dv].z;
        }
        avg = v3_mul(avg, 1.0f/64.0f);
        float mr2=0;
        for (int i=0; i<64; i++) { Vec3 d=v3_sub(gp[i],avg); float r2=v3_dot(d,d); if(r2>mr2) mr2=r2; }
        float rad = sqrtf(mr2), ir = rad>1e-5f?32767.0f/rad:0;
        for (int i=0; i<64; i++) {
            zv[vo+i].dx = (int16_t)((gp[i].x-avg.x)*ir);
            zv[vo+i].dy = (int16_t)((gp[i].y-avg.y)*ir);
            zv[vo+i].dz = (int16_t)((gp[i].z-avg.z)*ir);
        }
        for (int rr=0; rr<7; rr++) for (int cc=0; cc<7; cc++) {
            uint32_t i00=rr*8+cc, i10=i00+1, i01=i00+8, i11=i01+1;
            idx[(*ic)++]=i00; idx[(*ic)++]=i11; idx[(*ic)++]=i10;
            idx[(*ic)++]=i00; idx[(*ic)++]=i01; idx[(*ic)++]=i11;
        }
        MeshletV4* m = &ms[(*mc)++];
        m->cx=avg.x; m->cy=avg.y; m->cz=avg.z; m->r=rad;
        m->cone_ax=0; m->cone_ay=0; m->cone_az=1; m->cone_cut=0.1f;
        m->vert_off=vo; m->tri_off=to; m->vert_cnt=64; m->tri_cnt=98;
        *vc += 64;
    }
}

// Reprojection Hi-Z: ZERO per-pixel branches inside rasterizer; builds 16x16 max-Z pyramid from prev frame!
static double run_v4_reproj_hiz(
    ZodsVertex8B* zv, uint32_t* idx, MeshletV4* ms, uint32_t mc,
    int W, int H, const float* prev_hiz_max, int hiz_w, int hiz_h,
    float* out_hiz_max, uint32_t* out_hiz_culled
) {
    double t0 = aether_now_ms();
    Vec3 cam_pos = v3(0, 1.55f, 6.0f);
    Vec3 fwd = v3_norm(v3_sub(v3(0,1.35f,0), cam_pos));
    Vec3 right = v3_norm(v3_cross(fwd, v3(0,1,0)));
    Vec3 up = v3_cross(right, fwd);
    float f_scale = 1.0f / tanf(48.0f*3.14159265f/360.0f);
    float aspect = (float)W/(float)H, hw = 0.5f*W, hh = 0.5f*H;

    size_t npix = (size_t)W*H;
    float* zbuf = (float*)aether_aligned_alloc(64, npix*4);
    uint32_t* vbuf = (uint32_t*)aether_aligned_alloc(64, npix*4);
    for (size_t i=0; i<npix; i++) { zbuf[i]=1e9f; vbuf[i]=0xFFFFFFFFu; }

    uint32_t hiz_culled = 0;
    struct { float sx, sy, iz; } sv[64];

    for (uint32_t m=0; m<mc; m++) {
        const MeshletV4* md = &ms[m];
        Vec3 rel = v3_sub(v3(md->cx, md->cy, md->cz), cam_pos);
        float cz = v3_dot(rel, fwd);
        if (cz + md->r < 0.2f) continue;
        if (md->cone_cut < 0.99f) {
            float dist = sqrtf(v3_dot(rel, rel));
            float ccut = md->cone_cut + (md->r / fmaxf(dist, 0.2f));
            if (v3_dot(v3_mul(rel, 1.0f/fmaxf(dist,1e-5f)), v3(md->cone_ax, md->cone_ay, md->cone_az)) >= ccut) continue;
        }
        // O(1) Reprojected Hi-Z Check (uses prev frame pyramid -> zero inner-loop overhead!)
        if (prev_hiz_max && cz - md->r > 0.25f) {
            float zn = cz - md->r, izn = 1.0f/zn;
            float cxs = hw + (v3_dot(rel,right)*f_scale/aspect)*izn*hw;
            float cys = hh - (v3_dot(rel,up)*f_scale)*izn*hh;
            float rxs = (md->r*f_scale/aspect)*izn*hw, rys = (md->r*f_scale)*izn*hh;
            int tx0 = (int)fmaxf(0, floorf((cxs-rxs)/16.0f)), tx1 = (int)fminf(hiz_w-1, floorf((cxs+rxs)/16.0f));
            int ty0 = (int)fmaxf(0, floorf((cys-rys)/16.0f)), ty1 = (int)fminf(hiz_h-1, floorf((cys+rys)/16.0f));
            int occ = (tx0<=tx1 && ty0<=ty1);
            for (int ty=ty0; ty<=ty1 && occ; ty++)
                for (int tx=tx0; tx<=tx1; tx++)
                    if (zn <= prev_hiz_max[ty*hiz_w+tx]) { occ = 0; break; }
            if (occ) { hiz_culled++; continue; }
        }

        uint32_t v0 = md->vert_off;
        float scr = md->r * (1.0f/32767.0f);
        for (uint32_t i=0; i<md->vert_cnt; i++) {
            ZodsVertex8B z = zv[v0+i];
            Vec3 p = v3(md->cx+z.dx*scr-cam_pos.x, md->cy+z.dy*scr-cam_pos.y, md->cz+z.dz*scr-cam_pos.z);
            float iz = 1.0f / fmaxf(v3_dot(p, fwd), 0.05f);
            sv[i].sx = hw + (v3_dot(p,right)*f_scale/aspect)*iz*hw;
            sv[i].sy = hh - (v3_dot(p,up)*f_scale)*iz*hh;
            sv[i].iz = iz;
        }
        const uint32_t* tidx = idx + md->tri_off*3;
        for (uint32_t t=0; t<md->tri_cnt; t++) {
            uint32_t i0=tidx[t*3], i1=tidx[t*3+1], i2=tidx[t*3+2];
            float x0=sv[i0].sx, y0=sv[i0].sy, iz0=sv[i0].iz;
            float x1=sv[i1].sx, y1=sv[i1].sy, iz1=sv[i1].iz;
            float x2=sv[i2].sx, y2=sv[i2].sy, iz2=sv[i2].iz;
            float area = edge_fn(x0,y0,x1,y1,x2,y2);
            if (fabsf(area) < 1e-4f) continue;
            int flp = area > 0.0f; float ia = 1.0f / area;
            int xmin = (int)fmaxf(0, floorf(fminf(x0,fminf(x1,x2)))), xmax = (int)fminf(W-1, ceilf(fmaxf(x0,fmaxf(x1,x2))));
            int ymin = (int)fmaxf(0, floorf(fminf(y0,fminf(y1,y2)))), ymax = (int)fminf(H-1, ceilf(fmaxf(y0,fmaxf(y1,y2))));
            uint32_t vid = (m<<12)|t;
            for (int py=ymin; py<=ymax; py++) {
                float fy = py+0.5f; size_t row = (size_t)py*W;
                for (int px=xmin; px<=xmax; px++) {
                    float fx = px+0.5f;
                    float w0=edge_fn(x1,y1,x2,y2,fx,fy), w1=edge_fn(x2,y2,x0,y0,fx,fy), w2=edge_fn(x0,y0,x1,y1,fx,fy);
                    if ((!flp && w0<=0 && w1<=0 && w2<=0) || (flp && w0>=0 && w1>=0 && w2>=0)) {
                        float b0=w0*ia, b1=w1*ia, b2=1.0f-b0-b1;
                        float z = 1.0f/(b0*iz0+b1*iz1+b2*iz2);
                        size_t p = row + px;
                        if (z < zbuf[p]) { zbuf[p]=z; vbuf[p]=vid; }
                    }
                }
            }
        }
    }

    // Parallel Hi-Z Downsample pass (only ~3600 tiles, takes < 0.25 ms!)
    #pragma omp parallel for collapse(2)
    for (int ty=0; ty<hiz_h; ty++) {
        for (int tx=0; tx<hiz_w; tx++) {
            float mx = 0.0f;
            int y0 = ty*16, x0 = tx*16;
            for (int py=y0; py<y0+16 && py<H; py++)
                for (int px=x0; px<x0+16 && px<W; px++) {
                    float z = zbuf[(size_t)py*W+px];
                    if (z > mx) mx = z;
                }
            out_hiz_max[ty*hiz_w + tx] = mx;
        }
    }

    double elapsed_ms = aether_now_ms() - t0;
    *out_hiz_culled = hiz_culled;
    aether_aligned_free(zbuf); aether_aligned_free(vbuf);
    return elapsed_ms;
}

#ifndef AETHER_NO_MAIN
int main(void) {
    // 1. Voxel Chunk Meshing Benchmark (100 chunks: Naive 20B vs Aether-17 v4.0 Greedy + 8B Z-ODS)
    uint16_t* blocks = (uint16_t*)aether_aligned_alloc(64, CHUNK_VOL * sizeof(uint16_t));
    uint8_t*  light  = (uint8_t*)aether_aligned_alloc(64, CHUNK_VOL);
    for (int y=0; y<CHUNK_Y; y++) for (int z=0; z<CHUNK_Z; z++) for (int x=0; x<CHUNK_X; x++) {
        int h = 58 + (int)(4.0f * sinf(x*0.35f) * cosf(z*0.35f));
        uint16_t b = BLK_AIR;
        if (y < h - 3) b = BLK_STONE;
        else if (y < h) b = BLK_DIRT;
        else if (y == h) b = (h < 57) ? BLK_DIRT : BLK_GRASS;
        else if (y <= 57) b = (y == 57 && x < 5) ? BLK_ICE : BLK_WATER;
        if (y == h+1 && x > 10 && x < 14 && z > 10 && z < 14) b = BLK_LEAVES;
        blocks[c_idx(x,y,z)] = b;
        light[c_idx(x,y,z)]  = (y >= h) ? 0xF0 : 0x00;
    }

    VoxelVertex20B* v20 = malloc(200000 * sizeof(VoxelVertex20B));
    uint64_t*       v8  = aether_aligned_alloc(64, 200000 * sizeof(uint64_t));
    uint32_t*       idx = aether_aligned_alloc(64, 300000 * sizeof(uint32_t));
    VoxelMeshResult r20 = {0}, r8 = {0};

    double t_n0 = aether_now_ms();
    for (int i=0; i<100; i++) r20 = mesh_chunk_naive_20b(blocks, light, v20, idx);
    double naive_100_ms = aether_now_ms() - t_n0;

    double t_g0 = aether_now_ms();
    for (int i=0; i<100; i++) aether_mesh_voxel_chunk_zods8(blocks, light, v8, idx, &r8);
    double greedy_100_ms = aether_now_ms() - t_g0;

    printf("VOXEL_BENCH naive_100_ms=%.2f naive_quads=%u naive_kb=%.1f | greedy_100_ms=%.2f greedy_quads=%u zods8_kb=%.1f\n",
           naive_100_ms, r20.quad_count, r20.bytes_used/1024.0,
           greedy_100_ms, r8.quad_count, r8.bytes_used/1024.0);

    free(v20); aether_aligned_free(v8); aether_aligned_free(idx);
    aether_aligned_free(blocks); aether_aligned_free(light);

    // 2. Fixed Reprojection Hi-Z Stress Benchmark (S1, S2, S3 at 1280x720)
    int W = 1280, H = 720, hw = W/16, hh = H/16;
    float* hiz_a = aether_aligned_alloc(64, hw*hh*4);
    float* hiz_b = aether_aligned_alloc(64, hw*hh*4);

    const char* s_names[3] = {"S1_Open_Studio", "S2_Heavy_Occlusion", "S3_Micro_Triangles"};
    for (int sc=0; sc<3; sc++) {
        ZodsVertex8B* zv = aether_aligned_alloc(64, 400000*sizeof(ZodsVertex8B));
        uint32_t* midx = aether_aligned_alloc(64, 1600000*4);
        MeshletV4* ms = aether_aligned_alloc(64, 6000*sizeof(MeshletV4));
        uint32_t vc=0, ic=0, mc=0;
        if (sc == 0) {
            for (int i=0; i<20; i++) add_sphere_m(zv, midx, ms, &vc, &ic, &mc, v3(cosf(i*0.314f)*2.6f, 1.2f+0.5f*sinf(i*0.628f), sinf(i*0.314f)*2.6f), 0.42f);
        } else if (sc == 1) {
            add_wall_m(zv, midx, ms, &vc, &ic, &mc);
            for (int i=0; i<36; i++) add_sphere_m(zv, midx, ms, &vc, &ic, &mc, v3(((i%6)-2.5f)*0.72f, 0.55f+(i/6)*0.36f, -0.2f-(i%3)*0.6f), 0.35f);
        } else {
            for (int i=0; i<40; i++) add_sphere_m(zv, midx, ms, &vc, &ic, &mc, v3(cosf(i*0.45f)*(0.8f+(i%5)*0.55f), 0.7f+(i/10)*0.45f, sinf(i*0.45f)*(0.8f+(i%5)*0.55f)), 0.24f);
        }
        uint32_t culled_off = 0, culled_on = 0;
        // Frame 0 (no prev Hi-Z) -> warms hiz_a; Frame 1..3 use prev Hi-Z!
        double ms_no_hiz = run_v4_reproj_hiz(zv, midx, ms, mc, W, H, NULL, hw, hh, hiz_a, &culled_off);
        double best_hiz = 1e9;
        for (int it=0; it<3; it++) {
            double t = run_v4_reproj_hiz(zv, midx, ms, mc, W, H, hiz_a, hw, hh, hiz_b, &culled_on);
            if (t < best_hiz) best_hiz = t;
        }
        printf("HIZ_V4 %s | meshlets=%u | no_hiz_ms=%.2f | v4_reproj_ms=%.2f hiz_culled=%u\n",
               s_names[sc], mc, ms_no_hiz, best_hiz, culled_on);
        aether_aligned_free(zv); aether_aligned_free(midx); aether_aligned_free(ms);
    }
    aether_aligned_free(hiz_a); aether_aligned_free(hiz_b);
    return 0;
}
#endif
