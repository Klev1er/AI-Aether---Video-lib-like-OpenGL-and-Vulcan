#version 460
// GTX Fallback (No VK_EXT_mesh_shader) -> Compute Culler + DrawIndexedIndirectCount
layout(local_size_x = 32, local_size_y = 1, local_size_z = 1) in;
struct Cmd { uint count, inst, firstIdx; int baseVert; uint firstInst; };
layout(std430, binding = 0) writeonly buffer OutCmds { Cmd cmds[]; };
layout(std430, binding = 1) buffer Counter { uint drawCount; };
void main() { uint s = atomicAdd(drawCount, 1u); cmds[s] = Cmd(294u, 1u, s*294u, int(s*64u), s); }
