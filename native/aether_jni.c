#include "aether_core.h"
#include <stdint.h>

// Forward declaration from aether_voxel_lib (compiled from aether_v4_core.c with -DAETHER_NO_MAIN)
typedef struct {
    uint32_t quad_count, vertex_count, index_count;
    size_t   bytes_used;
} VoxelMeshResult;
int aether_mesh_voxel_chunk_zods8(
    const uint16_t* blocks, const uint8_t* light,
    uint64_t* out_verts_8b, uint32_t* out_idx,
    VoxelMeshResult* out_res
);

#if defined(__has_include)
  #if __has_include(<jni.h>)
    #include <jni.h>
    #define AETHER_HAS_JNI 1
  #endif
#endif

#ifdef AETHER_HAS_JNI
JNIEXPORT jint JNICALL Java_com_aether_gfx_AetherNativeBridge_nativeGenerateDemoScene(
    JNIEnv* env, jclass cls, jstring outPath
) {
    (void)cls;
    const char* path = (*env)->GetStringUTFChars(env, outPath, 0);
    int res = aether_generate_demo_scene(path);
    (*env)->ReleaseStringUTFChars(env, outPath, path);
    return (jint)res;
}

JNIEXPORT jdoubleArray JNICALL Java_com_aether_gfx_AetherNativeBridge_nativeRenderDirect(
    JNIEnv* env, jclass cls,
    jobject aethDirectBuf, jint aethSize,
    jint width, jint height, jfloat camAngleRad,
    jobject outRgbaDirectBuf
) {
    (void)cls;
    const uint8_t* aeth_ptr = (const uint8_t*)(*env)->GetDirectBufferAddress(env, aethDirectBuf);
    uint8_t* rgba_ptr       = (uint8_t*)(*env)->GetDirectBufferAddress(env, outRgbaDirectBuf);
    if (!aeth_ptr || !rgba_ptr) return NULL;

    AetherFrameStats st;
    if (aether_render_aeth_to_rgba(aeth_ptr, (size_t)aethSize, width, height, camAngleRad, rgba_ptr, &st) != 0)
        return NULL;

    jdoubleArray arr = (*env)->NewDoubleArray(env, 9);
    jdouble vals[9] = {
        (double)st.total_meshlets, (double)st.culled_meshlets,
        (double)st.total_triangles, (double)st.drawn_triangles,
        (double)st.vis_pixels_shaded,
        st.cull_and_bin_ms, st.raster_vis_ms, st.deferred_pbr_ms, st.total_frame_ms
    };
    (*env)->SetDoubleArrayRegion(env, arr, 0, 9, vals);
    return arr;
}

JNIEXPORT jint JNICALL Java_com_aether_gfx_AetherVoxelBridge_nativeMeshVoxelChunkZods8(
    JNIEnv* env, jclass cls,
    jobject blocksDirect, jobject lightDirect,
    jobject outZods8Direct, jobject outIdxDirect,
    jintArray outStats4
) {
    (void)cls;
    const uint16_t* blocks = (const uint16_t*)(*env)->GetDirectBufferAddress(env, blocksDirect);
    const uint8_t*  light  = (const uint8_t*)(*env)->GetDirectBufferAddress(env, lightDirect);
    uint64_t*       zods8  = (uint64_t*)(*env)->GetDirectBufferAddress(env, outZods8Direct);
    uint32_t*       idx    = (uint32_t*)(*env)->GetDirectBufferAddress(env, outIdxDirect);
    if (!blocks || !light || !zods8 || !idx) return -1;

    VoxelMeshResult res = {0};
    int rc = aether_mesh_voxel_chunk_zods8(blocks, light, zods8, idx, &res);
    if (outStats4) {
        jint st[4] = { (jint)res.quad_count, (jint)res.vertex_count, (jint)res.index_count, (jint)res.bytes_used };
        (*env)->SetIntArrayRegion(env, outStats4, 0, 4, st);
    }
    return (jint)rc;
}
#endif
