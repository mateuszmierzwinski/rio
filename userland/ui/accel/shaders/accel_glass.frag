#version 450
// The accelerant's shader for glass (drawlist.h's accel_glass): the lens of a
// window. A small blurred picture of what lies under the window is stretched
// over it (the sampler is a smooth one), a veil is laid over that, and the
// result is cut to the window's shape by the alpha of a second picture.
// All premultiplied.
layout(early_fragment_tests) in;
layout(location = 1) in vec2 uv;
layout(location = 2) in vec4 color; // the veil
layout(location = 0) out vec4 pixel;
layout(set = 0, binding = 0) uniform sampler2D tex;
layout(set = 2, binding = 0) uniform sampler2D shape;

void main()
{
	vec4 under = texture(tex, uv);
	pixel = (color + (1.0 - color.a) * under) * texture(shape, uv).a;
}
