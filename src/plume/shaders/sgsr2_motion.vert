#version 450
// Dynamic rigid-object motion vector pass for SGSR2 (gpu/targets/upscale.cpp).
// Re-projects only moving objects using their current and previous World*ViewProj matrices.
layout(location = 0) in vec4 inPos;

layout(constant_id = 0) const uint kSwizzleYXW = 0u;

layout(push_constant) uniform MotionPush {
  vec4 currWVP[4];  // rows of curr_world * curr_view_proj
  vec4 prevWVP[4];  // rows of prev_world * prev_view_proj
} pc;

layout(location = 0) out vec4 vCurrClip;
layout(location = 1) out vec4 vPrevClip;

vec4 MulRowMajor(vec4 p, vec4 m[4]) {
  return m[0] * p.x + m[1] * p.y + m[2] * p.z + m[3] * p.w;
}

void main() {
  vec3 pos = (kSwizzleYXW != 0u) ? inPos.yxw : inPos.xyz;
  vec4 localPos = vec4(pos, 1.0);
  vec4 curr = MulRowMajor(localPos, pc.currWVP);
  vec4 prev = MulRowMajor(localPos, pc.prevWVP);
  vCurrClip = curr;
  vPrevClip = prev;
  // Vulkan clip space: y down, reversed-Z (1 near, 0 far) matching the scene depth buffer.
  gl_Position = vec4(curr.x, -curr.y, curr.w - curr.z, curr.w);
}
