#version 450

// A colour (or a layer drawn on its own) laid over a copy of what is below with a blend mode,
// `alpha` of the way, as the cell version does it: per channel on the encoded sRGB values.

layout(set = 0, binding = 0) uniform sampler2D below;
layout(set = 0, binding = 1) uniform sampler2D layer;

layout(push_constant) uniform Push {
  vec2 target;
  float mode;
  float alpha;
  float use_layer;
  vec4 colour;  // linear Rec.2020, when there is no layer
} push;

layout(location = 0) out vec4 out_colour;

// Columns, so the rows read as in the usual tables.
const mat3 to709 = mat3(1.6605, -0.1246, -0.0182, -0.5876, 1.1329, -0.1006, -0.0728, -0.0083, 1.1187);
const mat3 to2020 = mat3(0.6274, 0.0691, 0.0164, 0.3293, 0.9195, 0.0880, 0.0433, 0.0114, 0.8956);

vec3 encode(vec3 c) {
  c = clamp(c, 0.0, 1.0);
  return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
}
vec3 decode(vec3 c) { return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(0.04045, c)); }

float lum(vec3 c) { return 0.3 * c.r + 0.59 * c.g + 0.11 * c.b; }
vec3 clipColor(vec3 c) {
  float l = lum(c), n = min(c.r, min(c.g, c.b)), x = max(c.r, max(c.g, c.b));
  if (n < 0.0) c = l + (c - l) * l / (l - n);
  if (x > 1.0) c = l + (c - l) * (1.0 - l) / (x - l);
  return c;
}
vec3 setLum(vec3 c, float l) { return clipColor(c + (l - lum(c))); }
float sat(vec3 c) { return max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b)); }
vec3 setSat(vec3 c, float s) {
  float mn = min(c.r, min(c.g, c.b)), mx = max(c.r, max(c.g, c.b));
  if (mx <= mn) return vec3(0.0);
  return (c - mn) * s / (mx - mn);
}

vec3 blendModes(int mode, vec3 b, vec3 s) {
  switch (mode) {
    case 1: return b * s;
    case 2: return b + s - b * s;
    case 4: return min(b, s);
    case 5: return max(b, s);
    case 6: return abs(b - s);
    case 7: return b + s - 2.0 * b * s;
    case 8: return setLum(setSat(s, sat(b)), lum(b));
    case 9: return setLum(setSat(b, sat(s)), lum(b));
    case 10: return setLum(s, lum(b));
    case 11: return setLum(b, lum(s));
  }
  return s;
}

void main() {
  vec2 uv = gl_FragCoord.xy / push.target;
  vec4 top = push.use_layer > 0.5 ? texture(layer, uv) : vec4(push.colour.rgb, 1.0);
  float cover = (push.use_layer > 0.5 ? top.a : 1.0) * push.alpha;
  if (cover <= 0.0) discard;
  vec3 s_lin = push.use_layer > 0.5 ? top.rgb / max(top.a, 1e-6) : top.rgb;
  vec3 b_lin = texture(below, uv).rgb;
  vec3 b = encode(to709 * b_lin), s = encode(to709 * s_lin);
  int mode = int(push.mode + 0.5);
  vec3 blended = mode == 3 ? vec3(b.r <= 0.5 ? 2.0 * b.r * s.r : s.r + (2.0 * b.r - 1.0) - s.r * (2.0 * b.r - 1.0),
                                  b.g <= 0.5 ? 2.0 * b.g * s.g : s.g + (2.0 * b.g - 1.0) - s.g * (2.0 * b.g - 1.0),
                                  b.b <= 0.5 ? 2.0 * b.b * s.b : s.b + (2.0 * b.b - 1.0) - s.b * (2.0 * b.b - 1.0))
                           : blendModes(mode, b, s);
  vec3 result = clamp(b + cover * (blended - b), 0.0, 1.0);
  out_colour = vec4(to2020 * decode(result), 1.0);
}
