/* The display card's property blobs that clients make (CREATEPROPBLOB,
 * DESTROYPROPBLOB; plan E2.9): a mode for MODE_ID, mostly. Readable by every
 * client through GETPROPBLOB, as Linux's; destroyed by their maker only, and
 * with it when it closes. Declared in kernel/kmscommit.h. */
#include <stddef.h>

#include "core/errno.h"
#include "kernel/kmscommit.h"
#include "kernel/mem.h"
#include "kernel/uspace.h"

#define BLOBS_MAX 64u
#define BLOB_BYTES_MAX 65536u
#define FIRST_BLOB_ID 0x100000u /* apart from objects, properties and framebuffers */

struct blob {
    uint32_t id;
    uint32_t length;
    const struct kms_commit_client *owner;
    uint8_t *data;
};

static struct blob blobs[BLOBS_MAX];
static uint32_t next_id = FIRST_BLOB_ID;

/* drm_mode_create_blob, and the id for DESTROYPROPBLOB. */
struct create_blob {
    uint64_t data;
    uint32_t length, blob_id;
};

static struct blob *find(uint32_t id) {
    for (uint32_t i = 0; i < BLOBS_MAX; i++) {
        if (blobs[i].data != NULL && blobs[i].id == id) {
            return &blobs[i];
        }
    }
    return NULL;
}

static void forget(struct blob *b) {
    kfree(b->data);
    *b = (struct blob){0};
}

int32_t kmscommit_create_blob(struct kms_commit_client *c, void *data) {
    struct create_blob *a = data;
    struct blob *b = NULL;
    for (uint32_t i = 0; i < BLOBS_MAX && b == NULL; i++) {
        b = blobs[i].data == NULL ? &blobs[i] : NULL;
    }
    if (a->length == 0u) {
        return KERR_INVAL;
    }
    if (b == NULL || a->length > BLOB_BYTES_MAX || (b->data = kmalloc(a->length)) == NULL) {
        return KERR_NOMEM;
    }
    if (uspace_copy_in(b->data, a->data, a->length) != KERR_OK) {
        forget(b);
        return KERR_FAULT;
    }
    b->id = next_id++;
    b->length = a->length;
    b->owner = c;
    a->blob_id = b->id;
    return KERR_OK;
}

int32_t kmscommit_destroy_blob(struct kms_commit_client *c, void *data) {
    struct blob *b = find(*(const uint32_t *)data);
    if (b == NULL) {
        return KERR_INVAL;
    }
    if (b->owner != c) {
        return KERR_PERM;
    }
    forget(b);
    return KERR_OK;
}

int32_t kmscommit_blob(uint32_t id, uint64_t to, uint32_t *length) {
    const struct blob *b = find(id);
    int32_t rc = KERR_OK;
    if (b == NULL) {
        return KERR_NOENT;
    }
    if (*length == b->length) {
        rc = uspace_copy_out(to, b->data, b->length) == KERR_OK ? KERR_OK : KERR_FAULT;
    }
    *length = b->length;
    return rc;
}

int32_t kmscommit_blob_bytes(uint32_t id, void *out, uint32_t *length) {
    const struct blob *b = find(id);
    if (b == NULL) {
        return KERR_NOENT;
    }
    for (uint32_t i = 0; i < b->length && i < *length; i++) {
        ((uint8_t *)out)[i] = b->data[i];
    }
    *length = b->length;
    return KERR_OK;
}

void kmscommit_drop_blobs(const struct kms_commit_client *c) {
    for (uint32_t i = 0; i < BLOBS_MAX; i++) {
        if (blobs[i].data != NULL && blobs[i].owner == c) {
            forget(&blobs[i]);
        }
    }
}
