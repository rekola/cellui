#version 450

layout(location = 0) in vec2 v_pos;
layout(location = 1) flat in vec4 v_outline;
layout(location = 2) flat in vec4 v_params;
layout(location = 3) flat in vec4 v_colour;
layout(location = 0) out vec4 out_colour;

// Signed distance to a rounded box, negative inside.
float sdBox(vec2 p, vec2 centre, vec2 half_size, float r) {
  vec2 q = abs(p - centre) - (half_size - r);
  return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

// How much of a pixel at signed distance d (from its centre) lies inside.
float inside(float d) { return clamp(0.5 - d, 0.0, 1.0); }

void main() {
  vec2 half_size = v_outline.zw * 0.5;
  vec2 centre = v_outline.xy + half_size;
  float r = min(v_params.x, min(half_size.x, half_size.y));
  float d = sdBox(v_pos, centre, half_size, r);
  float kind = v_params.y, width = v_params.z;
  float cover;
  if (kind < 0.5) {
    // The ear: what lies outside the rounded shape.
    cover = 1.0 - inside(d);
  } else if (kind < 1.5) {
    // A border inside the outline.
    cover = inside(d) - inside(d + width);
  } else {
    // A light top edge (kind 2) or a dark bottom one (3): a border as wide at the
    // top or bottom as the outline's normal faces up or down, and thinning to
    // nothing where it turns to the side, so it follows a rounded corner.
    vec2 e = vec2(0.5, 0.0);
    vec2 n = vec2(sdBox(v_pos + e.xy, centre, half_size, r) - sdBox(v_pos - e.xy, centre, half_size, r),
                  sdBox(v_pos + e.yx, centre, half_size, r) - sdBox(v_pos - e.yx, centre, half_size, r));
    n = n / max(length(n), 1e-6);
    float w = kind < 2.5 ? max(-n.y, 0.0) : max(n.y, 0.0);
    cover = (inside(d) - inside(d + width)) * w;
  }
  float a = cover * v_colour.a;
  out_colour = vec4(v_colour.rgb * a, a);
}
