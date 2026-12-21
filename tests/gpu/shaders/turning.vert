#version 450
// E2.2: T5's triangle (triangle.vert), turned by an angle and squeezed to the
// screen's aspect, both read each frame from a uniform buffer (the program
// records its command buffers once and writes the angle there).
layout(location = 0) out vec3 colour;
layout(set = 0, binding = 0) uniform Turn {
	float angle;  // radians
	float aspect; // height / width: a turn looks round on a wide screen
} turn;

const vec2 corners[3] = vec2[](vec2(0.0, -0.75), vec2(0.75, 0.75), vec2(-0.75, 0.75));
const vec3 colours[3] = vec3[](vec3(1.0, 0.0, 0.0), vec3(0.0, 1.0, 0.0), vec3(0.0, 0.0, 1.0));

void main()
{
	vec2 p = corners[gl_VertexIndex];
	float c = cos(turn.angle), s = sin(turn.angle);
	gl_Position = vec4((c * p.x - s * p.y) * turn.aspect, s * p.x + c * p.y, 0.0, 1.0);
	colour = colours[gl_VertexIndex];
}
