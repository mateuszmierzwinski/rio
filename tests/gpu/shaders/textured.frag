#version 450
// T6: the texture as it is, alpha included; the pipeline blends it over the
// clear colour (source alpha over one minus source alpha).
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 pixel;
layout(set = 0, binding = 0) uniform sampler2D tex;

void main()
{
	pixel = texture(tex, uv);
}
