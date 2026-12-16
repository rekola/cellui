#version 450

// The light past white of each pixel, as its own hue times how far the strongest channel is over
// white, in units of the glow range: what the glow is made from.

layout(set = 0, binding = 0) uniform sampler2D scene;

layout(push_constant) uniform Push {
  vec2 target;
} push;

layout(location = 0) out vec4 out_colour;

const float kGlowRange = 4.0;

void main() {
  vec3 c = max(texture(scene, gl_FragCoord.xy / push.target).rgb, 0.0);
  float peak = max(c.r, max(c.g, c.b));
  vec3 excess = peak > 1.0 ? c / peak * ((peak - 1.0) / kGlowRange) : vec3(0.0);
  out_colour = vec4(excess, 1.0);
}
