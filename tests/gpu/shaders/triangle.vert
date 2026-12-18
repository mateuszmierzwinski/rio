#version 450
// T5 (plan A7.7): one triangle, its corners and colours built in, so the test
// needs no vertex buffer. Red top, green bottom right, blue bottom left.
layout(location = 0) out vec3 colour;

const vec2 corners[3] = vec2[](vec2(0.0, -0.75), vec2(0.75, 0.75), vec2(-0.75, 0.75));
const vec3 colours[3] = vec3[](vec3(1.0, 0.0, 0.0), vec3(0.0, 1.0, 0.0), vec3(0.0, 0.0, 1.0));

void main()
{
	gl_Position = vec4(corners[gl_VertexIndex], 0.0, 1.0);
	colour = colours[gl_VertexIndex];
}
