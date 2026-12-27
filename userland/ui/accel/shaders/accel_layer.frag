#version 450
// The accelerant's shader for layers (drawlist.h's accel_layer): a texture of
// premultiplied pixels times the layer's alpha, blended over what is there.
// A compositor's frame is mostly these, and a pixel costs the GPU what its
// shader is long.
layout(early_fragment_tests) in;
layout(location = 1) in vec2 uv;
layout(location = 2) in vec4 color;
layout(location = 0) out vec4 pixel;
layout(set = 0, binding = 0) uniform sampler2D tex;

void main()
{
	pixel = texture(tex, uv) * color.a;
}
