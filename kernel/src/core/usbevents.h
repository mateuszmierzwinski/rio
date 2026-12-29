/* usbevents — which of an xHCI controller's events is the one waited for, and
 * the others kept for whoever they are for (plan K10.1).
 *
 * The controller has one ring of events for everything: a command's
 * completion, a transfer's on any endpoint of any device, a port's change.
 * A wait for one of them meets the others. Until hot-plug the driver took
 * any transfer event as the answer to its control transfer, which is right
 * only while no other endpoint is in flight: with a mouse's reports arriving
 * it would take a report for its answer. Here a wait names what it waits
 * for (a command's completion, or a transfer's on one endpoint of one
 * slot), and what arrives meanwhile is kept, in order, for the poll. Pure. */
#ifndef MINIKERN_CORE_USBEVENTS_H
#define MINIKERN_CORE_USBEVENTS_H

#include <stdbool.h>
#include <stdint.h>

#define USBEVENTS_TRANSFER 32u /* the event types, as the controller numbers them */
#define USBEVENTS_COMMAND 33u
#define USBEVENTS_PORT 34u
#define USBEVENTS_KEPT 64u

struct usbevent {
    uint64_t parameter;
    uint32_t status;
    uint32_t control; /* type in bits 10-15, endpoint (context index) in 16-20, slot in 24-31 */
};

struct usbevents {
    struct usbevent kept[USBEVENTS_KEPT];
    uint32_t first, count;
    uint64_t lost; /* events that came with the room full */
};

/* What a wait is for: a command's completion (`slot` and `endpoint` unused),
 * or a transfer's on `endpoint` (its context index: 1 is endpoint 0) of `slot`. */
struct usbevents_wanted {
    uint32_t type;
    uint32_t slot, endpoint;
};

/* Whether `e` is what is waited for. */
bool usbevents_is(const struct usbevent *e, const struct usbevents_wanted *wanted);

/* Whether an event that is not the one waited for is somebody's to have
 * later: another endpoint's transfer, a port's change. A command's stray
 * completion is nobody's. */
bool usbevents_worth_keeping(const struct usbevent *e);

/* Keeps `e` behind the ones kept before; with no room it is counted lost. */
void usbevents_keep(struct usbevents *q, const struct usbevent *e);

/* The oldest kept event, taken; false when there is none. */
bool usbevents_take(struct usbevents *q, struct usbevent *out);

/* The oldest kept event that is what `wanted` names, taken out of its place; false when none is. */
bool usbevents_take_wanted(struct usbevents *q, const struct usbevents_wanted *wanted, struct usbevent *out);

/* Forgets what is kept (the controller was restarted, or nobody polls yet). */
void usbevents_forget(struct usbevents *q);

#endif
