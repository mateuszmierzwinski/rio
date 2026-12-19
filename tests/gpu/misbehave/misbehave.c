// SPDX-License-Identifier: MIT
//
// A program that a driver must survive (plan C8.6, C9.1):
//
//   misbehave forever   a compute job that never ends
//   misbehave wild      a compute job on a buffer whose memory is freed: the
//                       GPU uses addresses where nothing is mapped
//   misbehave good      neither: an honest job, to see that the GPU works
//
// Says what became of the job and after how long, and then whether an honest
// job on a new device works. Exit 0 when that one does. The same on the Linux
// oracle, whose answers are the measure.
#include <stdio.h>
#include <string.h>

#include "tests/gpu/harness/harness.h"
#include "tests/gpu/shaders/double_comp.h"
#include "tests/gpu/shaders/forever_comp.h"

#define WORDS (1u << 20)
#define WAIT_MS 100000u // longer than any driver lets a job run

struct job {
	struct gh_buffer data;
	struct gh_compute pipe;
	uint32_t push, groups;
};

static void record(struct gh_vk *ctx, VkCommandBuffer cmd, void *user)
{
	struct job *j = user;

	gh_compute_record(ctx, cmd, &j->pipe, &j->push, j->groups, 1);
}

static VkResult make(struct gh_vk *ctx, int forever, struct job *j)
{
	const struct gh_buffer *bufs[1] = {&j->data};
	VkResult r = gh_buffer_create(ctx, WORDS * 4u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &j->data);

	if (r != VK_SUCCESS)
		return r;
	for (uint32_t i = 0; i < WORDS; i++)
		((uint32_t *)j->data.map)[i] = forever ? 0 : i;
	r = gh_buffer_flush(ctx, &j->data);
	j->push = WORDS;
	j->groups = forever ? 1 : WORDS / 64u;
	if (r != VK_SUCCESS)
		return r;
	return forever ? gh_compute_create(ctx, forever_comp_spv, forever_comp_spv_size, 0, bufs, 1, &j->pipe)
		       : gh_compute_create(ctx, double_comp_spv, double_comp_spv_size, 4, bufs, 1, &j->pipe);
}

// honest runs a job that doubles numbers, and checks them.
static int honest(void)
{
	struct gh_vk ctx = {0};
	struct gh_vk_options opts = {0};
	struct job j = {0};
	VkResult r = gh_vk_open(&ctx, &opts, stdout);
	int right = 1;

	r = r != VK_SUCCESS ? r : make(&ctx, 0, &j);
	r = r != VK_SUCCESS ? r : gh_submit_once(&ctx, record, &j, WAIT_MS);
	for (uint32_t i = 0; r == VK_SUCCESS && i < WORDS; i++)
		right &= ((uint32_t *)j.data.map)[i] == 2u * i;
	printf("an honest job: %s, its result %s\n", gh_vk_result_name(r), right ? "right" : "WRONG");
	fflush(stdout);
	return r == VK_SUCCESS && right ? 0 : 1;
}

static void misbehave(int forever)
{
	struct gh_vk ctx = {0};
	struct gh_vk_options opts = {0};
	struct job j = {0};
	VkResult r = gh_vk_open(&ctx, &opts, stdout);
	double start;

	r = r != VK_SUCCESS ? r : make(&ctx, forever, &j);
	if (r != VK_SUCCESS) {
		printf("not even begun: %s\n", gh_vk_result_name(r));
		return;
	}
	if (!forever)
		gh_buffer_destroy(&ctx, &j.data);
	start = gh_now_ms();
	r = gh_submit_once(&ctx, record, &j, WAIT_MS);
	printf("the job: %s after %.1f s\n", gh_vk_result_name(r), gh_elapsed_ms(start) / 1000.0);
	if (forever && j.data.map != NULL)
		printf("the loop went round %u times\n", ((uint32_t *)j.data.map)[1]);
	r = gh_submit_once(&ctx, record, &j, 1000);
	printf("another on the same device: %s\n", gh_vk_result_name(r));
	fflush(stdout);
}

int main(int argc, char **argv)
{
	if (argc != 2 || (strcmp(argv[1], "forever") && strcmp(argv[1], "wild") && strcmp(argv[1], "good"))) {
		fprintf(stderr, "usage: misbehave forever|wild|good\n");
		return 2;
	}
	if (strcmp(argv[1], "good"))
		misbehave(!strcmp(argv[1], "forever"));
	return honest();
}
