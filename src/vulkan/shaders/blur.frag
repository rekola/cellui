#version 450

layout(set = 0, binding = 0) uniform sampler2D source;

layout(push_constant) uniform Push {
  vec2 target;
  vec2 dir;
  float sigma;
  float step_px;
  float dim;
  float mirror;  // 1: the edge reflects, 0: nothing is beyond it
  vec4 tint;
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
  float weights = 0.0;
  if (push.sigma > 0.0) {
    int taps = int(ceil(3.0 * push.sigma / push.step_px));
    for (int k = -taps; k <= taps; k++) {
      float offset = float(k) * push.step_px;
      float w = exp(-0.5 * offset * offset / (push.sigma * push.sigma));
      vec2 p = centre + push.dir * offset;
      weights += w;
      if (push.mirror < 0.5 && (p.x < 0.0 || p.y < 0.0 || p.x > push.target.x || p.y > push.target.y)) continue;
      p = vec2(reflectAt(p.x, push.target.x), reflectAt(p.y, push.target.y));
      sum += w * texture(source, p / push.target).rgb;
    }
  } else {
    sum = texture(source, centre / push.target).rgb;
    weights = 1.0;
  }
  vec3 rgb = sum / weights;
  out_colour = vec4(mix(rgb, push.tint.rgb, push.dim), 1.0);
}
