#version 450

// The two blurs of the excess, times their gains, added to the scene. The halo lies on a grid `factor` times
// coarser and is enlarged bilinearly, reading only inside `halo_bounds`: beyond it is another frame's.

layout(set = 0, binding = 0) uniform sampler2D core;
layout(set = 0, binding = 1) uniform sampler2D halo;

layout(push_constant) uniform Push {
  vec2 target;
  vec2 gains;  // core, halo
  vec4 halo_bounds;  // left, top, right, bottom, in the halo's texels
  float factor;
} push;

layout(location = 0) out vec4 out_colour;

void main() {
  vec2 uv = gl_FragCoord.xy / push.target;
  out_colour = vec4(push.gains.x * texture(core, uv).rgb + push.gains.y * texture(halo, clamp(gl_FragCoord.xy / push.factor, push.halo_bounds.xy, push.halo_bounds.zw) / vec2(textureSize(halo, 0))).rgb, 0.0);
}
