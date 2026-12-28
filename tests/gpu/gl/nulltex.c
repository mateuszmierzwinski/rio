/* nulltex — a shader that samples a texture that is not there (Mesa patch
 * 0013, 2026-12-27).
 *
 *   nulltex
 *
 * The PowerVR driver wrapped every read of a texture in "is this descriptor
 * null?", and RIO's patch takes that test out: a null texture is written as
 * one texel of zeroes instead. This draws with a sampler that has no texture
 * bound (zink gives the driver a null descriptor for it), with one that has,
 * and again with none: the GPU must not fault, the unbound sampler must read
 * the same both times, and the bound one must read its texel. Exit 0 then;
 * the three pixels are printed, to be compared between drivers. */
#include "glbench.h"

static const char *vertex_text =
    "#version 300 es\n"
    "in vec2 position; out vec2 at;\n"
    "void main() { at = position * 0.5 + 0.5; gl_Position = vec4(position, 0.0, 1.0); }\n";

static const char *fragment_text =
    "#version 300 es\n"
    "precision mediump float; in vec2 at; uniform sampler2D picture; out vec4 o;\n"
    "void main() { vec4 t = texture(picture, at); o = vec4(t.rgb * 0.5 + vec3(0.25), 1.0); }\n";

/* One frame, and its middle pixel. */
static uint32_t draw(const struct glbench *b) {
    unsigned char px[4] = {0};
    glClearColor(1.0f, 0.0f, 1.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glFinish();
    glReadPixels(b->width / 2, b->height / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    return (uint32_t)px[0] << 16 | (uint32_t)px[1] << 8 | px[2];
}

int main(void) {
    static const GLfloat corners[] = {-1, -1, 1, -1, -1, 1, 1, 1};
    static const unsigned char texel[4] = {255, 128, 0, 255};
    struct glbench b;
    GLuint program, texture;
    uint32_t without, with, again;
    if (glbench_open(&b, 256, 256) != 0 || glbench_target(&b) != 0) {
        return 1;
    }
    program = glbench_program(vertex_text, fragment_text);
    glUseProgram(program);
    glUniform1i(glGetUniformLocation(program, "picture"), 0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, corners);
    glEnableVertexAttribArray(0);
    glBindTexture(GL_TEXTURE_2D, 0); /* the target's picture is still bound from making it */
    without = draw(&b);
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, texel);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    with = draw(&b);
    glBindTexture(GL_TEXTURE_2D, 0);
    glDeleteTextures(1, &texture);
    again = draw(&b);
    printf("nulltex: no texture %06x, a texture %06x, none again %06x\n", without, with, again);
    return without == again && with != without && (with >> 16) > 0xb0u ? 0 : 1;
}
