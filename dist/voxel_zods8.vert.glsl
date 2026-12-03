#version 460
#extension GL_ARB_gpu_shader_int64 : require
layout(std430, binding = 0) readonly buffer Zods8Vertices { uint64_t packedVerts[]; };
struct ChunkUniform { vec4 worldOffset; };
layout(std430, binding = 1) readonly buffer ChunkTransforms { ChunkUniform chunks[]; };
layout(location = 0) uniform mat4 uViewProj;
layout(location = 0) out vec3 vNormal;
layout(location = 1) out vec2 vUv;
layout(location = 2) flat out uint vBlockId;
layout(location = 3) out float vAo;
const vec3 N[6] = vec3[6](vec3(1,0,0),vec3(-1,0,0),vec3(0,1,0),vec3(0,-1,0),vec3(0,0,1),vec3(0,0,-1));
void main() {
    uint64_t v = packedVerts[gl_VertexID];
    uint x = uint(v & 0x3Ful), y = uint((v>>6)&0x1FFul), z = uint((v>>15)&0x3Ful);
    uint dir = uint((v>>21)&0x7ul), ao = uint((v>>24)&0x3ul), c = uint((v>>26)&0x3ul);
    vBlockId = uint((v>>36)&0xFFFul);
    uint qw = uint((v>>48)&0x1Ful)+1u, qh = uint((v>>53)&0x1Ful)+1u;
    vec3 lp = vec3(x,y,z); vec2 uv = vec2(float(c&1u)*float(qw), float((c>>1u)&1u)*float(qh));
    if (dir==2u||dir==3u) lp.xz+=uv; else if (dir<=1u) lp.zy+=uv; else lp.xy+=uv;
    gl_Position = uViewProj * vec4(chunks[gl_DrawID].worldOffset.xyz + lp, 1.0);
    vNormal = N[dir]; vUv = uv; vAo = 0.45 + 0.55*(float(ao)/3.0);
}
