#version 450
// The accelerant's one vertex shader (plan E2.15): a quad from the list
// (drawlist.h's accel_quad) as two triangles, no vertex buffer. The quad
// reaches `shape.w` pixels past the shape on every side, for soft edges.
struct Quad {
	vec4 rect;   // x, y, w, h
	vec4 uv;     // u0, v0, u1, v1
	vec4 color;  // at the top
	vec4 color2; // at the bottom
	vec4 shape;  // radius, softness, kind, reach
};
layout(set = 1, binding = 0, std430) readonly buffer Quads { Quad q[]; } quads;
// Set once a frame. Which quad a draw starts at is its first instance: a push
// constant changed between draws costs Mesa's PowerVR driver about 2 ms of
// the processor at the next draw (README, "solid first").
layout(push_constant) uniform Target { vec2 size; } target;

layout(location = 0) out vec2 from_centre; // of the shape, in pixels
layout(location = 1) out vec2 uv;
layout(location = 2) out vec4 color;
layout(location = 3) flat out vec4 half_radius_soft; // half the shape's size, its radius, its softness
layout(location = 4) flat out float kind;

const vec2 corners[6] = vec2[](vec2(0, 0), vec2(1, 0), vec2(1, 1), vec2(0, 0), vec2(1, 1), vec2(0, 1));

void main()
{
	int index = gl_InstanceIndex;
	Quad q = quads.q[index];
	vec2 c = corners[gl_VertexIndex];
	vec2 p = q.rect.xy - q.shape.w + c * (q.rect.zw + 2.0 * q.shape.w);
	vec2 along = (p - q.rect.xy) / q.rect.zw;
	from_centre = p - (q.rect.xy + 0.5 * q.rect.zw);
	uv = mix(q.uv.xy, q.uv.zw, along);
	color = mix(q.color, q.color2, clamp(along.y, 0.0, 1.0));
	half_radius_soft = vec4(0.5 * q.rect.zw, q.shape.x, q.shape.y);
	kind = q.shape.z;
	// Depth is the quad's place in the list: later is nearer, and nearer is the smaller number. With a depth
	// buffer the hardware sheds what a later opaque quad hides before shading it.
	gl_Position = vec4(p / target.size * 2.0 - 1.0, 1.0 - float(index + 1) / 65536.0, 1.0);
}
