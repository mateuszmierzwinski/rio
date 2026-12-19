// SPDX-License-Identifier: MIT
//
// B4.3: libdrm itself finds the GPU, as Mesa's loader has it do, and talks to
// it: the list of devices, what each says of itself, and its sync objects.
// Dynamic, against the libdrm.so.2 that Mesa will use
// (tools/toolchain/build_libdrm_test.sh).
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <xf86drm.h>

#include "tests/userland/check/check.h"

static void check_device(drmDevicePtr d)
{
	char **names = d->deviceinfo.platform->compatible;
	check_rc("bus-is-platform", d->bustype, DRM_BUS_PLATFORM);
	check_rc("nodes-are-primary-and-render", d->available_nodes, 1 << DRM_NODE_PRIMARY | 1 << DRM_NODE_RENDER);
	check_that("primary-node", strcmp(d->nodes[DRM_NODE_PRIMARY], "/dev/dri/card0") == 0, 0);
	check_that("render-node", strcmp(d->nodes[DRM_NODE_RENDER], "/dev/dri/renderD128") == 0, 0);
	check_that("full-name", strcmp(d->businfo.platform->fullname, "/soc/gpu@18000000") == 0, 0);
	check_that("compatible", names != NULL && names[0] != NULL && strcmp(names[0], "starfive,jh7110-gpu") == 0, 0);
	for (int i = 0; names != NULL && names[i] != NULL; i++) {
		printf("# compatible %s\n", names[i]);
	}
}

static void check_render_node(const char *path)
{
	int fd = open(path, O_RDWR | O_CLOEXEC);
	uint64_t value = 0;
	uint32_t handle = 0, first = 9;
	drmDevicePtr same = NULL;
	drmVersionPtr v = drmGetVersion(fd);
	check_that("version", v != NULL && strcmp(v->name, "powervr") == 0 && v->version_major == 1, fd);
	printf("# %s %d.%d.%d, %s\n", v->name, v->version_major, v->version_minor, v->version_patchlevel, v->desc);
	drmFreeVersion(v);
	check_rc("is-a-render-node", drmGetNodeTypeFromFd(fd), DRM_NODE_RENDER);
	check_rc("device-of-a-descriptor", drmGetDevice2(fd, 0, &same), 0);
	check_that("timelines", drmGetCap(fd, DRM_CAP_SYNCOBJ_TIMELINE, &value) == 0 && value == 1, (long)value);
	check_rc("syncobj-create", drmSyncobjCreate(fd, DRM_SYNCOBJ_CREATE_SIGNALED, &handle), 0);
	check_rc("syncobj-wait", drmSyncobjWait(fd, &handle, 1, 0, DRM_SYNCOBJ_WAIT_FLAGS_WAIT_ALL, &first), 0);
	check_rc("syncobj-destroy", drmSyncobjDestroy(fd, handle), 0);
	drmFreeDevice(&same);
	close(fd);
}

int main(void)
{
	drmDevicePtr devices[8] = {0};
	check_start();
	check_rc("count", drmGetDevices2(0, NULL, 0), 1);
	int n = drmGetDevices2(0, devices, 8);
	check_rc("devices", n, 1);
	if (n == 1) {
		check_device(devices[0]);
		check_render_node(devices[0]->nodes[DRM_NODE_RENDER]);
	}
	drmFreeDevices(devices, n > 0 ? n : 0);
	return check_result("libdrm");
}
