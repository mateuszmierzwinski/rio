#version 450
// T5: the interpolated vertex colour, opaque.
layout(location = 0) in vec3 colour;
layout(location = 0) out vec4 pixel;

void main()
{
	pixel = vec4(colour, 1.0);
}
