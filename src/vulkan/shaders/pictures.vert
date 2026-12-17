#version 450

// One instance is a piece of a picture: a rectangle on the target and the
// matching rectangle of the picture's texture, in texels.
layout(location = 0) in vec4 rect;
layout(location = 1) in vec4 source;
layout(location = 2) in vec4 params;  // x: 0 for 8-bit sRGB, 1 for linear Rec.2020 floats; y: the floats' scale

layout(push_constant) uniform Push {
  vec2 target;
  vec2 unused;
  vec4 to2020_0;  // Rec.709 linear to Rec.2020 linear, by column
  vec4 to2020_1;
  vec4 to2020_2;
} push;

layout(location = 0) out vec2 v_texel;
layout(location = 1) out vec4 v_params;

void main() {
  vec2 corner = vec2(float(gl_VertexIndex & 1), float((gl_VertexIndex >> 1) & 1));
  gl_Position = vec4((rect.xy + corner * rect.zw) / push.target * 2.0 - 1.0, 0.0, 1.0);
  v_texel = source.xy + corner * source.zw;
  v_params = params;
}
