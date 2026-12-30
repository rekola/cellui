#version 450

// The mean of each `factor` x `factor` block of an image, for a blur done on a coarser grid. The last block of a
// row or a column may be partial.

layout(set = 0, binding = 0) uniform sampler2D source;

layout(push_constant) uniform Push {
  int factor;
} push;

layout(location = 0) out vec4 out_colour;

void main() {
  ivec2 first = ivec2(gl_FragCoord.xy) * push.factor;
  ivec2 end = min(first + push.factor, textureSize(source, 0));
  vec3 sum = vec3(0.0);
  for (int y = first.y; y < end.y; y++)
    for (int x = first.x; x < end.x; x++) sum += texelFetch(source, ivec2(x, y), 0).rgb;
  out_colour = vec4(sum / float((end.x - first.x) * (end.y - first.y)), 1.0);
}
