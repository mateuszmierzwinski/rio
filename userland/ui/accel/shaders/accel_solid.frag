#version 450
// The accelerant's shader for solid quads (drawlist.h's accel_quad_solid): a
// plain opaque fill or gradient is its interpolated colour and nothing else.
// The fewer instructions a pixel costs here, the faster the plain pixels of
// a desktop are, and most of its pixels are plain.
layout(early_fragment_tests) in;
layout(location = 2) in vec4 color;
layout(location = 0) out vec4 pixel;

void main()
{
	pixel = vec4(color.rgb, 1.0);
}
