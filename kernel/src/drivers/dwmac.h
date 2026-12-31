/* The board's own Ethernet: a DesignWare GMAC 5.20 on the JH7110.
 *
 * Everything the register map, the PHY and the clocks needed was measured
 * first, by `dwmac_probe` — see `CLAUDE.md` §3. The short version: the
 * dwmac4 register layout (MDIO at 0x200/0x204, version at 0x110 reading
 * 0x4152), a Motorcomm YT8531 PHY, `rgmii-id`, and the controller to bind
 * is `ethernet@16040000` because that is where the cable is.
 */
#ifndef DRIVERS_DWMAC_H
#define DRIVERS_DWMAC_H

#include <stdbool.h>
#include <stdint.h>

#include "core/ports.h"
#include "core/types.h"

struct fdt;

/* Brings up one controller and reports it as a network device.
 *
 * `sink` is where received frames are delivered; it may be installed later
 * with `dwmac_set_sink`. Returns `KERR_NODEV` when the tree has no
 * controller this driver recognises, or the reason it could not be started.
 */
int dwmac_init(const struct fdt *fdt, const struct netdev_port **port);

/* The controller in use started again over its own rings: clocks, DMA
 * reset, address and filter, the PHY and the link, the rings, the receive
 * interrupt if it was armed. What a restored kernel does (hibernation),
 * whose controller the reboot reset. KERR_NODEV when none was up. */
int dwmac_restart(const struct fdt *fdt);

/* Where received frames go. */
void dwmac_set_sink(const struct frame_sink *sink);

/* Takes whatever the controller has received and delivers it. Polled,
 * because the kernel has no interrupt for this device yet; one call drains
 * what is ready and returns how many frames it passed on. */
uint32_t dwmac_poll(void);

/* The receive side's own state — DMA status and state, the descriptor it is
 * on against the tail, ring ownership, the queue's missed and overflow
 * counts — for a transfer that stopped receiving. */
void dwmac_report(void);

/* A diagnostic, writing nothing but the PHY's extended-register address:
 * the PHY's control, status and RGMII delay registers, syscrg's GMAC1
 * clocks and the system syscon's interface select — the state U-Boot leaves
 * behind, printed so a warm and a cold bring-up can be compared. */
void dwmac_dump_bringup(void);

/* Arms the controller's receive interrupt. Without it this device is only
 * looked at when something else happens, which cannot complete a blocking
 * read: the waiting thread has no deadline, so nothing is scheduled to poll
 * on its behalf. */
void dwmac_enable_rx_interrupt(void);

/* The PLIC source this controller raises, from its own node's `interrupts`.
 * Zero when there is no device or the tree named none. */
uint32_t dwmac_irq(void);

/* The receive filter and address registers as the controller holds them. */
void dwmac_report_filter(void);

/* Logs each accepted frame's destination address. Diagnostic. */
void dwmac_trace_destinations(bool on);

/* The strict receive filter — this interface's address and broadcast — when
 * on (the default), promiscuous when off (`minikern.netpromisc`). Call it
 * before `dwmac_init`; see `set_the_receive_filter`. */
void dwmac_use_strict_filter(bool on);

/* The interface's hardware address, in place of the device tree's and of
 * what the firmware left in the registers (`minikern.mac=`). Call it before
 * `dwmac_init`, which is when the address is taken and programmed. */
void dwmac_use_address(const uint8_t mac[6]);

/* Acknowledges at the device and drains the ring; the count is how many
 * frames were delivered. */
uint32_t dwmac_handle_interrupt(void);

/* The driver's counts since boot, for `/proc/net/dwmac`. `received -
 * by_interrupt` is how many frames waited for a poll (the housekeeping beat,
 * which dynamic ticks can space a second apart): the measure of a missed or
 * late receive interrupt. `resumed` counts receive DMAs found suspended. */
struct dwmac_counters {
    uint64_t received, by_interrupt, interrupts, resumed, dropped, sent, tx_full, overlaps, tx_behind;
    /* Register snapshots at the read, for a transmitter that holds frames after
     * its DMA let them go (paused, or a full FIFO): MAC_Debug, MTL_TxQ0_Debug and
     * the two flow-control registers. */
    uint32_t mac_debug, txq_debug, tx_flow, rx_flow;
    uint32_t mbit;
    bool present;
};
void dwmac_read_counters(struct dwmac_counters *out);

/* The link, as the PHY reports it: whether it is up, and at what speed in
 * megabits. Both are what the MAC must be configured to match, so they are
 * read rather than assumed. */
bool dwmac_link_up(uint32_t *mbit, bool *full_duplex);

/* Frames sent, delivered and dropped. A driver that reports zero received
 * on a link that is up is a different problem from one that reports
 * hundreds dropped, and the counters are how the two are told apart. */
void dwmac_counters(uint64_t *sent, uint64_t *received, uint64_t *dropped);

/* Loops the MAC back on itself: every frame sent arrives on the receive
 * ring. The only way to test the rings without depending on what else is
 * on the segment — a quiet switch port and a broken receive ring look
 * identical from outside. */
void dwmac_set_loopback(bool on);

/* What the DMA channel reports, and the last transmit descriptor's
 * write-back. A frame counted as sent but whose descriptor the hardware
 * never claimed is the signature of a tail pointer that was not written. */
uint32_t dwmac_dma_status(void);
uint32_t dwmac_last_tx_status(void);

/* The MAC address the controller was given. */
void dwmac_address(uint8_t out[6]);

/* ── the other port (plan K11.1) ──────────────────────────────────────────
 *
 * The board has two controllers. `dwmac_init` takes the one with a cable
 * at boot; these drive the other beside it, whether or not anything is
 * plugged into it: it is started without waiting for a link, and
 * `dwmac_second_carrier` (asked now and then) says when a cable has come or
 * gone and sets the controller to what the PHY agreed. */

/* Starts the controller `dwmac_init` did not take. KERR_NODEV when there is
 * none, or when no boot port was taken (then there is no "other"). */
int dwmac_second_open(const struct fdt *fdt, const struct netdev_port **port);

/* Whether the second port has a link now, and at what speed. A link that
 * has just come is taken up here (the MAC told the speed, the PHY its
 * timing for it). */
bool dwmac_second_carrier(const struct fdt *fdt, uint32_t *mbit, bool *full_duplex);

/* The same for the boot's port, whose cable may leave and come back. */
bool dwmac_carrier(const struct fdt *fdt, uint32_t *mbit, bool *full_duplex);

/* What the functions of the same names without `second_` do, for it. */
void dwmac_second_set_sink(const struct frame_sink *sink);
void dwmac_second_enable_rx_interrupt(void);
uint32_t dwmac_second_irq(void);
uint32_t dwmac_second_handle_interrupt(void);
uint32_t dwmac_second_poll(void);
void dwmac_second_read_counters(struct dwmac_counters *out);
void dwmac_second_address(uint8_t out[6]);

#endif
