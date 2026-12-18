#version 450
// T6 (plan A7.8): a centred quad as two triangles (six built-in vertices),
// with texture coordinates 0..1 across it. No vertex buffer.
layout(location = 0) out vec2 uv;

const vec2 corners[6] = vec2[](vec2(-0.5, -0.5), vec2(0.5, -0.5), vec2(0.5, 0.5),
                               vec2(-0.5, -0.5), vec2(0.5, 0.5), vec2(-0.5, 0.5));

void main()
{
	vec2 p = corners[gl_VertexIndex];
	gl_Position = vec4(p, 0.0, 1.0);
	uv = p + vec2(0.5);
}
