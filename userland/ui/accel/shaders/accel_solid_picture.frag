#version 450
// The accelerant's shader for the solid parts of opaque pictures (a window's
// contents; drawlist.h's accel_picture_opaque): the texture as it is.
layout(early_fragment_tests) in;
layout(location = 1) in vec2 uv;
layout(location = 0) out vec4 pixel;
layout(set = 0, binding = 0) uniform sampler2D tex;

void main()
{
	pixel = vec4(texture(tex, uv).rgb, 1.0);
}
