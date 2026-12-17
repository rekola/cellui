#version 450

// The scene (linear Rec.2020, 1.0 SDR white) as 8-bit sRGB for a display that shows no more: what is
// outside the sRGB gamut has its chroma reduced at its own lightness and hue, light past white is
// compressed into it (the brightest channel to 1, the colour drifting toward white), and the encoded
// value is rounded to a level with a dither that depends on the pixel's place alone.

layout(set = 0, binding = 0) uniform sampler2D scene;

layout(location = 0) out vec4 out_colour;

const float kGamutSlack = 1e-5;

vec3 to709(vec3 c) {
  return vec3(1.6604910 * c.r - 0.5876411 * c.g - 0.0728499 * c.b, -0.1245505 * c.r + 1.1328999 * c.g - 0.0083494 * c.b,
              -0.0181508 * c.r - 0.1005789 * c.g + 1.1187297 * c.b);
}

vec3 cbrt3(vec3 x) { return sign(x) * pow(abs(x), vec3(1.0 / 3.0)); }

vec3 toOklab(vec3 c) {
  vec3 lms = cbrt3(vec3(0.4122214708 * c.r + 0.5363325363 * c.g + 0.0514459929 * c.b,
                        0.2119034982 * c.r + 0.6806995451 * c.g + 0.1073969566 * c.b,
                        0.0883024619 * c.r + 0.2817188376 * c.g + 0.6299787005 * c.b));
  return vec3(0.2104542553 * lms.x + 0.7936177850 * lms.y - 0.0040720468 * lms.z,
              1.9779984951 * lms.x - 2.4285922050 * lms.y + 0.4505937099 * lms.z,
              0.0259040371 * lms.x + 0.7827717662 * lms.y - 0.8086757660 * lms.z);
}

vec3 fromOklab(vec3 lab) {
  vec3 lms_ = vec3(lab.x + 0.3963377774 * lab.y + 0.2158037573 * lab.z, lab.x - 0.1055613458 * lab.y - 0.0638541728 * lab.z,
                   lab.x - 0.0894841775 * lab.y - 1.2914855480 * lab.z);
  vec3 lms = lms_ * lms_ * lms_;
  return vec3(4.0767416621 * lms.x - 3.3077115913 * lms.y + 0.2309699292 * lms.z,
              -1.2684380046 * lms.x + 2.6097574011 * lms.y - 0.3413193965 * lms.z,
              -0.0041960863 * lms.x - 0.7034186147 * lms.y + 1.7076147010 * lms.z);
}

vec3 reduceChroma(vec3 v) {
  vec3 lab = toOklab(v);
  if (!(lab.x > 0.0)) return vec3(0.0);
  float lo = 0.0, hi = 1.0;
  for (int i = 0; i < 20; i++) {
    float mid = 0.5 * (lo + hi);
    vec3 rgb = fromOklab(vec3(lab.x, lab.y * mid, lab.z * mid));
    if (min(rgb.r, min(rgb.g, rgb.b)) >= 0.0) lo = mid;
    else hi = mid;
  }
  return max(fromOklab(vec3(lab.x, lab.y * lo, lab.z * lo)), 0.0);
}

vec3 toneMap(vec3 c) {
  float peak = max(c.r, max(c.g, c.b));
  if (!(peak > 1.0)) return c;
  float drift = 1.0 - 1.0 / peak;
  vec3 s = c / peak;
  return s + (1.0 - s) * drift;
}

vec3 encode(vec3 x) {
  x = clamp(x, 0.0, 1.0);
  return mix(12.92 * x, 1.055 * pow(x, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, x));
}

// Interleaved gradient noise, each channel's pattern shifted: strictly inside half a level.
float noise(float x, float y, float channel) {
  float px = x + 37.0 * channel, py = y + 17.0 * channel;
  float inner = fract(0.06711056 * px + 0.00583715 * py);
  return (fract(52.9829189 * inner) - 0.5) * 0.98;
}

void main() {
  vec3 c = texelFetch(scene, ivec2(gl_FragCoord.xy), 0).rgb;
  c = clamp(c, 0.0, 3.0e38);
  vec3 v = to709(c);
  if (min(v.r, min(v.g, v.b)) < -kGamutSlack) v = reduceChroma(v);
  v = toneMap(v);
  vec3 e = encode(v);
  vec2 p = floor(gl_FragCoord.xy);
  vec3 level = floor(clamp(e * 255.0 + vec3(noise(p.x, p.y, 0.0), noise(p.x, p.y, 1.0), noise(p.x, p.y, 2.0)), 0.0, 255.0) + 0.5);
  out_colour = vec4(level / 255.0, 1.0);
}
