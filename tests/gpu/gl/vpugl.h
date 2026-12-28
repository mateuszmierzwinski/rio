/* vpugl — a frame of the video unit as two GL textures, and the shader that
 * makes RGB of them. The unit (`/dev/video-decoder`) decodes H.264 into NV12
 * frames; VPU_IOC_FRAME_GPU gives a frame's memory as a GPU buffer; here its
 * luma is imported as an R8 texture and its chroma as a GR88 one (EGL's
 * dma-buf import, each plane at its offset in the buffer), and a fragment
 * shader converts as the display's own plane does (BT.709, video range).
 * No pixel passes a processor. Shared by `vpuframe` (the test) and rio-vlc. */
#ifndef RIO_VPUGL_H
#define RIO_VPUGL_H

#include <stdint.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "glbench.h"

#include <GLES2/gl2ext.h> /* after glbench.h's gl3.h: it needs GL_APIENTRY */

#define VPU_DEVICE "/dev/video-decoder"

/* kernel/src/kernel/vpu_node.h */
struct vpu_frame_info {
    uint32_t index, width, height, stride, rate_num, rate_den, ended, reserved;
};
struct vpu_frame_gpu {
    uint32_t index, inside, chroma_at, reserved;
};
#define VPU_IOC_NEXT 0x80205601u
#define VPU_IOC_DROP 0x40045603u
#define VPU_IOC_END 0x00005604u
#define VPU_IOC_FRAME_GPU 0xc0105605u

#define VPUGL_R8 0x20203852   /* DRM_FORMAT_R8 */
#define VPUGL_GR88 0x38385247 /* DRM_FORMAT_GR88: Cb in red, Cr in green */

struct vpugl_frame {
    GLuint luma, chroma; /* textures; 0: none */
    EGLImage luma_image, chroma_image;
};

static const char *vpugl_vertex_text =
    "#version 300 es\n"
    "in vec2 position; in vec2 place; out vec2 at;\n"
    "void main() { at = place; gl_Position = vec4(position, 0.0, 1.0); }\n";

/* BT.709, video range (16..235 luma, 16..240 chroma), as display_yuv709_table in the kernel has it. */
static const char *vpugl_fragment_text =
    "#version 300 es\n"
    "precision mediump float; in vec2 at; uniform sampler2D luma; uniform sampler2D chroma; out vec4 o;\n"
    "void main() { float y = 1.1644 * (texture(luma, at).r - 0.0627);\n"
    "  vec2 c = texture(chroma, at).rg - vec2(0.5020);\n"
    "  o = vec4(y + 1.7927 * c.g, y - 0.2132 * c.r - 0.5329 * c.g, y + 2.1124 * c.r, 1.0); }\n";

/* One plane of the buffer as a texture that is sampled smoothly; 0 when it cannot be. */
static inline GLuint vpugl_plane(EGLDisplay d, int dmabuf, uint32_t fourcc, uint32_t width, uint32_t height,
                                 uint32_t offset, uint32_t pitch, EGLImage *image) {
    void (*image_as_texture)(GLenum, GLeglImageOES) =
        (void (*)(GLenum, GLeglImageOES))eglGetProcAddress("glEGLImageTargetTexture2DOES");
    const EGLAttrib attrs[] = {EGL_WIDTH, (EGLAttrib)width, EGL_HEIGHT, (EGLAttrib)height,
                               EGL_LINUX_DRM_FOURCC_EXT, (EGLAttrib)fourcc, EGL_DMA_BUF_PLANE0_FD_EXT, dmabuf,
                               EGL_DMA_BUF_PLANE0_OFFSET_EXT, (EGLAttrib)offset,
                               EGL_DMA_BUF_PLANE0_PITCH_EXT, (EGLAttrib)pitch, EGL_NONE};
    GLuint texture = 0;
    *image = eglCreateImage(d, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, NULL, attrs);
    if (*image == EGL_NO_IMAGE || image_as_texture == NULL) {
        return 0;
    }
    glGenTextures(1, &texture), glBindTexture(GL_TEXTURE_2D, texture);
    image_as_texture(GL_TEXTURE_2D, (GLeglImageOES)*image);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return texture;
}

/* Frame `info->index` of the unit open at `device` as textures: 0, or -1
 * with errno (the request's) or with the textures left 0 (the import's). */
static inline int vpugl_import(EGLDisplay d, int device, const struct vpu_frame_info *info, struct vpugl_frame *out) {
    struct vpu_frame_gpu g = {.index = info->index};
    int dmabuf = ioctl(device, VPU_IOC_FRAME_GPU, &g);
    *out = (struct vpugl_frame){0};
    if (dmabuf < 0) {
        return -1;
    }
    out->luma = vpugl_plane(d, dmabuf, VPUGL_R8, info->width, info->height, g.inside, info->stride, &out->luma_image);
    out->chroma = vpugl_plane(d, dmabuf, VPUGL_GR88, info->width / 2u, info->height / 2u, g.inside + g.chroma_at,
                              info->stride, &out->chroma_image);
    close(dmabuf);
    return out->luma != 0 && out->chroma != 0 ? 0 : -1;
}

static inline void vpugl_forget(EGLDisplay d, struct vpugl_frame *f) {
    glDeleteTextures(1, &f->luma), glDeleteTextures(1, &f->chroma);
    if (f->luma_image != EGL_NO_IMAGE && f->luma_image != NULL) {
        eglDestroyImage(d, f->luma_image);
    }
    if (f->chroma_image != EGL_NO_IMAGE && f->chroma_image != NULL) {
        eglDestroyImage(d, f->chroma_image);
    }
    *f = (struct vpugl_frame){0};
}

/* What textureSize() says of the luma plane, drawn: the left half its width and the right its height, as
 * the vertex shader was told on one side of the middle row and as the fragment shader was told on the
 * other; red the high byte, green the low. Blue is full where the chroma plane is half the luma's width.
 * A browser places video by this number (WebRender's shaders divide by it), and for an imported buffer
 * the driver answered half the size until 2026-12-27 (patches/mesa, 0011). */
static const char *vpugl_size_vertex_text =
    "#version 300 es\n"
    "in vec2 position; in vec2 place; out vec2 at; flat out vec2 told; uniform sampler2D luma;\n"
    "void main() { at = place; told = vec2(textureSize(luma, 0)); gl_Position = vec4(position, 0.0, 1.0); }\n";

static const char *vpugl_size_fragment_text =
    "#version 300 es\n"
    "precision highp float; in vec2 at; flat in vec2 told; uniform sampler2D luma; uniform sampler2D chroma; out vec4 o;\n"
    "void main() { vec2 s = at.y < 0.5 ? told : vec2(textureSize(luma, 0));\n"
    "  float v = at.x < 0.5 ? s.x : s.y;\n"
    "  float halved = textureSize(chroma, 0).x * 2 == textureSize(luma, 0).x ? 1.0 : 0.0;\n"
    "  o = vec4(floor(v / 256.0) / 255.0, mod(v, 256.0) / 255.0, halved, 1.0); }\n";

/* A program of two shader texts, in use, its samplers on texture units 0 (luma) and 1 (chroma); 0 when it does not link. */
static inline GLuint vpugl_program_of(const char *vertex_text, const char *fragment_text) {
    GLuint p = glCreateProgram();
    GLint ok = 0;
    glAttachShader(p, glbench_shader(GL_VERTEX_SHADER, vertex_text));
    glAttachShader(p, glbench_shader(GL_FRAGMENT_SHADER, fragment_text));
    glBindAttribLocation(p, 0, "position");
    glBindAttribLocation(p, 1, "place");
    glLinkProgram(p);
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        return 0;
    }
    glUseProgram(p);
    glUniform1i(glGetUniformLocation(p, "luma"), 0);
    glUniform1i(glGetUniformLocation(p, "chroma"), 1);
    return p;
}

/* The program that converts. */
static inline GLuint vpugl_program(void) {
    return vpugl_program_of(vpugl_vertex_text, vpugl_fragment_text);
}

/* The program that draws what textureSize() says. */
static inline GLuint vpugl_size_program(void) {
    return vpugl_program_of(vpugl_size_vertex_text, vpugl_size_fragment_text);
}

static inline void vpugl_bind(const struct vpugl_frame *f) {
    glActiveTexture(GL_TEXTURE0), glBindTexture(GL_TEXTURE_2D, f->luma);
    glActiveTexture(GL_TEXTURE1), glBindTexture(GL_TEXTURE_2D, f->chroma);
}

#endif
