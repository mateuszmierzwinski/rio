/* shaders — the fragment shaders of rio-vlc's own programs (plan E4.27).
 * The film's picture is drawn through one of two: `film_yuv_fragment_text`
 * for a frame of the video unit (NV12 as two textures; the conversion is
 * tests/gpu/gl/vpugl.h's, BT.709 video range, word for word) and
 * `film_rgba_fragment_text` for a picture a processor decoded (B, G, R, A
 * bytes uploaded as a texture). Both end in the same `adjusted()`, which is
 * adjust.c's adjust_colour in GLSL: the uniform `adjust` is (brightness,
 * contrast, saturation) as adjust_uniform_of gives them, (0, 1, 1) for a
 * picture left as it is. The sheet (bar, menus, panels) is drawn by
 * `sheet_fragment_text`, premultiplied, with nothing adjusted.
 * The vertex shader is vpugl.h's vpugl_vertex_text for all three. */
#ifndef RIO_VLC_SHADERS_H
#define RIO_VLC_SHADERS_H

#define FILM_ADJUST_GLSL                                                                      \
    "uniform vec3 adjust;\n"                                                                  \
    "vec3 adjusted(vec3 c) {\n"                                                               \
    "  vec3 lit = (c - vec3(0.5)) * adjust.y + vec3(0.5 + adjust.x);\n"                       \
    "  float grey = dot(lit, vec3(0.2126, 0.7152, 0.0722));\n"                                \
    "  return clamp(vec3(grey) + (lit - vec3(grey)) * adjust.z, 0.0, 1.0); }\n"

static const char *film_yuv_fragment_text =
    "#version 300 es\n"
    "precision mediump float; in vec2 at; uniform sampler2D luma; uniform sampler2D chroma; out vec4 o;\n"
    FILM_ADJUST_GLSL
    "void main() { float y = 1.1644 * (texture(luma, at).r - 0.0627);\n"
    "  vec2 c = texture(chroma, at).rg - vec2(0.5020);\n"
    "  vec3 rgb = vec3(y + 1.7927 * c.g, y - 0.2132 * c.r - 0.5329 * c.g, y + 2.1124 * c.r);\n"
    "  o = vec4(adjusted(rgb), 1.0); }\n";

static const char *film_rgba_fragment_text =
    "#version 300 es\n"
    "precision mediump float; in vec2 at; uniform sampler2D picture; out vec4 o;\n"
    FILM_ADJUST_GLSL
    "void main() { o = vec4(adjusted(texture(picture, at).bgr), 1.0); }\n"; /* our pixels are B, G, R, A */

static const char *sheet_fragment_text =
    "#version 300 es\n"
    "precision mediump float; in vec2 at; uniform sampler2D picture; out vec4 o;\n"
    "void main() { o = texture(picture, at).bgra; }\n";

#endif
