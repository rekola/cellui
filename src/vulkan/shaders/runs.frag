#version 450

layout(set = 0, binding = 0) uniform sampler2D masks;

layout(location = 0) in vec2 v_texel;
layout(location = 1) in vec4 v_colour;
layout(location = 2) in vec4 v_emphasis;
layout(location = 0) out vec4 out_colour;

void main() {
  vec4 m = texelFetch(masks, ivec2(floor(v_texel)), 0);
  // Red covers the run's own text and green its emphasised parts; they do not overlap.
  vec3 rgb = v_colour.rgb * m.r + v_emphasis.rgb * m.g;
  out_colour = vec4(rgb, min(m.r + m.g, 1.0)) * v_colour.a;
}
