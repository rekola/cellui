#version 450

// One instance is a piece of an area's outline drawn in a colour: the region it
// covers, the area's outline (a rounded rectangle), and what to draw of it.
layout(location = 0) in vec4 region;
layout(location = 1) in vec4 outline;
layout(location = 2) in vec4 params;  // x: corner radius, y: kind, z: width in pixels
layout(location = 3) in vec4 colour;  // linear Rec.2020 and alpha

layout(push_constant) uniform Push {
  vec2 target;
} push;

layout(location = 0) out vec2 v_pos;
layout(location = 1) flat out vec4 v_outline;
layout(location = 2) flat out vec4 v_params;
layout(location = 3) flat out vec4 v_colour;

void main() {
  vec2 corner = vec2(float(gl_VertexIndex & 1), float((gl_VertexIndex >> 1) & 1));
  vec2 p = region.xy + corner * region.zw;
  gl_Position = vec4(p / push.target * 2.0 - 1.0, 0.0, 1.0);
  v_pos = p;
  v_outline = outline;
  v_params = params;
  v_colour = colour;
}
