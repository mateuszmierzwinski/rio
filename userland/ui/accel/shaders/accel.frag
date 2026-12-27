#version 450
// The accelerant's one fragment shader: how much of the pixel the rounded
// shape covers (its distance to the outline, softened over `soft` pixels: one
// for a clean edge, many for a shadow), times the colour, the picture or the
// glyph. Premultiplied out; the pipeline blends one over one-minus-alpha.
// The depth and stencil tests come before this shader, always: it neither
// discards nor writes depth. Mesa's PowerVR driver takes a shader without
// this line for one that may discard, and the GPU then shades every pixel of
// every quad before it knows which are seen (README, "early tests").
layout(early_fragment_tests) in;
layout(location = 0) in vec2 from_centre;
layout(location = 1) in vec2 uv;
layout(location = 2) in vec4 color;
layout(location = 3) flat in vec4 half_radius_soft;
layout(location = 4) flat in float kind;
layout(location = 0) out vec4 pixel;
layout(set = 0, binding = 0) uniform sampler2D tex;

void main()
{
	float radius = half_radius_soft.z, soft = half_radius_soft.w;
	if (soft == 0.0 && kind < 0.5) { // a plain fill: nothing to work out (most of a desktop's pixels)
		pixel = vec4(color.rgb * color.a, color.a);
		return;
	}
	vec2 q = abs(from_centre) - (half_radius_soft.xy - vec2(radius));
	float outside = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
	float cover = soft > 0.0 ? smoothstep(0.0, 1.0, clamp(0.5 - outside / soft, 0.0, 1.0)) : 1.0;
	if (kind > 3.5) { // a layer: premultiplied already
		pixel = texture(tex, uv) * (color.a * cover);
		return;
	}
	vec4 c = color;
	if (kind > 2.5 || kind < 1.5)
		c *= texture(tex, uv); // a picture (kind 0 never comes here with a texture of its own: the white pixel)
	else
		c.a *= texture(tex, uv).r; // a glyph
	pixel = vec4(c.rgb * c.a, c.a) * cover;
}
