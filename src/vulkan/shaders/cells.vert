#version 450

// One instance is a rectangle in target pixels with a premultiplied colour,
// drawn as a four-vertex strip.
layout(location = 0) in vec4 rect;    // x, y, width, height
layout(location = 1) in vec4 colour;

layout(push_constant) uniform Push {
  vec2 target;  // the target's size in pixels
} push;

layout(location = 0) out vec4 v_colour;

void main() {
  vec2 corner = vec2(float(gl_VertexIndex & 1), float((gl_VertexIndex >> 1) & 1));
  vec2 p = rect.xy + corner * rect.zw;
  gl_Position = vec4(p / push.target * 2.0 - 1.0, 0.0, 1.0);
  v_colour = colour;
}
