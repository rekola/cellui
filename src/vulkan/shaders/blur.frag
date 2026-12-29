#version 450

layout(set = 0, binding = 0) uniform sampler2D source;

struct Kernel {
  float step_px;
  float weight_sum;
  int taps;
  float weights[14];
};

layout(push_constant, std430) uniform Push {
  vec2 target;
  vec2 dir;
  vec4 tint;
  float dim;
  float mirror;  // 1: the edge reflects, 0: nothing is beyond `bounds`
  Kernel kernel;
  vec4 bounds;  // left, top, right, bottom
} push;

layout(location = 0) out vec4 out_colour;

// A tap's place mirrored about the target's edges, so an edge blurs with its own colours.
float reflectAt(float p, float size) {
  if (p < 0.0) p = -p;
  if (p > size) p = 2.0 * size - p;
  return clamp(p, 0.0, size);
}

void main() {
  vec2 centre = gl_FragCoord.xy;
  vec3 sum = vec3(0.0);
  for (int k = -push.kernel.taps; k <= push.kernel.taps; k++) {
    float offset = float(k) * push.kernel.step_px;
    vec2 p = centre + push.dir * offset;
    if (push.mirror < 0.5 && (any(lessThan(p, push.bounds.xy)) || any(greaterThan(p, push.bounds.zw)))) continue;
    p = vec2(reflectAt(p.x, push.target.x), reflectAt(p.y, push.target.y));
    sum += push.kernel.weights[abs(k)] * texture(source, p / push.target).rgb;
  }
  vec3 rgb = sum / push.kernel.weight_sum;
  out_colour = vec4(mix(rgb, push.tint.rgb, push.dim), 1.0);
}
