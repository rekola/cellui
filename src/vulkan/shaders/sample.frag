#version 450

// Shows a texture over the target one texel to a pixel, from the top left,
// as it was uploaded: what proves uploads, descriptors and sampling together.
layout(set = 0, binding = 0) uniform sampler2D tex;

layout(location = 0) out vec4 out_colour;

void main() {
  out_colour = texelFetch(tex, ivec2(gl_FragCoord.xy), 0);
}
