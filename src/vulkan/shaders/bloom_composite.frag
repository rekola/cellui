#version 450

// The two blurs of the excess, times their gains, added to the scene.

layout(set = 0, binding = 0) uniform sampler2D core;
layout(set = 0, binding = 1) uniform sampler2D halo;

layout(push_constant) uniform Push {
  vec2 target;
  vec2 gains;  // core, halo
} push;

layout(location = 0) out vec4 out_colour;

void main() {
  vec2 uv = gl_FragCoord.xy / push.target;
  out_colour = vec4(push.gains.x * texture(core, uv).rgb + push.gains.y * texture(halo, uv).rgb, 0.0);
}
