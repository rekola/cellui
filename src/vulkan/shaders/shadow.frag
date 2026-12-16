#version 450

layout(location = 0) in vec2 v_pos;
layout(location = 1) flat in vec4 v_caster;
layout(location = 2) flat in vec4 v_outline;
layout(location = 3) flat in vec4 v_params;
layout(location = 0) out vec4 out_colour;

// The error function (Abramowitz and Stegun 7.1.26, error under 1.5e-7).
float erf_(float x) {
  float s = x < 0.0 ? -1.0 : 1.0;
  x = abs(x);
  float t = 1.0 / (1.0 + 0.3275911 * x);
  float y = 1.0 - (((((1.061405429 * t - 1.453152027) * t) + 1.421413741) * t - 0.284496736) * t + 0.254829592) * t * exp(-x * x);
  return s * y;
}

// How much of a Gaussian of `sigma` around x lies between a and b.
float box(float x, float a, float b, float sigma) {
  float k = 1.0 / (sigma * 1.41421356);
  return 0.5 * (erf_((b - x) * k) - erf_((a - x) * k));
}

void main() {
  vec2 p = v_pos;
  // Only outside the area that casts it.
  if (p.x >= v_outline.x && p.x <= v_outline.x + v_outline.z && p.y >= v_outline.y && p.y <= v_outline.y + v_outline.w) discard;
  float sigma = max(v_params.x, 0.01);
  float c = box(p.x, v_caster.x, v_caster.x + v_caster.z, sigma) * box(p.y, v_caster.y, v_caster.y + v_caster.w, sigma);
  float a = c * v_params.y;
  // A shadow is black laid over sRGB-encoded colours, which darkens linear light by (1 - a)^2.2.
  out_colour = vec4(0.0, 0.0, 0.0, 1.0 - pow(1.0 - a, 2.2));
}
