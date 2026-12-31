/* USB on the VisionFive 2: an XHCI controller, the VL805 behind PCIe.
 *
 * The board's VL805 has been enumerated on PCIe since the bus work and
 * ignored ever since — a device found, named in a log line and never driven.
 * This is the driver.
 *
 * **Staged deliberately, because XHCI is large and each stage is provable on
 * its own.** Bringing the controller to its running state proves the
 * register map, the rings and the DMA; reading port status proves it can see
 * what is plugged in; enumerating proves the control transfers; mass storage
 * proves bulk transfers. A driver written all at once and then debugged as
 * one thing is how a week disappears.
 */
#ifndef DRIVERS_XHCI_H
#define DRIVERS_XHCI_H

#include "core/fdt.h"
#include "core/types.h"

/* Finds the controller on PCIe, maps it and brings it to its running state:
 * reset, the device-context base array, the command ring, the event ring,
 * then `USBCMD.RS`. KERR_NOENT when there is no XHCI on the bus. */
int xhci_init(void);

/* The controller's own description of itself, for reporting: the interface
 * version, and how many ports and device slots it has. These come from
 * registers the specification fixes, so a wrong window shows up here as
 * zeroes or nonsense rather than later as a transfer that never completes. */
void xhci_describe(uint32_t *version, uint32_t *ports, uint32_t *slots);

/* The controller started again from nothing, in a kernel restored from
 * hibernation (the machine was off in between: the controller is as its
 * firmware leaves it, and every device lost its address). The devices and
 * pipes known before are forgotten, the controller reset and brought to its
 * running state as xhci_init does, and its ports reset as xhci_scan_ports
 * does; the caller then enumerates and opens pipes again (hiddev_restart). The pages the old rings, contexts and pipe
 * buffers took are not given back: a bounded loss for each hibernation.
 * KERR_NODEV when the controller was never brought up. */
int xhci_restart(void);

/* Whether the controller reached its running state. */
bool xhci_running(void);

/* Resets each port and reports what is attached. Returns how many ports have
 * a device connected. */
uint32_t xhci_scan_ports(void);


/* Whether this controller's contexts are 32 or 64 bytes, which it decides
 * and a driver must not assume. */
uint32_t xhci_context_bytes(void);


/* Prints each port register around the reset write. Diagnostic. */
void xhci_trace_ports(bool on);

/* What enumerating a device found. */
struct xhci_device {
    uint32_t port;  /* the root port it is reached through */
    uint32_t route; /* the route string: 0 on a root port, the hub's port behind one */
    uint32_t slot;
    uint32_t speed;
    uint16_t vendor;
    uint16_t product;
    uint8_t device_class;
    uint8_t max_packet0;
};

/* Devices on root ports kept, and interrupt endpoints. */
#define XHCI_DEVICES 16u
#define XHCI_PIPES 16u

/* Addresses every enabled device on a root port and reads its device
 * descriptor: a slot, its contexts, an Address Device command and control
 * transfers (at full speed, endpoint 0's packet size told to the controller
 * first). Once a boot: a second call returns the first's count. Devices are
 * numbered from 0: root ports in order, then what is behind each hub on a
 * root port (configured, ports powered and reset one by one; a low- or
 * full-speed device behind a high-speed hub through its transaction
 * translator), then what is behind the hubs found there, as deep as a route
 * string says (five hubs). A SuperSpeed hub is asked in its own words. */
uint32_t xhci_enumerate_all(void);

/* What enumerating device `device` found; KERR_NOENT past the count. */
int xhci_device_info(uint32_t device, struct xhci_device *out);

/* xhci_enumerate_all, then the first device's description. KERR_NOENT when
 * no port has an enabled device. */
int xhci_enumerate_first_port(struct xhci_device *out);

/* A control request's setup packet. */
struct xhci_setup {
    uint8_t type; /* bmRequestType: direction (bit 7: in), kind, recipient */
    uint8_t request;
    uint16_t value;
    uint16_t index;
    uint16_t length;
};

/* The hub port device `device` is on has its power taken away and, once
 * the device is seen gone, given back: the device starts again as if it
 * had been pulled out and put back, and comes as a new one. For one that
 * has stopped answering. Once for each plugging in (KERR_AGAIN after
 * that); KERR_NOENT for a device on a root port or one that is not there. */
int xhci_rest(uint32_t device);

/* One control transfer to device `device`; `data` is the kernel's (length
 * bytes, at most a page), copied to the device for an OUT request and from it
 * for an IN one. A STALL resets endpoint 0 so later requests still go.
 * Usable while the poll runs: operations on the controller take turns. */
int xhci_control(uint32_t device, const struct xhci_setup *setup, void *data);

/* A bulk endpoint of device `device` made ready: `endpoint` is its address (bit 7: IN),
 * `max_packet` its largest packet (512 at high speed, 1024 at SuperSpeed), `burst` a SuperSpeed
 * endpoint's bMaxBurst (0 otherwise). A handle from 0, or a negative error. Before the device's
 * SET_CONFIGURATION, as the xHCI specification orders it. */
int xhci_bulk_open(uint32_t device, uint8_t endpoint, uint16_t max_packet, uint8_t burst);

/* A zeroed page a device may be given the bus address of (`*phys`), for a class driver's transfers;
 * NULL when there is none. Never given back: asked for once a device. */
void *xhci_dma_page(phys_t *phys);

/* ── isochronous endpoints (sound, pictures): a packet a frame, never waited for ──
 * How many packets may be queued ahead of the controller. */
#define XHCI_ISOCH_AHEAD 64u

/* An isochronous endpoint of device `device` made ready: `endpoint` its
 * address (bit 7: IN), `max_packet` its largest packet (at most 1024),
 * `interval` the xHCI interval (a packet every 2^interval microframes:
 * `usbdesc_xhci_interval`). A handle from 0, or a negative error. Before the
 * interface's setting is selected. */
int xhci_isoch_open(uint32_t device, uint8_t endpoint, uint16_t max_packet, uint8_t interval);

/* The same for a high-speed endpoint that moves `transactions` (1 to 3)
 * packets of `max_packet` each microframe: a camera's wide settings. A
 * packet queued is then up to their product, in one page. */
int xhci_isoch_open_wide(uint32_t device, uint8_t endpoint, uint16_t max_packet, uint8_t transactions, uint8_t interval);

/* One packet queued: `length` bytes (0 to 1024) at the bus address `buffer`,
 * inside one page. It goes in the next frame the endpoint has free. Returns
 * at once: KERR_AGAIN when XHCI_ISOCH_AHEAD are waiting, KERR_NODEV for a
 * pipe that is gone. The buffer is the controller's until its packet is
 * counted by `xhci_isoch_done`. */
int xhci_isoch_queue(int pipe, phys_t buffer, uint32_t length);

/* How many of the queued packets the controller has finished with (sent,
 * or failed: nothing is retried) since this was last asked. */
uint32_t xhci_isoch_done(int pipe);

/* The endpoint stopped and the pipe given up. */
/* For an endpoint that brings data in: the packets finished since the last
 * call, oldest first, each one's bytes as the device sent them (0 for one
 * that failed or was empty) into `bytes`; how many, at most `max`. The
 * packets are in the buffers they were queued with, in the order queued. */
uint32_t xhci_isoch_received(int pipe, uint16_t *bytes, uint32_t max);

void xhci_isoch_close(int pipe);

/* Packets sent in all, frames that went by with nothing queued, packets that ended in an error. */
void xhci_isoch_counts(int pipe, uint64_t *packets, uint64_t *late, uint64_t *failed);

/* The most one bulk transfer carries: one TRB's worth, whose buffer may not cross a 64 KiB line. */
#define XHCI_BULK_MAX 65536u

/* A run of XHCI_BULK_MAX bytes of DMA memory, contiguous, aligned to its own size and zeroed: the
 * buffer for transfers of more than a page. NULL when there is no such run. */
void *xhci_dma_run(phys_t *phys);

/* One transfer on a bulk endpoint, waited for: `length` bytes (1 to XHCI_BULK_MAX) at the bus
 * address `buffer`: contiguous memory that crosses no 64 KiB line (a page from `xhci_dma_page`, or
 * any part of a run from `xhci_dma_run`). `*moved` is how many went. KERR_PIPE when the endpoint
 * stalled (the controller's side is running again on return; the device's halt is the caller's to
 * clear), KERR_IO for another failure, KERR_TIMEDOUT for no answer (two seconds at boot, thirty once
 * threads run; the transfer is then abandoned and the endpoint ready for the next). May let the kernel lock go
 * while it waits (`xhci_waits_unlocked`). */
int xhci_bulk(int pipe, phys_t buffer, uint32_t length, uint32_t *moved);

/* From here on a wait for the controller lets the kernel lock go, and operations on it are one at
 * a time. Called once threads run; before it every wait spins, as the boot needs. */
void xhci_waits_unlocked(void);

/* Whether that has been said: from then on two threads can be inside a class
 * driver at once, so one that keeps state between transfers takes turns. */
bool xhci_waits_are_unlocked(void);

/* Configures an interrupt IN endpoint of device `device` (Configure Endpoint)
 * and gives it a ring: its handle (0 and up), or an error. Nothing moves until
 * xhci_poll_start. `b_interval` is the endpoint descriptor's. KERR_INVAL for
 * an OUT or impossible endpoint or a packet over 256 bytes. */
int xhci_interrupt_open(uint32_t device, uint8_t endpoint, uint16_t max_packet, uint8_t b_interval);

/* **A bulk IN endpoint listened to as an interrupt one is** (plan K10.5: a
 * Bluetooth controller's data): transfers kept in flight, each one's bytes
 * handed to the poll's function as they come, so nothing waits for a device
 * that may say nothing for hours (a waited bulk transfer would hold the bus
 * for its thirty seconds). A transfer asks for `xhci_listen_asks` bytes; one
 * the device ends early comes shorter, and a longer one goes on in the next
 * report. KERR_INVAL as `xhci_interrupt_open`, and for a packet size that
 * does not divide what a transfer asks for (so not a high-speed endpoint's
 * 512: none is needed yet). Started as an interrupt pipe is. */
int xhci_bulk_listen_open(uint32_t device, uint8_t endpoint, uint16_t max_packet);

/* The same for an endpoint whose transfers are long (a Wi-Fi adapter's
 * frames, several to a transfer): each transfer asks for 16 KiB, which a
 * high-speed endpoint's 512-byte packets divide. A transfer ends at the
 * device's short packet, so one report is one of the device's transfers
 * unless that was a whole 16 KiB. */
int xhci_bulk_listen_open_wide(uint32_t device, uint8_t endpoint, uint16_t max_packet);

/* How many bytes each transfer of a listened-to pipe asks for: a report
 * shorter than this ended its transfer. 0 for no such pipe. */
uint32_t xhci_listen_asks(int pipe);

/* The pipe's transfers queued, for one opened **after** the poll was started
 * (a keyboard plugged in while the system runs): once its device has its
 * configuration and its protocol, never before, or the endpoint answers for
 * nothing and halts. Nothing before the poll starts: `xhci_poll_start`
 * queues every pipe there is. */
void xhci_interrupt_start(int pipe);

/* Puts transfers on every open interrupt endpoint and rings their doorbells.
 * From here on the event ring is xhci_poll's alone, so control transfers are
 * refused. KERR_NOENT when no endpoint was open (polling starts anyway). */
int xhci_poll_start(void);

/* What a completed interrupt transfer brought: `pipe` is the handle
 * xhci_interrupt_open gave. `data` is valid for the call only. */
typedef void (*xhci_report_fn)(void *ctx, uint32_t pipe, const uint8_t *data, uint32_t length);

/* Takes the events that are waiting, without waiting for any: each
 * completed interrupt transfer is handed to `fn` and queued again. An
 * endpoint that reports an error is stopped (said once and counted). How
 * many reports were handed on. Bounded per call. Under the kernel lock. */
uint32_t xhci_poll(xhci_report_fn fn, void *ctx);


/* When the first device is a hub that enumeration made ready (and before
 * polling starts): fills
 * `status` with each port's wPortStatus | wPortChange << 16 (bit 0
 * connected, 1 enabled, 9 low speed, 10 high speed). Returns the number of
 * ports, or a negative error. */
/* **Devices that come and go** (plan K10.1). One look at every root port
 * and every port of a hub on one: a device that is no longer connected is
 * dropped (`went`, then its slot given back and its pipes dead: a transfer
 * on one answers KERR_NODEV), and one that has been connected for two looks
 * running is enumerated (`came`). The numbers are the ones
 * `xhci_device_info` takes; one that went is given to the next that comes.
 * A device behind a hub goes with the hub. Returns how many came or went.
 * Called once a second or so by one thread, after `xhci_enumerate_all`. */
struct xhci_watch {
    void (*came)(uint32_t device);
    void (*went)(uint32_t device);
};

uint32_t xhci_rescan(const struct xhci_watch *w);

/* Whether that look saw something newly plugged in and left it for the next
 * look to take: the watcher then looks again soon, not after its usual wait. */
bool xhci_rescan_left_something(void);

int xhci_hub_ports(uint32_t *status, uint32_t max);

#endif
