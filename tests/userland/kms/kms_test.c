// SPDX-License-Identifier: MIT
//
// The display card's interface (plan E2.7, display-plan.md §5): what a KMS
// client reads of a card — capabilities, resources, the CRTC, encoder,
// connector and planes, every object's properties — and how hostile requests
// are refused. The same static binary runs on Linux with vkms (the reference)
// and on minikern's /dev/dri/card1. Lines starting "SAME" must be identical
// on both; "INFO" lines describe the driver (names, modes, sizes) and may
// differ. Structures are declared from drm_mode.h's layouts (MIT).
//
//   kms_test [card]   (default: the first /dev/dri/cardN that has resources)
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <poll.h>
#include <sys/mman.h>
#include <signal.h>
#include <unistd.h>

#define MAX_IDS 64
#define MAX_PROPS 64
#define MAX_MODES 512
#define MAX_FORMATS 128

struct modeinfo {
	uint32_t clock;
	uint16_t hdisplay, hsync_start, hsync_end, htotal, hskew;
	uint16_t vdisplay, vsync_start, vsync_end, vtotal, vscan;
	uint32_t vrefresh, flags, type;
	char name[32];
};
struct card_res {
	uint64_t fb_id_ptr, crtc_id_ptr, connector_id_ptr, encoder_id_ptr;
	uint32_t count_fbs, count_crtcs, count_connectors, count_encoders;
	uint32_t min_width, max_width, min_height, max_height;
};
struct get_crtc {
	uint64_t set_connectors_ptr;
	uint32_t count_connectors, crtc_id, fb_id, x, y, gamma_size, mode_valid;
	struct modeinfo mode;
};
struct get_encoder {
	uint32_t encoder_id, encoder_type, crtc_id, possible_crtcs, possible_clones;
};
struct get_connector {
	uint64_t encoders_ptr, modes_ptr, props_ptr, prop_values_ptr;
	uint32_t count_modes, count_props, count_encoders;
	uint32_t encoder_id, connector_id, connector_type, connector_type_id;
	uint32_t connection, mm_width, mm_height, subpixel, pad;
};
struct get_property {
	uint64_t values_ptr, enum_blob_ptr;
	uint32_t prop_id, flags;
	char name[32];
	uint32_t count_values, count_enum_blobs;
};
struct property_enum {
	uint64_t value;
	char name[32];
};
struct get_blob {
	uint32_t blob_id, length;
	uint64_t data;
};
struct plane_res {
	uint64_t plane_id_ptr;
	uint32_t count_planes, pad;
};
struct get_plane {
	uint32_t plane_id, crtc_id, fb_id, possible_crtcs, gamma_size, count_format_types;
	uint64_t format_type_ptr;
};
struct obj_props {
	uint64_t props_ptr, prop_values_ptr;
	uint32_t count_props, obj_id, obj_type, pad;
};
struct cap {
	uint64_t capability, value;
};
struct create_dumb {
	uint32_t height, width, bpp, flags, handle, pitch;
	uint64_t size;
};
struct map_dumb {
	uint32_t handle, pad;
	uint64_t offset;
};
struct fb_cmd2 {
	uint32_t fb_id, width, height, pixel_format, flags;
	uint32_t handles[4], pitches[4], offsets[4];
	uint64_t modifier[4];
};
struct fb_cmd {
	uint32_t fb_id, width, height, pitch, bpp, depth, handle;
};
struct prime {
	uint32_t handle, flags;
	int32_t fd;
};
struct pair {
	uint32_t a, b;
};
struct atomic {
	uint32_t flags, count_objs;
	uint64_t objs_ptr, count_props_ptr, props_ptr, prop_values_ptr, reserved, user_data;
};
struct page_flip {
	uint32_t crtc_id, fb_id, flags, reserved;
	uint64_t user_data;
};
struct create_blob {
	uint64_t data;
	uint32_t length, blob_id;
};
struct vblank_event {
	uint32_t type, length;
	uint64_t user_data;
	uint32_t tv_sec, tv_usec, sequence, crtc_id;
};

_Static_assert(sizeof(struct modeinfo) == 68, "drm_mode_modeinfo");
_Static_assert(sizeof(struct card_res) == 64, "drm_mode_card_res");
_Static_assert(sizeof(struct get_crtc) == 104, "drm_mode_crtc");
_Static_assert(sizeof(struct get_encoder) == 20, "drm_mode_get_encoder");
_Static_assert(sizeof(struct get_connector) == 80, "drm_mode_get_connector");
_Static_assert(sizeof(struct get_property) == 64, "drm_mode_get_property");
_Static_assert(sizeof(struct property_enum) == 40, "drm_mode_property_enum");
_Static_assert(sizeof(struct get_blob) == 16, "drm_mode_get_blob");
_Static_assert(sizeof(struct plane_res) == 16, "drm_mode_get_plane_res");
_Static_assert(sizeof(struct get_plane) == 32, "drm_mode_get_plane");
_Static_assert(sizeof(struct obj_props) == 32, "drm_mode_obj_get_properties");
_Static_assert(sizeof(struct create_dumb) == 32, "drm_mode_create_dumb");
_Static_assert(sizeof(struct fb_cmd2) == 104, "drm_mode_fb_cmd2");
_Static_assert(sizeof(struct fb_cmd) == 28, "drm_mode_fb_cmd");
_Static_assert(sizeof(struct atomic) == 56, "drm_mode_atomic");
_Static_assert(sizeof(struct page_flip) == 24, "drm_mode_crtc_page_flip");
_Static_assert(sizeof(struct vblank_event) == 32, "drm_event_vblank");

#define GET_CAP _IOWR('d', 0x0c, struct cap)
#define SET_CLIENT_CAP _IOW('d', 0x0d, struct cap)
#define GETRESOURCES _IOWR('d', 0xa0, struct card_res)
#define GETCRTC _IOWR('d', 0xa1, struct get_crtc)
#define GETENCODER _IOWR('d', 0xa6, struct get_encoder)
#define GETCONNECTOR _IOWR('d', 0xa7, struct get_connector)
#define GETPROPERTY _IOWR('d', 0xaa, struct get_property)
#define GETPROPBLOB _IOWR('d', 0xac, struct get_blob)
#define GETPLANERESOURCES _IOWR('d', 0xb5, struct plane_res)
#define GETPLANE _IOWR('d', 0xb6, struct get_plane)
#define OBJ_GETPROPERTIES _IOWR('d', 0xb9, struct obj_props)
#define GEM_CLOSE _IOW('d', 0x09, struct pair)
#define PRIME_TO_FD _IOWR('d', 0x2d, struct prime)
#define PRIME_TO_HANDLE _IOWR('d', 0x2e, struct prime)
#define ADDFB _IOWR('d', 0xae, struct fb_cmd)
#define RMFB _IOWR('d', 0xaf, uint32_t)
#define CREATE_DUMB _IOWR('d', 0xb2, struct create_dumb)
#define MAP_DUMB _IOWR('d', 0xb3, struct map_dumb)
#define DESTROY_DUMB _IOWR('d', 0xb4, uint32_t)
#define ADDFB2 _IOWR('d', 0xb8, struct fb_cmd2)
#define SET_MASTER _IO('d', 0x1e)
#define DROP_MASTER _IO('d', 0x1f)
#define SETCRTC _IOWR('d', 0xa2, struct get_crtc)
#define PAGE_FLIP _IOWR('d', 0xb0, struct page_flip)
#define ATOMIC _IOWR('d', 0xbc, struct atomic)
#define CREATEPROPBLOB _IOWR('d', 0xbd, struct create_blob)
#define DESTROYPROPBLOB _IOWR('d', 0xbe, uint32_t)
#define A_EVENT 0x1u
#define A_TEST_ONLY 0x100u
#define A_NONBLOCK 0x200u
#define A_ALLOW_MODESET 0x400u
#define XR24 0x34325258u
#define W 1280u
#define H 720u

#define OBJ_CRTC 0xccccccccu
#define OBJ_CONNECTOR 0xc0c0c0c0u
#define OBJ_ENCODER 0xe0e0e0e0u
#define OBJ_PLANE 0xeeeeeeeeu

#define PROP_RANGE 2u
#define PROP_IMMUTABLE 4u
#define PROP_ENUM 8u
#define PROP_BLOB 16u
#define PROP_BITMASK 32u
#define PROP_EXTENDED_TYPE 0x0000ffc0u
#define PROP_OBJECT (1u << 6)
#define PROP_SIGNED_RANGE (2u << 6)
#define PROP_ATOMIC 0x80000000u

static int failures;

/* rc is ioctl's: 0 or -errno. */
static int call(int fd, unsigned long req, void *arg)
{
	return ioctl(fd, req, arg) == 0 ? 0 : -errno;
}

/* "set" or "0": object ids are the driver's own, so only whether one is there is compared. */
static const char *set(uint32_t id)
{
	return id != 0 ? "set" : "0";
}

static void expect(const char *what, int have, int want)
{
	printf("SAME refuse %s: %d%s\n", what, have, have == want ? "" : " (UNEXPECTED)");
	failures += have != want;
}

static int open_card(const char *path)
{
	char name[32];
	struct card_res r = {0};
	if (path != NULL) {
		return open(path, O_RDWR | O_CLOEXEC);
	}
	for (int i = 0; i < 8; i++) {
		int fd;
		snprintf(name, sizeof name, "/dev/dri/card%d", i);
		fd = open(name, O_RDWR | O_CLOEXEC);
		if (fd >= 0 && call(fd, GETRESOURCES, &r) == 0) {
			printf("INFO card %s\n", name);
			return fd;
		}
		if (fd >= 0) {
			close(fd);
		}
	}
	return -1;
}

static const char *const cap_names[] = {
	[0x1] = "DUMB_BUFFER", [0x2] = "VBLANK_HIGH_CRTC", [0x3] = "DUMB_PREFERRED_DEPTH",
	[0x4] = "DUMB_PREFER_SHADOW", [0x5] = "PRIME", [0x6] = "TIMESTAMP_MONOTONIC",
	[0x7] = "ASYNC_PAGE_FLIP", [0x8] = "CURSOR_WIDTH", [0x9] = "CURSOR_HEIGHT",
	[0x10] = "ADDFB2_MODIFIERS", [0x11] = "PAGE_FLIP_TARGET", [0x12] = "CRTC_IN_VBLANK_EVENT",
	[0x13] = "SYNCOBJ", [0x14] = "SYNCOBJ_TIMELINE", [0x15] = "ATOMIC_ASYNC_PAGE_FLIP",
};

static void caps(int fd)
{
	for (unsigned i = 0; i < sizeof cap_names / sizeof cap_names[0]; i++) {
		struct cap c = {i, 0};
		int rc;
		if (cap_names[i] == NULL) {
			continue;
		}
		rc = call(fd, GET_CAP, &c);
		printf("INFO cap %s: rc %d value %llu\n", cap_names[i], rc, (unsigned long long)c.value);
	}
}

/* The client caps, each set on a fresh descriptor, and one nobody knows. */
static void client_caps(const char *path)
{
	static const char *const names[] = {"", "STEREO_3D", "UNIVERSAL_PLANES", "ATOMIC", "ASPECT_RATIO",
					    "WRITEBACK_CONNECTORS", "CURSOR_PLANE_HOTSPOT"};
	for (unsigned i = 1; i < 8; i++) {
		int fd = open_card(path);
		struct cap c = {i, 1};
		printf("SAME client cap %s: rc %d\n", i < 7 ? names[i] : "unknown(7)", call(fd, SET_CLIENT_CAP, &c));
		c = (struct cap){i, 2};
		printf("SAME client cap %s = 2: rc %d\n", i < 7 ? names[i] : "unknown(7)", call(fd, SET_CLIENT_CAP, &c));
		close(fd);
	}
}

struct objects {
	uint32_t crtcs[MAX_IDS], encoders[MAX_IDS], connectors[MAX_IDS], fbs[MAX_IDS];
	struct card_res r;
};

static void resources(int fd, struct objects *o)
{
	struct card_res r = {0};
	int rc = call(fd, GETRESOURCES, &r);
	printf("SAME resources (counts only): rc %d crtcs %u encoders %u connectors %u fbs %u\n", rc, r.count_crtcs,
	       r.count_encoders, r.count_connectors, r.count_fbs);
	printf("INFO resources: width %u..%u height %u..%u\n", r.min_width, r.max_width, r.min_height, r.max_height);
	r.count_crtcs += 2; /* room for more than there are: the real count comes back */
	r.crtc_id_ptr = (uintptr_t)o->crtcs;
	r.encoder_id_ptr = (uintptr_t)o->encoders;
	r.connector_id_ptr = (uintptr_t)o->connectors;
	r.fb_id_ptr = (uintptr_t)o->fbs;
	rc = call(fd, GETRESOURCES, &r);
	printf("SAME resources (filled): rc %d crtcs %u encoders %u connectors %u\n", rc, r.count_crtcs, r.count_encoders,
	       r.count_connectors);
	o->r = r;
	struct card_res bad = r;
	bad.crtc_id_ptr = 8;
	expect("resources into a bad address", call(fd, GETRESOURCES, &bad), -EFAULT);
	expect("resources with no structure", call(fd, GETRESOURCES, NULL), -EFAULT);
}

static void print_mode(const char *tag, const struct modeinfo *m)
{
	printf("%s mode %s %ux%u@%u clock %u flags %#x type %#x\n", tag, m->name, m->hdisplay, m->vdisplay,
	       m->vrefresh, m->clock, m->flags, m->type);
}

static void crtc(int fd, uint32_t id)
{
	struct get_crtc c = {.crtc_id = id};
	int rc = call(fd, GETCRTC, &c);
	printf("SAME crtc: rc %d fb %s x %u y %u mode_valid %u connectors %u\n", rc, set(c.fb_id), c.x, c.y,
	       c.mode_valid, c.count_connectors);
	printf("INFO crtc: gamma_size %u\n", c.gamma_size);
	c = (struct get_crtc){.crtc_id = id + 1000};
	expect("crtc of an id nobody has", call(fd, GETCRTC, &c), -ENOENT);
	c = (struct get_crtc){.crtc_id = 0};
	expect("crtc 0", call(fd, GETCRTC, &c), -ENOENT);
}

static void encoder(int fd, uint32_t id, uint32_t crtc_id)
{
	struct get_encoder e = {.encoder_id = id};
	int rc = call(fd, GETENCODER, &e);
	printf("SAME encoder: rc %d id matches %d crtc %s (the crtc %d) possible_crtcs %#x possible_clones %#x\n", rc,
	       e.encoder_id == id, set(e.crtc_id), e.crtc_id == crtc_id, e.possible_crtcs, e.possible_clones);
	printf("INFO encoder: type %u (crtc %u is %u)\n", e.encoder_type, crtc_id, e.crtc_id);
	e = (struct get_encoder){.encoder_id = crtc_id};
	expect("encoder of a crtc's id", call(fd, GETENCODER, &e), -ENOENT);
}

static void connector_modes(int fd, uint32_t id, struct get_connector *k)
{
	static struct modeinfo modes[MAX_MODES];
	uint32_t encs[MAX_IDS];
	uint32_t n = k->count_modes;
	k->count_modes = n < MAX_MODES ? n : MAX_MODES;
	k->modes_ptr = (uintptr_t)modes;
	k->count_encoders = k->count_encoders < MAX_IDS ? k->count_encoders : MAX_IDS;
	k->encoders_ptr = (uintptr_t)encs;
	k->count_props = 0;
	k->connector_id = id;
	printf("SAME connector (filled): rc %d", call(fd, GETCONNECTOR, k));
	printf(" modes>0 %d first-preferred %d encoders %u\n", k->count_modes > 0,
	       k->count_modes > 0 && (modes[0].type & 0x8u) != 0, k->count_encoders);
	for (uint32_t i = 0; i < k->count_modes && i < 4; i++) {
		print_mode("INFO connector", &modes[i]);
	}
	printf("INFO connector: %u modes\n", k->count_modes);
}

static void connector(int fd, uint32_t id, uint32_t encoder_id)
{
	struct get_connector k = {.connector_id = id};
	int rc = call(fd, GETCONNECTOR, &k);
	printf("SAME connector (counts): rc %d connection %u encoders %u modes>0 %d props>0 %d\n", rc, k.connection,
	       k.count_encoders, k.count_modes > 0, k.count_props > 0);
	printf("INFO connector: type %u type_id %u mm %ux%u subpixel %u encoder %u (of %u)\n", k.connector_type,
	       k.connector_type_id, k.mm_width, k.mm_height, k.subpixel, k.encoder_id, encoder_id);
	connector_modes(fd, id, &k);
	k = (struct get_connector){.connector_id = id, .count_modes = 1, .modes_ptr = 8};
	expect("connector modes, too little room, a bad address (nothing copied)", call(fd, GETCONNECTOR, &k), 0);
	k = (struct get_connector){.connector_id = id, .count_modes = MAX_MODES, .modes_ptr = 8};
	expect("connector modes, room enough, a bad address", call(fd, GETCONNECTOR, &k), -EFAULT);
	k = (struct get_connector){.connector_id = encoder_id};
	expect("connector of an encoder's id", call(fd, GETCONNECTOR, &k), -ENOENT);
}

static const char *type_of(uint32_t flags)
{
	uint32_t ext = flags & PROP_EXTENDED_TYPE;
	if (ext == PROP_OBJECT) {
		return "object";
	}
	if (ext == PROP_SIGNED_RANGE) {
		return "signed-range";
	}
	if (flags & PROP_RANGE) {
		return "range";
	}
	if (flags & PROP_ENUM) {
		return "enum";
	}
	if (flags & PROP_BITMASK) {
		return "bitmask";
	}
	if (flags & PROP_BLOB) {
		return "blob";
	}
	return "unknown";
}

/* One property: its name, type, flags, values or enum names. */
static void property(int fd, const char *obj, uint32_t id, uint64_t value)
{
	static uint64_t values[MAX_PROPS];
	static struct property_enum enums[MAX_PROPS];
	struct get_property p = {.prop_id = id};
	int rc = call(fd, GETPROPERTY, &p);
	printf("PROP %s %s: rc %d %s%s%s", obj, p.name, rc, type_of(p.flags), p.flags & PROP_IMMUTABLE ? " immutable" : "",
	       p.flags & PROP_ATOMIC ? " atomic" : "");
	p.count_values = p.count_values < MAX_PROPS ? p.count_values : MAX_PROPS;
	p.count_enum_blobs = p.count_enum_blobs < MAX_PROPS ? p.count_enum_blobs : MAX_PROPS;
	p.values_ptr = (uintptr_t)values;
	p.enum_blob_ptr = (uintptr_t)enums;
	(void)call(fd, GETPROPERTY, &p);
	if (p.flags & (PROP_ENUM | PROP_BITMASK)) {
		for (uint32_t i = 0; i < p.count_enum_blobs; i++) {
			printf(" %s=%llu", enums[i].name, (unsigned long long)enums[i].value);
		}
	} else if (p.flags & (PROP_RANGE | PROP_SIGNED_RANGE) || (p.flags & PROP_EXTENDED_TYPE) == PROP_SIGNED_RANGE) {
		for (uint32_t i = 0; i < p.count_values; i++) {
			printf(" %lld", (long long)values[i]);
		}
	}
	printf(" | value %s\n", (p.flags & (PROP_BLOB | PROP_EXTENDED_TYPE)) != 0 ? (value != 0 ? "set" : "0") : "");
	if ((p.flags & PROP_EXTENDED_TYPE) != PROP_OBJECT && (p.flags & PROP_BLOB) == 0) {
		printf("INFO %s %s value %llu\n", obj, p.name, (unsigned long long)value);
	}
}

static void properties(int fd, const char *obj, uint32_t id, uint32_t type)
{
	uint32_t ids[MAX_PROPS];
	uint64_t vals[MAX_PROPS];
	struct obj_props q = {.obj_id = id, .obj_type = type};
	int rc = call(fd, OBJ_GETPROPERTIES, &q);
	printf("SAME %s properties: rc %d\n", obj, rc);
	q.count_props = q.count_props < MAX_PROPS ? q.count_props : MAX_PROPS;
	q.props_ptr = (uintptr_t)ids;
	q.prop_values_ptr = (uintptr_t)vals;
	(void)call(fd, OBJ_GETPROPERTIES, &q);
	for (uint32_t i = 0; i < q.count_props; i++) {
		property(fd, obj, ids[i], vals[i]);
	}
	q = (struct obj_props){.obj_id = id, .obj_type = OBJ_ENCODER == type ? OBJ_CRTC : OBJ_ENCODER};
	expect("properties under the wrong type", call(fd, OBJ_GETPROPERTIES, &q), -ENOENT);
}

static void planes(int fd, const char *state, uint32_t crtc_id)
{
	uint32_t ids[MAX_IDS];
	static uint32_t formats[MAX_FORMATS];
	struct plane_res r = {0};
	char obj[64];
	int rc = call(fd, GETPLANERESOURCES, &r);
	printf("SAME planes %s: rc %d count %u\n", state, rc, r.count_planes);
	r.count_planes = r.count_planes < MAX_IDS ? r.count_planes : MAX_IDS;
	r.plane_id_ptr = (uintptr_t)ids;
	(void)call(fd, GETPLANERESOURCES, &r);
	for (uint32_t i = 0; i < r.count_planes; i++) {
		struct get_plane p = {.plane_id = ids[i]};
		rc = call(fd, GETPLANE, &p);
		printf("SAME plane %s %u: rc %d crtc %s (the crtc %d) fb %s possible_crtcs %#x formats>0 %d\n", state, i, rc,
		       set(p.crtc_id), p.crtc_id == crtc_id, set(p.fb_id), p.possible_crtcs, p.count_format_types > 0);
		p.count_format_types = p.count_format_types < MAX_FORMATS ? p.count_format_types : MAX_FORMATS;
		p.format_type_ptr = (uintptr_t)formats;
		(void)call(fd, GETPLANE, &p);
		printf("INFO plane %u formats:", i);
		for (uint32_t f = 0; f < p.count_format_types; f++) {
			printf(" %.4s", (const char *)&formats[f]);
		}
		printf("\n");
		snprintf(obj, sizeof obj, "plane%u(%s)", i, state);
		properties(fd, obj, ids[i], OBJ_PLANE);
	}
	struct get_plane p = {.plane_id = crtc_id};
	expect("plane of a crtc's id", call(fd, GETPLANE, &p), -ENOENT);
}

/* The connector's EDID blob, if it has one, read in two passes. */
static void edid(int fd, uint32_t connector_id)
{
	struct get_blob b = {0};
	expect("blob 0", call(fd, GETPROPBLOB, &b), -ENOENT);
	b = (struct get_blob){.blob_id = connector_id};
	expect("blob of a connector's id", call(fd, GETPROPBLOB, &b), -ENOENT);
	(void)connector_id;
}

/* ── dumb buffers and framebuffers (E2.8) ──────────────────────────────── */

static uint32_t dumb(int fd, uint32_t w, uint32_t h, uint32_t bpp, uint32_t flags, int *rc)
{
	struct create_dumb d = {.height = h, .width = w, .bpp = bpp, .flags = flags};
	*rc = call(fd, CREATE_DUMB, &d);
	return d.handle;
}

static void dumb_refusals(int fd)
{
	int rc;
	(void)dumb(fd, 0, H, 32, 0, &rc);
	expect("dumb of width 0", rc, -EINVAL);
	(void)dumb(fd, W, 0, 32, 0, &rc);
	expect("dumb of height 0", rc, -EINVAL);
	(void)dumb(fd, W, H, 0, 0, &rc);
	expect("dumb of bpp 0", rc, -EINVAL);
	(void)dumb(fd, W, H, 0xfffffffeu, 0, &rc);
	expect("dumb of a huge bpp", rc, -EINVAL);
	(void)dumb(fd, 0x80000000u, 2, 32, 0, &rc);
	expect("dumb whose line overflows", rc, -EINVAL);
	(void)dumb(fd, 0x10000u, 0x10000u, 32, 0, &rc);
	expect("dumb whose size overflows", rc, -EINVAL);
	(void)dumb(fd, W, H, 32, 1, &rc);
	printf("SAME refuse dumb with flags 1: %d\n", rc);
}

/* Written through one mapping, read back through another. */
static void dumb_mapping(int fd, uint32_t handle, uint64_t size)
{
	struct map_dumb m = {.handle = handle};
	uint32_t *p;
	int rc = call(fd, MAP_DUMB, &m);
	printf("SAME map dumb: rc %d\n", rc);
	p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (off_t)m.offset);
	printf("SAME mmap dumb: %s\n", p == MAP_FAILED ? "failed" : "ok");
	if (p == MAP_FAILED) {
		return;
	}
	for (uint32_t i = 0; i < W * H; i++) {
		p[i] = i * 2654435761u;
	}
	munmap(p, size);
	p = mmap(NULL, size, PROT_READ, MAP_SHARED, fd, (off_t)m.offset);
	uint32_t bad = 0;
	for (uint32_t i = 0; p != MAP_FAILED && i < W * H; i++) {
		bad += p[i] != i * 2654435761u;
	}
	printf("SAME dumb reads back what was written: bad %u\n", p == MAP_FAILED ? W * H : bad);
	if (p != MAP_FAILED) {
		munmap(p, size);
	}
	m = (struct map_dumb){.handle = handle + 1000};
	expect("map of a handle nobody has", call(fd, MAP_DUMB, &m), -ENOENT);
}

static struct fb_cmd2 fb_of(uint32_t handle, uint32_t pitch)
{
	return (struct fb_cmd2){.width = W, .height = H, .pixel_format = XR24, .handles = {handle}, .pitches = {pitch}};
}

static void fb_refusals(int fd, uint32_t handle, uint32_t pitch)
{
	struct fb_cmd2 r;
	r = fb_of(handle, pitch), r.flags = 8;
	expect("fb with an unknown flag", call(fd, ADDFB2, &r), -EINVAL);
	r = fb_of(handle, pitch), r.width = 0;
	expect("fb of width 0", call(fd, ADDFB2, &r), -EINVAL);
	r = fb_of(handle, pitch), r.pixel_format = 0x44434241u;
	expect("fb of an unknown format", call(fd, ADDFB2, &r), -EINVAL);
	r = fb_of(0, pitch);
	expect("fb of handle 0", call(fd, ADDFB2, &r), -EINVAL);
	r = fb_of(handle, 4);
	expect("fb whose pitch is short", call(fd, ADDFB2, &r), -EINVAL);
	r = fb_of(handle, pitch), r.modifier[0] = 1;
	expect("fb with a modifier and no flag", call(fd, ADDFB2, &r), -EINVAL);
	r = fb_of(handle, pitch), r.flags = 2, r.handles[1] = handle;
	expect("fb with a second plane XRGB8888 has not", call(fd, ADDFB2, &r), -EINVAL);
	r = fb_of(handle, pitch), r.offsets[0] = 0xffffff00u;
	expect("fb whose picture passes 4 GiB", call(fd, ADDFB2, &r), -ERANGE);
	r = fb_of(handle + 1000, pitch);
	expect("fb of a handle nobody has", call(fd, ADDFB2, &r), -ENOENT);
	r = fb_of(handle, pitch), r.offsets[0] = 4096 * 16;
	expect("fb past its buffer's end", call(fd, ADDFB2, &r), -EINVAL);
	struct fb_cmd legacy = {.width = W, .height = H, .pitch = pitch, .bpp = 32, .depth = 30, .handle = handle};
	printf("SAME refuse old fb of depth 30: %d\n", call(fd, ADDFB, &legacy));
}

static uint32_t count_fbs(int fd)
{
	struct card_res r = {0};
	(void)call(fd, GETRESOURCES, &r);
	return r.count_fbs;
}

static void framebuffers(int fd, uint32_t handle, uint32_t pitch)
{
	struct fb_cmd2 r = fb_of(handle, pitch);
	struct fb_cmd legacy = {.width = W, .height = H, .pitch = pitch, .bpp = 32, .depth = 24, .handle = handle};
	uint32_t id;
	printf("SAME fb: rc %d id %s\n", call(fd, ADDFB2, &r), set(r.fb_id));
	printf("SAME old fb: rc %d id %s\n", call(fd, ADDFB, &legacy), set(legacy.fb_id));
	printf("SAME the client's fbs: %u\n", count_fbs(fd));
	fb_refusals(fd, handle, pitch);
	id = r.fb_id;
	printf("SAME rmfb: %d\n", call(fd, RMFB, &id));
	expect("rmfb again", call(fd, RMFB, &id), -ENOENT);
	id = 0;
	expect("rmfb 0", call(fd, RMFB, &id), -ENOENT);
	id = legacy.fb_id;
	printf("SAME rmfb of the old fb: %d; the client's fbs now %u\n", call(fd, RMFB, &id), count_fbs(fd));
}

/* PRIME: out as a descriptor, back as the same handle, read through it. */
static void sharing(const char *path, int fd, uint32_t handle, uint64_t size)
{
	struct prime p = {.handle = handle, .flags = O_CLOEXEC | O_RDWR};
	int other = open_card(path);
	int rc = call(fd, PRIME_TO_FD, &p);
	off_t end = rc == 0 ? lseek(p.fd, 0, SEEK_END) : -1;
	uint32_t *q = rc == 0 ? mmap(NULL, size, PROT_READ, MAP_SHARED, p.fd, 0) : MAP_FAILED;
	printf("SAME export: rc %d size right %d map %s first word right %d\n", rc, end == (off_t)size,
	       q == MAP_FAILED ? "failed" : "ok", q != MAP_FAILED && q[1] == 2654435761u);
	if (q != MAP_FAILED) {
		munmap(q, size);
	}
	struct prime back = {.fd = p.fd};
	rc = call(fd, PRIME_TO_HANDLE, &back);
	printf("SAME import on the same open: rc %d same handle %d\n", rc, back.handle == handle);
	back = (struct prime){.fd = p.fd};
	rc = call(other, PRIME_TO_HANDLE, &back);
	printf("SAME import on another open: rc %d handle %s\n", rc, set(back.handle));
	back = (struct prime){.fd = fd};
	expect("import of a card's descriptor", call(fd, PRIME_TO_HANDLE, &back), -EINVAL);
	back = (struct prime){.fd = 9999};
	expect("import of a closed descriptor", call(fd, PRIME_TO_HANDLE, &back), -EBADF);
	p = (struct prime){.handle = handle, .flags = 0x40};
	expect("export with an unknown flag", call(fd, PRIME_TO_FD, &p), -EINVAL);
	p = (struct prime){.handle = handle + 1000};
	expect("export of a handle nobody has", call(fd, PRIME_TO_FD, &p), -ENOENT);
	close(other);
}

/* A framebuffer holds its buffer: the handle goes, the fb stays. */
static void fb_outlives_handle(int fd)
{
	int rc;
	uint32_t handle = dumb(fd, W, H, 32, 0, &rc), id;
	struct fb_cmd2 r = fb_of(handle, W * 4);
	struct pair close_it = {handle + 1000, 0};
	(void)call(fd, ADDFB2, &r);
	printf("SAME destroy dumb: %d\n", call(fd, DESTROY_DUMB, &handle));
	expect("destroy it again", call(fd, DESTROY_DUMB, &handle), -EINVAL);
	expect("gem close of a handle nobody has", call(fd, GEM_CLOSE, &close_it), -EINVAL);
	id = r.fb_id;
	printf("SAME the fb outlives its handle: fbs %u rmfb %d\n", count_fbs(fd), call(fd, RMFB, &id));
}

static void dumb_buffers(const char *path)
{
	int fd = open_card(path), rc;
	struct create_dumb d = {.height = H, .width = W, .bpp = 32};
	struct cap c = {0x1, 0};
	printf("== dumb buffers and framebuffers\n");
	(void)call(fd, GET_CAP, &c);
	printf("SAME cap DUMB_BUFFER: %llu\n", (unsigned long long)c.value);
	rc = call(fd, CREATE_DUMB, &d);
	printf("SAME dumb %ux%u: rc %d handle %s pitch %u size>=pitch*height %d\n", W, H, rc, set(d.handle), d.pitch,
	       d.size >= (uint64_t)d.pitch * H);
	printf("INFO dumb: size %llu\n", (unsigned long long)d.size);
	dumb_refusals(fd);
	dumb_mapping(fd, d.handle, d.size);
	framebuffers(fd, d.handle, d.pitch);
	sharing(path, fd, d.handle, d.size);
	fb_outlives_handle(fd);
	close(fd);
}

/* ── commits, events, master (E2.9) ────────────────────────────────────── */

/* The id of the property `name` of an object, 0 for none. */
static uint32_t prop_id(int fd, uint32_t obj, uint32_t type, const char *name)
{
	uint32_t ids[MAX_PROPS];
	uint64_t vals[MAX_PROPS];
	struct obj_props q = {(uintptr_t)ids, (uintptr_t)vals, MAX_PROPS, obj, type, 0};
	if (call(fd, OBJ_GETPROPERTIES, &q) != 0)
		return 0;
	for (uint32_t i = 0; i < q.count_props && i < MAX_PROPS; i++) {
		struct get_property p = {.prop_id = ids[i]};
		if (call(fd, GETPROPERTY, &p) == 0 && strcmp(p.name, name) == 0)
			return ids[i];
	}
	return 0;
}

/* What a commit needs to know of the card. */
struct scene {
	int fd;
	uint32_t crtc, plane, connector, fb, w, h, handle, mode_blob;
	uint32_t p_fb, p_crtc, p_src[4], p_dst[4], c_active, c_mode, c_out_fence, k_crtc;
};

/* One atomic request: up to 16 (object, property, value) triples, objects in a row. */
struct request {
	uint32_t objs[16], counts[16], props[16];
	uint64_t values[16];
	uint32_t nobjs, nprops;
};

static void add(struct request *r, uint32_t obj, uint32_t prop, uint64_t value)
{
	if (r->nobjs == 0 || r->objs[r->nobjs - 1] != obj) {
		r->objs[r->nobjs] = obj;
		r->counts[r->nobjs++] = 0;
	}
	r->counts[r->nobjs - 1]++;
	r->props[r->nprops] = prop;
	r->values[r->nprops++] = value;
}

static int commit(int fd, struct request *r, uint32_t flags, uint64_t user_data)
{
	struct atomic a = {flags, r->nobjs, (uintptr_t)r->objs, (uintptr_t)r->counts, (uintptr_t)r->props,
			   (uintptr_t)r->values, 0, user_data};
	return call(fd, ATOMIC, &a);
}

/* The plane showing `fb` on the whole mode. */
static void show(struct request *r, const struct scene *s, uint32_t fb)
{
	uint64_t src[4] = {0, 0, (uint64_t)s->w << 16, (uint64_t)s->h << 16}, dst[4] = {0, 0, s->w, s->h};
	add(r, s->plane, s->p_fb, fb);
	add(r, s->plane, s->p_crtc, s->crtc);
	for (int i = 0; i < 4; i++)
		add(r, s->plane, s->p_src[i], src[i]);
	for (int i = 0; i < 4; i++)
		add(r, s->plane, s->p_dst[i], dst[i]);
}

/* Waits up to 500 ms for an event and reads it; its type, or -1. */
static int one_event(int fd, struct vblank_event *e)
{
	struct pollfd p = {.fd = fd, .events = POLLIN};
	if (poll(&p, 1, 500) != 1)
		return -1;
	return read(fd, e, sizeof *e) == (ssize_t)sizeof *e ? (int)e->type : -2;
}

static void find_props(struct scene *s)
{
	static const char *const src[4] = {"SRC_X", "SRC_Y", "SRC_W", "SRC_H"};
	static const char *const dst[4] = {"CRTC_X", "CRTC_Y", "CRTC_W", "CRTC_H"};
	s->p_fb = prop_id(s->fd, s->plane, OBJ_PLANE, "FB_ID");
	s->p_crtc = prop_id(s->fd, s->plane, OBJ_PLANE, "CRTC_ID");
	for (int i = 0; i < 4; i++) {
		s->p_src[i] = prop_id(s->fd, s->plane, OBJ_PLANE, src[i]);
		s->p_dst[i] = prop_id(s->fd, s->plane, OBJ_PLANE, dst[i]);
	}
	s->c_active = prop_id(s->fd, s->crtc, OBJ_CRTC, "ACTIVE");
	s->c_mode = prop_id(s->fd, s->crtc, OBJ_CRTC, "MODE_ID");
	s->c_out_fence = prop_id(s->fd, s->crtc, OBJ_CRTC, "OUT_FENCE_PTR");
	s->k_crtc = prop_id(s->fd, s->connector, OBJ_CONNECTOR, "CRTC_ID");
}

/* An atomic master's view: objects, the mode showing, a framebuffer of it. */
static int set_scene(const char *path, struct scene *s)
{
	struct cap c = {2, 1};
	struct objects o;
	uint32_t planes[4];
	struct plane_res pr = {(uintptr_t)planes, 4, 0};
	struct get_crtc gc = {0};
	int rc;
	s->fd = open_card(path);
	(void)call(s->fd, SET_CLIENT_CAP, &c);
	c = (struct cap){3, 1};
	(void)call(s->fd, SET_CLIENT_CAP, &c);
	resources(s->fd, &o);
	(void)call(s->fd, GETPLANERESOURCES, &pr);
	s->crtc = o.crtcs[0], s->connector = o.connectors[0], s->plane = planes[0];
	gc.crtc_id = s->crtc;
	(void)call(s->fd, GETCRTC, &gc);
	s->w = gc.mode.hdisplay, s->h = gc.mode.vdisplay;
	find_props(s);
	struct create_dumb d = {.height = s->h, .width = s->w, .bpp = 32};
	(void)call(s->fd, CREATE_DUMB, &d);
	s->handle = d.handle;
	struct fb_cmd2 r = {.width = s->w, .height = s->h, .pixel_format = XR24, .handles = {d.handle}, .pitches = {d.pitch}};
	rc = call(s->fd, ADDFB2, &r);
	s->fb = r.fb_id;
	struct create_blob b = {(uintptr_t)&gc.mode, sizeof gc.mode, 0};
	printf("SAME scene: mode valid %u fb rc %d mode blob rc %d\n", gc.mode_valid, rc, call(s->fd, CREATEPROPBLOB, &b));
	s->mode_blob = b.blob_id;
	return gc.mode_valid ? 0 : -1;
}

static void a_flip_with_an_event(struct scene *s)
{
	struct request r = {0};
	struct vblank_event e = {0};
	struct get_crtc gc = {.crtc_id = s->crtc};
	show(&r, s, s->fb);
	printf("SAME commit test-only: %d\n", commit(s->fd, &r, A_TEST_ONLY, 0));
	printf("SAME commit with an event: %d\n", commit(s->fd, &r, A_EVENT | A_NONBLOCK, 0x1234));
	int t = one_event(s->fd, &e);
	printf("SAME the event: type %d length %u user_data %#llx crtc right %d\n", t, e.length,
	       (unsigned long long)e.user_data, e.crtc_id == s->crtc);
	(void)call(s->fd, GETCRTC, &gc);
	printf("SAME the crtc shows our fb: %d mode_valid %u\n", gc.fb_id == s->fb, gc.mode_valid);
}

static void commit_refusals(struct scene *s)
{
	struct request r = {0};
	show(&r, s, s->fb);
	expect("commit with an unknown flag", commit(s->fd, &r, 0x8000, 0), -EINVAL);
	expect("commit test-only with an event", commit(s->fd, &r, A_TEST_ONLY | A_EVENT, 0), -EINVAL);
	r = (struct request){0}, add(&r, 99999, s->p_fb, s->fb);
	expect("commit of an object nobody has", commit(s->fd, &r, A_TEST_ONLY, 0), -ENOENT);
	r = (struct request){0}, add(&r, s->crtc, s->p_fb, s->fb);
	expect("commit of a property the object has not", commit(s->fd, &r, A_TEST_ONLY, 0), -ENOENT);
	r = (struct request){0}, show(&r, s, 999999);
	printf("SAME refuse commit of an fb nobody has: %d\n", commit(s->fd, &r, A_TEST_ONLY, 0));
	r = (struct request){0}, show(&r, s, s->fb), r.values[4] = (uint64_t)(s->w + 8) << 16;
	printf("SAME refuse commit of a source past the fb: %d\n", commit(s->fd, &r, A_TEST_ONLY, 0));
	r = (struct request){0}, show(&r, s, s->fb), r.values[8] = s->w / 2;
	printf("SAME refuse commit of a plane short of the crtc: %d\n", commit(s->fd, &r, A_TEST_ONLY, 0));
	r = (struct request){0}, add(&r, s->crtc, s->c_active, 0);
	expect("commit turning off without modeset", commit(s->fd, &r, A_TEST_ONLY, 0), -EINVAL);
	r = (struct request){0}, add(&r, s->crtc, s->c_active, 2);
	expect("commit of ACTIVE 2", commit(s->fd, &r, A_TEST_ONLY | A_ALLOW_MODESET, 0), -EINVAL);
	struct atomic a = {A_TEST_ONLY, 4, 8, 8, 8, 8, 0, 0};
	expect("commit of lists at a bad address", call(s->fd, ATOMIC, &a), -EFAULT);
}

/* Off and on again, with a modeset, and the out fence of a commit. */
static void off_on_and_a_fence(struct scene *s)
{
	struct request r = {0};
	struct get_crtc gc = {.crtc_id = s->crtc};
	int32_t fence = -1;
	add(&r, s->crtc, s->c_active, 0);
	printf("SAME commit off: %d", commit(s->fd, &r, A_ALLOW_MODESET, 0));
	(void)call(s->fd, GETCRTC, &gc);
	printf(" mode_valid %u\n", gc.mode_valid);
	r = (struct request){0};
	add(&r, s->crtc, s->c_active, 1);
	add(&r, s->crtc, s->c_mode, s->mode_blob);
	add(&r, s->crtc, s->c_out_fence, (uintptr_t)&fence);
	add(&r, s->connector, s->k_crtc, s->crtc);
	show(&r, s, s->fb);
	printf("SAME commit on, with an out fence: %d fence %s", commit(s->fd, &r, A_ALLOW_MODESET, 0),
	       fence >= 0 ? "given" : "none");
	struct pollfd p = {.fd = fence, .events = POLLIN};
	printf(" signals %d\n", fence >= 0 && poll(&p, 1, 500) == 1);
	if (fence >= 0)
		close(fence);
}

static void legacy_flip_and_setcrtc(struct scene *s)
{
	struct page_flip f = {.crtc_id = s->crtc, .fb_id = s->fb, .flags = 1, .user_data = 0x77};
	struct vblank_event e = {0};
	struct get_crtc gc = {.crtc_id = s->crtc, .fb_id = s->fb, .mode_valid = 1,
			      .set_connectors_ptr = (uintptr_t)&s->connector, .count_connectors = 1};
	struct get_crtc cur = {.crtc_id = s->crtc};
	(void)call(s->fd, GETCRTC, &cur);
	gc.mode = cur.mode;
	printf("SAME page flip: %d", call(s->fd, PAGE_FLIP, &f));
	int t = one_event(s->fd, &e);
	printf(" event %d user_data %#llx\n", t, (unsigned long long)e.user_data);
	f.crtc_id = 99999;
	expect("page flip of a crtc nobody has", call(s->fd, PAGE_FLIP, &f), -ENOENT);
	printf("SAME setcrtc: %d\n", call(s->fd, SETCRTC, &gc));
}

static void masters(const char *path, struct scene *s)
{
	int other = open_card(path);
	struct request r = {0};
	struct cap c = {3, 1};
	(void)call(other, SET_CLIENT_CAP, &c);
	show(&r, s, s->fb);
	printf("SAME the second open commits: %d\n", commit(other, &r, A_TEST_ONLY, 0));
	printf("SAME the second open sets master: %d\n", call(other, SET_MASTER, NULL));
	printf("SAME the first drops master: %d; the second sets it: %d\n", call(s->fd, DROP_MASTER, NULL),
	       call(other, SET_MASTER, NULL));
	printf("SAME then the first commits: %d\n", commit(s->fd, &r, A_TEST_ONLY, 0));
	printf("SAME the second drops it, the first takes it back: %d %d\n", call(other, DROP_MASTER, NULL),
	       call(s->fd, SET_MASTER, NULL));
	close(other);
}

/* Removing the fb on show, then everyone gone: the console comes back. */
static void rmfb_and_the_console(const char *path, struct scene *s)
{
	struct get_crtc gc = {.crtc_id = s->crtc};
	uint32_t id = s->fb;
	printf("SAME rmfb of the fb on show: %d", call(s->fd, RMFB, &id));
	(void)call(s->fd, GETCRTC, &gc);
	printf(" then fb %s mode_valid %u\n", set(gc.fb_id), gc.mode_valid);
	close(s->fd);
	int fd = open_card(path);
	gc = (struct get_crtc){.crtc_id = s->crtc};
	(void)call(fd, GETCRTC, &gc);
	printf("SAME after every client closed: fb %s mode_valid %u\n", set(gc.fb_id), gc.mode_valid);
	close(fd);
}

static void commits(const char *path)
{
	struct scene s = {0};
	printf("== commits, events, master\n");
	if (set_scene(path, &s) != 0) {
		printf("SAME no mode showing: no commits tested\n");
		return;
	}
	a_flip_with_an_event(&s);
	commit_refusals(&s);
	off_on_and_a_fence(&s);
	legacy_flip_and_setcrtc(&s);
	masters(path, &s);
	rmfb_and_the_console(path, &s);
}

/* Everything an object shows, as a client in one state sees it. */
static void as_client(const char *path, const char *state, uint64_t universal, uint64_t atomic)
{
	int fd = open_card(path);
	struct objects o;
	char obj[64];
	struct cap c = {2, universal};
	if (universal != 0) {
		(void)call(fd, SET_CLIENT_CAP, &c);
	}
	c = (struct cap){3, atomic};
	if (atomic != 0) {
		(void)call(fd, SET_CLIENT_CAP, &c);
	}
	printf("== as a %s client\n", state);
	resources(fd, &o);
	snprintf(obj, sizeof obj, "crtc(%s)", state);
	properties(fd, obj, o.crtcs[0], OBJ_CRTC);
	snprintf(obj, sizeof obj, "connector(%s)", state);
	properties(fd, obj, o.connectors[0], OBJ_CONNECTOR);
	planes(fd, state, o.crtcs[0]);
	close(fd);
}

/* `kms_test hold`: shows a framebuffer of its own (black) and
 * sleeps, for a test that kills it and looks whether the console is back. */
static int hold(void)
{
	struct scene s = {0};
	struct request r = {0};
	int rc;
	if (set_scene(NULL, &s) != 0)
		return 2;
	show(&r, &s, s.fb);
	rc = commit(s.fd, &r, 0, 0);
	printf("holding the screen: commit %d\n", rc);
	fflush(stdout);
	for (;;)
		pause();
}

int main(int argc, char **argv)
{
	if (argc > 1 && strcmp(argv[1], "hold") == 0)
		return hold();
	const char *path = argc > 1 ? argv[1] : NULL;
	int fd = open_card(path);
	struct objects o;
	if (fd < 0) {
		printf("INFO no display card\n");
		return 2;
	}
	setvbuf(stdout, NULL, _IOLBF, 0);
	caps(fd);
	client_caps(path);
	resources(fd, &o);
	crtc(fd, o.crtcs[0]);
	encoder(fd, o.encoders[0], o.crtcs[0]);
	connector(fd, o.connectors[0], o.encoders[0]);
	edid(fd, o.connectors[0]);
	close(fd);
	as_client(path, "plain", 0, 0);
	as_client(path, "universal", 1, 0);
	as_client(path, "atomic", 1, 1);
	dumb_buffers(path);
	commits(path);
	printf("kms_test: %d unexpected refusal(s)\n", failures);
	return failures == 0 ? 0 : 1;
}
