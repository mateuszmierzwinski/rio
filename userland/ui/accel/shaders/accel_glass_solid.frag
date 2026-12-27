#version 450
// The same glass where the window's shape is full and the patch has no
// see-through pixel (the middle of a window wholly on the screen): no second
// picture, no blending, and what lies under it is not drawn at all.
layout(early_fragment_tests) in;
layout(location = 1) in vec2 uv;
layout(location = 2) in vec4 color; // the veil
layout(location = 0) out vec4 pixel;
layout(set = 0, binding = 0) uniform sampler2D tex;

void main()
{
	pixel = vec4((color + (1.0 - color.a) * texture(tex, uv)).rgb, 1.0);
}
