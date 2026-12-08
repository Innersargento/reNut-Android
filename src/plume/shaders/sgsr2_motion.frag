#version 450
// Dynamic rigid-object motion vector fragment pass for SGSR2 (gpu/targets/upscale.cpp).
// Overwrites only .xy (motion) of MotionDepthClipAlphaBuffer for visible moving-object pixels.
layout(set = 0, binding = 0) uniform highp sampler2D InputDepth;

layout(location = 0) in vec4 vCurrClip;
layout(location = 1) in vec4 vPrevClip;

layout(location = 0) out vec4 outMotion;

void main() {
  float sceneZ = texelFetch(InputDepth, ivec2(gl_FragCoord.xy), 0).x;
  // Scene depth is reversed (1 near, 0 far). Discard fragments occluded behind closer geometry.
  if (gl_FragCoord.z < sceneZ - 0.0005) discard;
  vec2 currNDC = vCurrClip.xy / vCurrClip.w;
  vec2 prevNDC = vPrevClip.xy / vPrevClip.w;
  outMotion = vec4(currNDC - prevNDC, 0.0, 0.0);
}
