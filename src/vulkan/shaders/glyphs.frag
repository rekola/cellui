#version 450

layout(set = 0, binding = 0) uniform sampler2D coverage;

layout(location = 0) in vec2 v_texel;
layout(location = 1) in vec4 v_colour;
layout(location = 0) out vec4 out_colour;

void main() {
  // One texel to a pixel: the glyph is drawn at the size it was made.
  float c = texelFetch(coverage, ivec2(floor(v_texel)), 0).r;
  out_colour = vec4(v_colour.rgb * c, c) * v_colour.a;
}
