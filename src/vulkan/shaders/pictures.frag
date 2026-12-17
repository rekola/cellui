#version 450

layout(set = 0, binding = 0) uniform sampler2D picture;

layout(push_constant) uniform Push {
  vec2 target;
  vec2 unused;
  vec4 to2020_0;
  vec4 to2020_1;
  vec4 to2020_2;
} push;

layout(location = 0) in vec2 v_texel;
layout(location = 1) in vec4 v_params;
layout(location = 0) out vec4 out_colour;

void main() {
  vec4 t = texture(picture, v_texel / vec2(textureSize(picture, 0)));
  vec3 rgb;
  if (v_params.x < 0.5) {
    // The sampler has decoded the sRGB curve: linear Rec.709, to Rec.2020.
    rgb = mat3(push.to2020_0.xyz, push.to2020_1.xyz, push.to2020_2.xyz) * t.rgb;
  } else {
    rgb = t.rgb * v_params.y;
  }
  out_colour = vec4(rgb * t.a, t.a);  // straight alpha in, premultiplied out
}
