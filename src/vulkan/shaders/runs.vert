#version 450

// One instance is a run of text: a rectangle on the target, the matching rectangle of the atlas (in
// texels) and the two colours its two masks are drawn in.
layout(location = 0) in vec4 rect;      // x, y, width, height in target pixels
layout(location = 1) in vec4 atlas;     // x, y, width, height in atlas texels
layout(location = 2) in vec4 colour;    // the run's own colour
layout(location = 3) in vec4 emphasis;  // the emphasised parts' colour

layout(push_constant) uniform Push {
  vec2 target;
} push;

layout(location = 0) out vec2 v_texel;
layout(location = 1) out vec4 v_colour;
layout(location = 2) out vec4 v_emphasis;

void main() {
  vec2 corner = vec2(float(gl_VertexIndex & 1), float((gl_VertexIndex >> 1) & 1));
  gl_Position = vec4((rect.xy + corner * rect.zw) / push.target * 2.0 - 1.0, 0.0, 1.0);
  v_texel = atlas.xy + corner * atlas.zw;
  v_colour = colour;
  v_emphasis = emphasis;
}
