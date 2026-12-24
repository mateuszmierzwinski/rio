// SPDX-License-Identifier: MIT
//
// E3.8: IPv4 multicast through the socket calls. One socket joins a group,
// sends to it and hears itself (the loop), stops hearing when the loop is
// off or the group is left, and is refused what Linux refuses. The hostile
// part hands the kernel pointers and lengths that are not what they claim.
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <netinet/in.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define GROUP "239.77.1.2"
#define OTHER "239.77.1.3"
#define PORT 47123

static struct sockaddr_in to_group(const char *group)
{
	struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(PORT)};
	inet_pton(AF_INET, group, &a.sin_addr);
	return a;
}

static struct ip_mreq request_for(const char *group)
{
	struct ip_mreq m = {0};
	inet_pton(AF_INET, group, &m.imr_multiaddr);
	return m;
}

/* bound_socket is a UDP socket on the test's port that gives up a read
 * after 300 ms, so "not heard" is an answer and not a hang. */
static int bound_socket(void)
{
	struct sockaddr_in any = {.sin_family = AF_INET, .sin_port = htons(PORT)};
	struct timeval wait = {.tv_usec = 300000};
	int s = socket(AF_INET, SOCK_DGRAM, 0);
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
	check_rc("bind", bind(s, (struct sockaddr *)&any, sizeof any), 0);
	return s;
}

/* said_and_heard sends word to the group and says whether it came back. */
static int said_and_heard(int s, const char *group, const char *word)
{
	struct sockaddr_in to = to_group(group);
	char back[32] = {0};
	if (sendto(s, word, strlen(word), 0, (struct sockaddr *)&to, sizeof to) < 0)
		return -1;
	return recv(s, back, sizeof back - 1, 0) == (ssize_t)strlen(word) && strcmp(back, word) == 0;
}

static int option(int s, int name)
{
	int v = -1;
	socklen_t len = sizeof v;
	getsockopt(s, IPPROTO_IP, name, &v, &len);
	return v;
}

static void check_membership(int s)
{
	struct ip_mreq m = request_for(GROUP);
	check_that("unjoined-not-heard", said_and_heard(s, GROUP, "one") == 0, 0);
	check_rc("join", setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof m), 0);
	check_rc("join-twice", setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof m), -EADDRINUSE);
	check_that("joined-heard", said_and_heard(s, GROUP, "two") == 1, 0);
	check_that("other-group-not-heard", said_and_heard(s, OTHER, "three") == 0, 0);
	check_rc("leave", setsockopt(s, IPPROTO_IP, IP_DROP_MEMBERSHIP, &m, sizeof m), 0);
	check_rc("leave-twice", setsockopt(s, IPPROTO_IP, IP_DROP_MEMBERSHIP, &m, sizeof m), -EADDRNOTAVAIL);
	check_that("left-not-heard", said_and_heard(s, GROUP, "four") == 0, 0);
}

static void check_options(int s)
{
	struct ip_mreq m = request_for(GROUP);
	int off = 0, on = 1, far = 255, too_far = 256;
	unsigned char byte = 7;
	check_that("ttl-starts-at-1", option(s, IP_MULTICAST_TTL) == 1, option(s, IP_MULTICAST_TTL));
	check_that("loop-starts-on", option(s, IP_MULTICAST_LOOP) == 1, option(s, IP_MULTICAST_LOOP));
	check_rc("ttl-255", setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL, &far, sizeof far), 0);
	check_that("ttl-kept", option(s, IP_MULTICAST_TTL) == 255, option(s, IP_MULTICAST_TTL));
	check_rc("ttl-256", setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL, &too_far, sizeof too_far), -EINVAL);
	check_rc("ttl-as-a-byte", setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL, &byte, 1), 0);
	check_that("ttl-byte-kept", option(s, IP_MULTICAST_TTL) == 7, option(s, IP_MULTICAST_TTL));
	setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof m);
	check_rc("loop-off", setsockopt(s, IPPROTO_IP, IP_MULTICAST_LOOP, &off, sizeof off), 0);
	check_that("loop-off-not-heard", said_and_heard(s, GROUP, "five") == 0, 0);
	check_rc("loop-on", setsockopt(s, IPPROTO_IP, IP_MULTICAST_LOOP, &on, sizeof on), 0);
	check_that("loop-on-heard", said_and_heard(s, GROUP, "six") == 1, 0);
	setsockopt(s, IPPROTO_IP, IP_DROP_MEMBERSHIP, &m, sizeof m);
}

/* check_group_req joins the way Go's x/net does, with a struct group_req. */
static void check_group_req(int s)
{
	struct group_req g = {0};
	struct sockaddr_in a = to_group(GROUP);
	a.sin_port = 0;
	memcpy(&g.gr_group, &a, sizeof a);
	check_rc("join-by-group-req", setsockopt(s, IPPROTO_IP, MCAST_JOIN_GROUP, &g, sizeof g), 0);
	check_that("group-req-heard", said_and_heard(s, GROUP, "seven") == 1, 0);
	check_rc("leave-by-group-req", setsockopt(s, IPPROTO_IP, MCAST_LEAVE_GROUP, &g, sizeof g), 0);
	check_that("group-req-left", said_and_heard(s, GROUP, "eight") == 0, 0);
	g.gr_group.ss_family = AF_INET6;
	check_that("group-req-other-family", setsockopt(s, IPPROTO_IP, MCAST_JOIN_GROUP, &g, sizeof g) == -1, errno);
}

static void check_refusals(int s)
{
	struct ip_mreq m = request_for("10.1.2.3");
	int tcp = socket(AF_INET, SOCK_STREAM, 0);
	check_rc("join-no-group", setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof m), -EINVAL);
	m = request_for(GROUP);
	check_rc("join-short", setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, 4), -EINVAL);
	check_rc("join-on-tcp", setsockopt(tcp, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof m), -EPROTO);
	inet_pton(AF_INET, "198.51.100.77", &m.imr_interface);
	check_rc("join-foreign-interface", setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof m), -ENODEV);
	close(tcp);
}

/* check_hostile gives the kernel requests that point nowhere, or into its
 * own half of the address space: each must come back EFAULT, and the socket
 * must still work after. */
static void check_hostile(int s)
{
	void *nowhere = (void *)8, *kernel = (void *)0xffffffc000200000ul;
	struct ip_mreq m = request_for(GROUP);
	struct ip_mreqn n = {.imr_multiaddr = m.imr_multiaddr}; /* what a longer request is read as */
	check_rc("join-nowhere", setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, nowhere, sizeof m), -EFAULT);
	check_rc("join-kernel", setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, kernel, sizeof m), -EFAULT);
	check_rc("leave-kernel", setsockopt(s, IPPROTO_IP, IP_DROP_MEMBERSHIP, kernel, sizeof m), -EFAULT);
	check_rc("group-req-kernel", setsockopt(s, IPPROTO_IP, MCAST_JOIN_GROUP, kernel, sizeof(struct group_req)),
		 -EFAULT);
	check_rc("ttl-kernel", setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL, kernel, 4), -EFAULT);
	check_rc("loop-kernel-byte", setsockopt(s, IPPROTO_IP, IP_MULTICAST_LOOP, kernel, 1), -EFAULT);
	check_rc("join-huge-length", setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, &n, 0x7fffffff), 0);
	check_that("still-works", said_and_heard(s, GROUP, "nine") == 1, 0);
}

/* check_close_leaves: a socket closed while a member must not leave the
 * next socket on the port hearing a group it never joined. */
static void check_close_leaves(void)
{
	struct ip_mreq m = request_for(GROUP);
	int s = bound_socket();
	setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof m);
	close(s);
	s = bound_socket();
	check_that("after-close-not-heard", said_and_heard(s, GROUP, "ten") == 0, 0);
	close(s);
}

int main(void)
{
	int s;
	check_start();
	s = bound_socket();
	check_membership(s);
	check_options(s);
	check_group_req(s);
	check_refusals(s);
	check_hostile(s);
	close(s);
	check_close_leaves();
	return check_result("multicast");
}
