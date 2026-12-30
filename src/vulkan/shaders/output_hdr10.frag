#version 450

// FP16 linear Rec.2020, relative to SDR white, to full-range Rec.2020 PQ.
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(push_constant) uniform Output {
  vec4 background;
  float reference_white_nits;
  float headroom;
  float margin;  // pixels of background before the scene, left and above
} profile;
layout(location = 0) out vec4 out_colour;

float finiteLight(float c) {
  return isnan(c) ? 0.0 : clamp(c, 0.0, 65504.0);
}

vec3 shoulder(vec3 c) {
  float p = max(c.r, max(c.g, c.b));
  float k = 1.0 + (profile.headroom - 1.0) * 0.5;
  if (p <= k) return c;
  float s = profile.headroom - k;
  float d = p - k;
  float q = k + s * (d / (s + d));
  return c * (q / p);
}

vec3 pq(vec3 c) {
  vec3 x = clamp(c * (profile.reference_white_nits / 10000.0), 0.0, 1.0);
  vec3 m = pow(x, vec3(2610.0 / 16384.0));
  return pow((3424.0 / 4096.0 + (2413.0 / 128.0) * m) /
             (1.0 + (2392.0 / 128.0) * m), vec3(2523.0 / 32.0));
}

float noise(vec2 p, float channel) {
  float inner = fract(0.06711056 * (p.x + 37.0 * channel) + 0.00583715 * (p.y + 17.0 * channel));
  return (fract(52.9829189 * inner) - 0.5) * 0.98;
}

void main() {
  ivec2 pixel = ivec2(gl_FragCoord.xy);
  vec3 c = profile.background.rgb;
  ivec2 at = pixel - ivec2(int(profile.margin));
  if (all(greaterThanEqual(at, ivec2(0))) && all(lessThan(at, textureSize(scene, 0)))) c = texelFetch(scene, at, 0).rgb;
  c = vec3(finiteLight(c.r), finiteLight(c.g), finiteLight(c.b));
  vec3 e = pq(shoulder(c));
  vec2 p = vec2(pixel);
  vec3 level = floor(clamp(e * 1023.0 + vec3(noise(p, 0.0), noise(p, 1.0), noise(p, 2.0)), 0.0, 1023.0) + 0.5);
  out_colour = vec4(level / 1023.0, 1.0);
}
