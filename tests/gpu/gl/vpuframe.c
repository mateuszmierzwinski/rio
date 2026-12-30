/* vpuframe — a frame from the video unit to a picture through the GPU alone
 * (plan E3.9, E4.14): the test of VPU_IOC_FRAME_GPU and of vpugl.h.
 *
 *   vpuframe <raw H.264 file (Annex B)> [frame number, 30 without] [-ppm file] [-time n] [-size w h]
 *
 * Feeds the stream to /dev/video-decoder a picture a write, takes the numbered frame as a GPU
 * buffer, converts it in a shader into a picture of the film's size (or of
 * -size, as a window smaller than the film would have it) and
 * reads that back: its checksum, three pixels, and with -ppm the picture.
 * With -time n it then converts n further frames as they come and says how
 * long each took (decoded, imported, drawn, finished, given back). Exit 0
 * when a frame was converted, the picture is not one flat colour, and
 * textureSize() of the frame's planes is the frame's size (asked first, with
 * a program that draws the answer). */
#include <errno.h>
#include <fcntl.h>
#include <sys/mman.h>

#include "vpugl.h"

static int device = -1;
static const uint8_t *film; /* the whole file, mapped */
static size_t film_bytes, film_at;

/* Where the picture (access unit) that begins at `from` ends: before the
 * first NAL unit that opens the next one. That is a delimiter, parameter
 * set or SEI (types 9, 7, 8, 6) after a slice, or a slice that begins a
 * picture (its first_mb_in_slice is 0: the first bit after the NAL's
 * header byte) after another slice. */
static size_t picture_end(size_t from) {
    int sliced = 0;
    for (size_t p = from; p + 4 < film_bytes; p++) {
        unsigned type;
        if (film[p] != 0 || film[p + 1] != 0 || film[p + 2] != 1) {
            continue;
        }
        type = film[p + 3] & 0x1fu;
        if (sliced && (type == 6 || (type >= 7 && type <= 9) || ((type == 1 || type == 5) && (film[p + 4] & 0x80u)))) {
            return p > from && film[p - 1] == 0 ? p - 1 : p;
        }
        sliced |= type == 1 || type == 5;
    }
    return film_bytes;
}

/* One more picture into the unit, whole (the device takes a write whole or
 * not at all): 1 it went in, 0 the unit has no room, -1 the film is over. */
static int feed(void) {
    size_t end;
    if (film_at >= film_bytes) {
        (void)ioctl(device, VPU_IOC_END);
        return -1;
    }
    end = picture_end(film_at);
    if (write(device, film + film_at, end - film_at) <= 0) {
        return 0;
    }
    film_at = end;
    return 1;
}

/* The next frame for showing: 0 with *info, -1 when the film is over or the unit fails. */
static int next_frame(struct vpu_frame_info *info) {
    static int over;
    for (int tries = 0; tries < 20000; tries++) {
        int fed = 1;
        while (!over && fed > 0) { /* whole pictures, as many as there is room for */
            fed = feed();
            over = fed < 0;
        }
        if (ioctl(device, VPU_IOC_NEXT, info) == 0) {
            return info->ended ? -1 : 0;
        }
        if (errno != EAGAIN) {
            perror("vpuframe: VPU_IOC_NEXT");
            return -1;
        }
    }
    return -1;
}

static int map_the_film(const char *path) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    off_t size = fd >= 0 ? lseek(fd, 0, SEEK_END) : -1;
    void *map = size > 0 ? mmap(NULL, (size_t)size, PROT_READ, MAP_PRIVATE, fd, 0) : MAP_FAILED;
    if (fd >= 0) {
        close(fd);
    }
    film = map, film_bytes = map != MAP_FAILED ? (size_t)size : 0u;
    return map != MAP_FAILED ? 0 : -1;
}

static void quad(void) {
    static const float corners[] = {-1, -1, 0, 1, 1, -1, 1, 1, -1, 1, 0, 0, 1, 1, 1, 0}; /* the film's first row at the top */
    GLuint buffer;
    glGenBuffers(1, &buffer), glBindBuffer(GL_ARRAY_BUFFER, buffer);
    glBufferData(GL_ARRAY_BUFFER, sizeof corners, corners, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0), glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void *)0);
    glEnableVertexAttribArray(1), glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void *)(2 * sizeof(float)));
}

/* One texture set for each frame the unit may hand out: as many as the
 * kernel's most (vpu_pictures.c, SHOWN_MAX). With 16 here and 18 frames out
 * (six the stream needs and twelve to spare), frames 16 and 17 were drawn
 * from the textures of frames 0 and 1: twice in every eighteen pictures the
 * screen showed another moment of the film (Matt, 2026-12-29). */
#define FRAMES_KEPT 24u

/* One frame converted into the bound picture and given back to the decoder.
 * A frame's memory is the same for the whole stream, so its textures are
 * made once and kept: the import is the dear part (62 ms a frame when every
 * frame was imported anew). */
static int convert(EGLDisplay d, const struct vpu_frame_info *info) {
    static struct vpugl_frame kept[FRAMES_KEPT];
    struct vpugl_frame *frame = &kept[info->index % FRAMES_KEPT];
    uint32_t index = info->index;
    int rc = frame->luma != 0 ? 0 : vpugl_import(d, device, info, frame);
    if (rc == 0) {
        vpugl_bind(frame);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glFinish();
    }
    (void)ioctl(device, VPU_IOC_DROP, &index);
    return rc;
}

/* The number a pixel of the size picture holds, and whether its blue is full. */
static uint32_t size_at(int x, int y, int *chroma_halved) {
    unsigned char px[4] = {0};
    glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    *chroma_halved &= px[2] == 255;
    return (uint32_t)px[0] * 256u + px[1];
}

/* 0 when textureSize() of the frame's planes is the frame's size, asked in the vertex shader and in the
 * fragment shader (vpugl.h, "What textureSize() says"). The frame is not given back. */
static int sizes_agree(const struct glbench *b, const struct vpu_frame_info *info) {
    struct vpugl_frame frame = {0};
    int halved = 1, wrong = 0;
    GLuint program = vpugl_size_program();
    if (program == 0 || vpugl_import(b->display, device, info, &frame) != 0) {
        return 1;
    }
    vpugl_bind(&frame);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glFinish();
    for (int row = 0; row < 2; row++) {
        int y = row == 0 ? b->height / 4 : b->height - b->height / 4;
        uint32_t w = size_at(b->width / 4, y, &halved), h = size_at(b->width - b->width / 4, y, &halved);
        wrong |= w != info->width || h != info->height;
        printf("vpuframe: textureSize says %ux%u (the frame is %ux%u)\n", w, h, info->width, info->height);
    }
    vpugl_forget(b->display, &frame);
    glDeleteProgram(program);
    return wrong || !halved ? 1 : 0;
}

/* The picture's checksum and whether it is more than one colour. */
static int judge(const struct glbench *b) {
    unsigned char *px = malloc((size_t)b->width * b->height * 4u);
    uint32_t sum = 0, first, differs = 0;
    if (px == NULL) {
        return 1;
    }
    glReadPixels(0, 0, b->width, b->height, GL_RGBA, GL_UNSIGNED_BYTE, px);
    memcpy(&first, px, 4);
    for (size_t i = 0; i < (size_t)b->width * b->height; i++) {
        uint32_t v;
        memcpy(&v, px + i * 4u, 4);
        sum = sum * 31u + v, differs |= v != first;
    }
    printf("vpuframe: %dx%d, checksum %08x, top left %02x %02x %02x, middle %02x %02x %02x\n", b->width, b->height, sum,
           px[((size_t)(b->height - 1) * b->width) * 4u], px[((size_t)(b->height - 1) * b->width) * 4u + 1u],
           px[((size_t)(b->height - 1) * b->width) * 4u + 2u], px[((size_t)(b->height / 2) * b->width + b->width / 2) * 4u],
           px[((size_t)(b->height / 2) * b->width + b->width / 2) * 4u + 1u],
           px[((size_t)(b->height / 2) * b->width + b->width / 2) * 4u + 2u]);
    free(px);
    return differs ? 0 : 1;
}

static void time_frames(EGLDisplay d, int frames) {
    struct vpu_frame_info info;
    double began = glbench_now();
    int done = 0;
    while (done < frames && next_frame(&info) == 0 && convert(d, &info) == 0) {
        done++;
    }
    printf("vpuframe: %d frames decoded, imported, converted and given back in %.2f s: %.2f ms each, %.1f a second\n", done,
           glbench_now() - began, done != 0 ? (glbench_now() - began) * 1000.0 / done : 0.0,
           done / (glbench_now() - began));
}

int main(int argc, char **argv) {
    struct glbench b;
    struct vpu_frame_info info = {0};
    const char *ppm = NULL;
    int wanted = 30, timed = 0, out_w = 0, out_h = 0, rc, sizes_wrong;
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "-ppm") == 0 && i + 1 < argc) {
            ppm = argv[++i];
        } else if (strcmp(argv[i], "-time") == 0 && i + 1 < argc) {
            timed = atoi(argv[++i]);
        } else if (strcmp(argv[i], "-size") == 0 && i + 2 < argc) {
            out_w = atoi(argv[++i]), out_h = atoi(argv[++i]);
        } else {
            wanted = atoi(argv[i]);
        }
    }
    if (map_the_film(argc > 1 ? argv[1] : "") != 0) {
        fprintf(stderr, "usage: vpuframe <raw H.264 file> [frame] [-ppm file] [-time n]  (%s)\n", strerror(errno));
        return 2;
    }
    device = open(VPU_DEVICE, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (device < 0) {
        fprintf(stderr, "usage: vpuframe <raw H.264 file> [frame] [-ppm file] [-time n]  (%s)\n", strerror(errno));
        return 2;
    }
    for (int i = 0; i <= wanted; i++) {
        uint32_t index = info.index;
        if (i != 0) {
            (void)ioctl(device, VPU_IOC_DROP, &index); /* the frames before the wanted one, unseen */
        }
        if (next_frame(&info) != 0) {
            fprintf(stderr, "vpuframe: the film ended before frame %d\n", wanted);
            return 1;
        }
    }
    if (glbench_open(&b, out_w > 0 ? out_w : (int)info.width, out_h > 0 ? out_h : (int)info.height) != 0 || glbench_target(&b) != 0) {
        return 1;
    }
    quad();
    sizes_wrong = sizes_agree(&b, &info);
    if (vpugl_program() == 0) {
        return 1;
    }
    rc = convert(b.display, &info);
    if (rc != 0) {
        fprintf(stderr, "vpuframe: the frame is not the GPU's (errno %d, EGL 0x%x)\n", errno, eglGetError());
        return 1;
    }
    rc = judge(&b);
    if (ppm != NULL) {
        (void)glbench_save(&b, ppm);
    }
    if (timed > 0) {
        time_frames(b.display, timed);
    }
    return rc != 0 || sizes_wrong != 0 ? 1 : 0;
}
