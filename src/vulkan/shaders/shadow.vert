#version 450

// One instance is the shadow of one rectangle: the region it is drawn over,
// the rectangle that casts it (already moved by the light's offset), the
// outline of the area itself (the shadow is only outside it), and how it is
// blurred and how dark it is.
layout(location = 0) in vec4 region;
layout(location = 1) in vec4 caster;
layout(location = 2) in vec4 outline;
layout(location = 3) in vec4 params;  // x: sigma in pixels, y: alpha, z: the outline's corner radius

layout(push_constant) uniform Push {
  vec2 target;
} push;

layout(location = 0) out vec2 v_pos;
layout(location = 1) flat out vec4 v_caster;
layout(location = 2) flat out vec4 v_outline;
layout(location = 3) flat out vec4 v_params;

void main() {
  vec2 corner = vec2(float(gl_VertexIndex & 1), float((gl_VertexIndex >> 1) & 1));
  vec2 p = region.xy + corner * region.zw;
  gl_Position = vec4(p / push.target * 2.0 - 1.0, 0.0, 1.0);
  v_pos = p;
  v_caster = caster;
  v_outline = outline;
  v_params = params;
}
