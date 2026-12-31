/* A DesignWare GMAC 5.20, as the JH7110 carries it. See the header for what
 * was measured before this was written, and `CLAUDE.md` §3 for how.
 *
 * **The register layout is the dwmac4 one**, which matters more than it
 * sounds: DesignWare moved MDIO from 0x10/0x14 to 0x200/0x204 and the
 * version register from 0x20 to 0x110 between generations, and the board
 * confirmed which by answering 0x4152 at the second and zero at the first.
 * Reading the wrong one returns a plausible number, which is the whole
 * reason the probe exists.
 */
#include "drivers/dwmac.h"

#include <stddef.h>

#include "arch/riscv/mmu.h"
#include "arch/riscv/timer.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/fdt.h"
#include "drivers/crg_jh7110.h"
#include "kernel/mem.h"

/* The dwmac4 registers this driver touches. */
#define MAC_CONFIG        0x0000u
#define MAC_PACKET_FILTER 0x0008u
/* Receive-filter bits. `PR` takes everything on the wire, which is a
 * diagnostic rather than a mode to run in: it answers "is this frame not
 * arriving, or arriving and being filtered out", and those two have entirely
 * different fixes. */
#define MAC_FILTER_PR (1u << 0)
#define MAC_FILTER_PM (1u << 4) /* pass all multicast */
#define MAC_VERSION       0x0110u
#define MAC_Q0_TX_FLOW    0x0070u /* PAUSE transmit control */
#define MAC_RX_FLOW       0x0090u /* bit 0 RFE: honour received PAUSE frames */
#define MAC_DEBUG         0x0114u /* 18:17 TFCSTS (2 = pause), 16 TPESTS, 0 RPESTS */
#define MTL_TXQ0_DEBUG    0x0d08u /* 22:20 PTXQ frames in the FIFO, 4 TXQSTS, 2:1 TRCSTS, 0 TXQPAUSED */
#define MAC_MDIO_ADDR     0x0200u
#define MAC_MDIO_DATA     0x0204u
#define MAC_ADDR0_HIGH    0x0300u
/* **Address Enable, and the bit this driver was clearing.** The high half of
 * a MAC address register carries two bytes of address and, at bit 31, the
 * flag that says the filter should compare against it. Writing the address
 * as a bare 16-bit value therefore wrote a zero there and switched its own
 * address off: broadcast frames still arrived, because a broadcast is not
 * matched against an address, so DHCP worked perfectly and every **unicast**
 * reply was dropped by the controller. From outside that is a machine that
 * can get a lease and then reach nothing — no ARP reply from the gateway, no
 * DNS answer — with every counter in the stack reading zero drops, because
 * the frames never got as far as the stack. */
#define MAC_ADDR_AE       (1u << 31)
#define MAC_ADDR0_LOW     0x0304u

#define MAC_CONFIG_RE    (1u << 0)  /* receiver enable */
#define MAC_CONFIG_TE    (1u << 1)  /* transmitter enable */
#define MAC_CONFIG_DM    (1u << 13) /* full duplex */
#define MAC_CONFIG_FES   (1u << 14) /* 100 Mbit when PS is set */
#define MAC_CONFIG_PS    (1u << 15) /* port select: MII/RMII rather than GMII */
#define MAC_CONFIG_LM    (1u << 12) /* loopback: the MAC feeds itself */
#define MAC_CONFIG_ACS   (1u << 20) /* strip pad and CRC from length-field frames */
#define MAC_CONFIG_CST   (1u << 21) /* strip CRC from type-field (Ethernet II) frames */

#define MDIO_BUSY  (1u << 0)
#define MDIO_READ  (3u << 2)
#define MDIO_WRITE (1u << 2)

/* The PHY's standard registers, which every PHY has whatever the part. */
#define PHY_CONTROL 0u
#define PHY_STATUS  1u
#define PHY_ID_HIGH 2u
#define PHY_ID_LOW  3u
#define PHY_AUTONEG_ADV 4u
#define PHY_1000_CONTROL 9u

#define PHY_STATUS_LINK      (1u << 2)
#define PHY_STATUS_AUTONEG_DONE (1u << 5)
#define PHY_CONTROL_RESET    (1u << 15)
#define PHY_CONTROL_AUTONEG  (1u << 12)
#define PHY_CONTROL_RESTART  (1u << 9)

/* The DMA and queue registers, which the dwmac4 map puts above 0x1000. */
#define MTL_OPMODE        0x0c00u
#define MTL_TXQ0_OPMODE   0x0d00u
#define MTL_RXQ0_OPMODE   0x0d30u
#define DMA_BUS_MODE      0x1000u
#define DMA_SYSBUS_MODE   0x1004u
#define DMA_CH0_CONTROL   0x1100u
#define DMA_CH0_TX_CTRL   0x1104u
#define DMA_CH0_RX_CTRL   0x1108u
#define DMA_CH0_TXLIST_HI 0x1110u
#define DMA_CH0_TXLIST    0x1114u
#define DMA_CH0_RXLIST_HI 0x1118u
#define DMA_CH0_RXLIST    0x111cu
#define DMA_CH0_TXTAIL    0x1120u
#define DMA_CH0_RXTAIL    0x1128u
#define DMA_CH0_TXRINGLEN 0x112cu
#define DMA_CH0_RXRINGLEN 0x1130u
#define DMA_CH0_STATUS    0x1160u
#define DMA_DEBUG_STATUS0 0x100cu /* bits 11:8: the receive DMA's state */
#define DMA_CH0_CUR_RXDESC 0x114cu
#define MTL_RXQ0_MISSED   0x0d34u /* overflow and missed-packet counts */
#define MTL_RXQ0_DEBUG    0x0d38u /* bits 29:16 packets in the queue, 5:4 fill level */
/* DWMAC4 per-channel interrupt enable, and the bits of it this driver wants.
 * `NIE` is the master enable for the "normal" group — without it the
 * individual bits are armed and nothing is ever raised, which is the same
 * shape as the `sie` bit that left this kernel's whole PLIC path unreachable. */
#define DMA_CH0_INTR_ENA  0x1134u
#define DMA_INTR_RIE      (1u << 6)  /* a frame was received */
#define DMA_INTR_NIE      (1u << 15) /* the normal-interrupt summary */
/* Write-one-to-clear, like the SD controller's `RINTSTS`: a handler that does
 * not acknowledge at the device leaves the PLIC re-raising for ever. */
#define DMA_STATUS_RI     (1u << 6)
#define DMA_STATUS_RBU    (1u << 7)  /* receive buffer unavailable: the DMA suspended */
#define DMA_STATUS_NIS    (1u << 15)

#define DMA_BUS_MODE_SWR  (1u << 0)
/* `DMA_SYSBUS_MODE`, and the one bit that decides whether a descriptor's
 * high address word means anything.
 *
 * **EAME belongs here, and it was not the bug it was added for.** This
 * board has 8 GiB of DRAM from `0x4000_0000`, so the page allocator *can*
 * return a buffer above 4 GiB, and without enhanced addressing the
 * controller would ignore the high word and write the frame to the low 32
 * bits instead. That is worth preventing. But it was not what was wrong:
 * the rings and buffers actually came back at `0x4084_6000` and nearby,
 * inside 32 bits, which the driver now prints — and printing them is what
 * refuted the theory in the same run that tested it.
 *
 * The status bits were misread too. In this generation **bit 12** is the
 * fatal bus error; bit 10 is the early transmit interrupt. `0x405` is
 * `TI | TBU | ETI`: transmit finished, its ring is empty, and nothing is
 * wrong anywhere.
 *
 * `AAL` keeps bursts address-aligned, which the fixed-burst setting below
 * assumes. */
#define DMA_SYS_FB   (1u << 0)
#define DMA_SYS_EAME (1u << 11)
#define DMA_SYS_AAL  (1u << 12)
#define DMA_TX_START      (1u << 0)
#define DMA_RX_START      (1u << 0)
#define MTL_TXQ_ENABLE    (2u << 2)
#define MTL_TXQ_STORE_FWD (1u << 1)
#define MTL_RXQ_STORE_FWD (1u << 5)

/* A descriptor's words, as dwmac4 defines them. The fourth word carries the
 * ownership bit, which is the entire synchronisation between this driver and
 * the controller: set means the hardware owns it. */
#define DESC_OWN   (1u << 31)
#define DESC_TX_FD (1u << 29) /* first descriptor of a frame */
#define DESC_TX_LD (1u << 28) /* and last */
#define DESC_TX_IOC (1u << 31) /* in word 2: interrupt on completion */
#define DESC_RX_BUF1V (1u << 24)
#define DESC_RX_IOC   (1u << 30)
#define DESC_RX_ERROR (1u << 15)

/* Eight descriptors each way and 2 KiB a buffer.
 *
 * Eight because a ring must be a power of two for the tail pointer
 * arithmetic to wrap cleanly, and because this kernel polls: a deeper ring
 * only helps a driver that can be interrupted while the hardware runs
 * ahead. 2 KiB holds any Ethernet frame this link will carry and is what
 * `RBSZ` is set to — a buffer smaller than a frame makes the controller
 * split it across descriptors, which is a feature nobody here needs. */
#define RING 64u /* descriptors each way: 8 overflowed under a 12 MB/s netfs burst and the hardware drops silently; a 4 KiB page holds 256 */
#define BUFFER 2048u

/* One controller, and what the driver needs to remember of it.
 *
 * The board has two, and each is an instance (plan K11.1): the one the
 * network came up over at boot (`dwmac_init`) and the other port
 * (`dwmac_second_open`), whose cable may come later or never. */
struct dwmac {
    volatile uint32_t *regs;
    /* The rings' **bus** addresses, for the registers and the descriptors
     * that name them. `txd`/`rxd` below are the same memory as this kernel
     * reaches it. */
    phys_t txd_phys;
    phys_t rxd_phys;
    uint8_t mac[6];
    uint32_t phy;
    /* The PLIC source from this node's `interrupts`, kept so that the
     * composition root can register a handler without re-reading the tree. */
    uint32_t irq;
    /* Logs each accepted frame's destination address, for the one question
     * "what is the reply addressed to". Diagnostic only. */
    bool trace_dest;
    uint32_t traced;
    /* Set before probing to keep the documented-but-broken strict filter. */
    bool strict_filter;
    /* An address the operator asked for (`dwmac_use_address`), before any other. */
    uint8_t asked_mac[6];
    bool asked;
    bool present;
    bool noncoherent;
    uint32_t mbit;
    bool full_duplex;
    const struct frame_sink *sink;
    /* The rings and their buffers, in memory the controller reads and
     * writes directly. **Physically contiguous and page-aligned**, which is
     * why they come from the page allocator rather than the heap: the
     * controller is given a physical address and walks the ring itself, so
     * a ring split across pages that the heap happened to place apart would
     * have it reading whatever lies between them. */
    volatile uint32_t *txd;
    volatile uint32_t *rxd;
    uint8_t *txb;
    uint8_t *rxb;
    uint32_t tx_next;
    uint32_t rx_next;
    uint64_t sent;
    uint64_t received;
    uint64_t dropped;
    uint64_t rx_resumed; /* receive DMA found suspended (RBU) and restarted */
    uint32_t polling;    /* callers inside dwmac_poll now */
    uint64_t overlaps;   /* entries while another caller was already inside */
    uint64_t tx_full; /* frames given up because the transmit ring stayed full */
    uint64_t irqs;       /* receive interrupts handled */
    uint64_t irq_frames; /* frames those interrupts delivered; the rest came by polling */
    uint64_t tx_behind;  /* sends that found the previous frame still the controller's */
    const char *path;    /* the controller in use: what a restart wakes again */
    bool rx_irq_on;      /* the receive interrupt was armed */
    struct netdev_port port; /* how the stack sends over this controller */
};

static struct dwmac units[2];
static struct dwmac *const boot_unit = &units[0];
static struct dwmac *const second_unit = &units[1];

static uint32_t rd(struct dwmac *n, uint32_t off) {
    return n->regs[off / 4u];
}

static void wr(struct dwmac *n, uint32_t off, uint32_t value) {
    n->regs[off / 4u] = value;
}

/* One MDIO transfer.
 *
 * The clock-range field (`CR`) divides the CSR clock down to MDIO's 2.5 MHz
 * ceiling. It is left at the reset default here deliberately: the probe
 * read a PHY identifier successfully with it, so it is known to work on
 * this board, and choosing a divider from a CSR frequency this driver does
 * not measure would be a guess replacing a measurement. */
static int mdio(struct dwmac *n, uint32_t phy, uint32_t reg, uint32_t op, uint16_t *value) {
    uint32_t cmd = (phy << 21) | (reg << 16) | op | MDIO_BUSY;
    if (op == MDIO_WRITE) {
        wr(n, MAC_MDIO_DATA, *value);
    }
    wr(n, MAC_MDIO_ADDR, cmd);
    for (uint32_t i = 0; i < 100000u; i++) {
        if ((rd(n, MAC_MDIO_ADDR) & MDIO_BUSY) == 0) {
            if (op == MDIO_READ) {
                *value = (uint16_t)rd(n, MAC_MDIO_DATA);
            }
            return KERR_OK;
        }
    }
    return KERR_TIMEDOUT;
}

static int phy_read(struct dwmac *n, uint32_t reg, uint16_t *value) {
    return mdio(n, n->phy, reg, MDIO_READ, value);
}

static int phy_write(struct dwmac *n, uint32_t reg, uint16_t value) {
    return mdio(n, n->phy, reg, MDIO_WRITE, &value);
}

/* A Motorcomm PHY's extended register: its address through 0x1e, its value
 * through 0x1f. */
static uint16_t phy_read_ext(struct dwmac *n, uint16_t reg);

/* Rewrites the bits `mask` of an extended register to `value`. */
static int phy_modify_ext(struct dwmac *n, uint16_t reg, uint16_t mask, uint16_t value) {
    uint16_t now = phy_read_ext(n, reg);
    int rc = phy_write(n, 0x1eu, reg);
    return rc != KERR_OK ? rc : phy_write(n, 0x1fu, (uint16_t)((now & ~mask) | (value & mask)));
}

static uint16_t phy_read_ext(struct dwmac *n, uint16_t reg) {
    uint16_t v = 0xffffu;
    if (phy_write(n, 0x1eu, reg) == KERR_OK) {
        (void)phy_read(n, 0x1fu, &v);
    }
    return v;
}

static void dump_phy(struct dwmac *n) {
    static const uint16_t ext[] = {0xa000u, 0xa001u, 0xa003u, 0xa010u, 0xa012u};
    uint16_t v[3] = {0};
    (void)phy_read(n, 0u, &v[0]);
    (void)phy_read(n, 1u, &v[1]);
    (void)phy_read(n, 0x11u, &v[2]);
    kprintf("gmacdump: phy bmcr %04x bmsr %04x status %04x\n", v[0], v[1], v[2]);
    for (uint32_t i = 0; i < sizeof ext / sizeof ext[0]; i++) {
        kprintf("gmacdump: phy ext %04x = %04x\n", ext[i], phy_read_ext(n, ext[i]));
    }
}

/* syscrg's GMAC1 clock registers, by index. */
static void dump_gmac1_clocks(void) {
    volatile uint32_t *regs = crg_regs(CRG_SYS);
    if (regs == NULL) {
        return;
    }
    for (uint32_t i = 95u; i <= 112u; i++) {
        kprintf("gmacdump: syscrg[%u] = %08x\n", i, regs[crg_clock_offset(i) / 4u]);
    }
}

/* sys_syscon around the GMAC1 interface select (0x90). */
static void dump_syscon(void) {
    volatile uint32_t *syscon = mmu_map_device(0x13030000u, 0x1000u);
    if (syscon == NULL) {
        return;
    }
    for (uint32_t off = 0x80u; off <= 0x9cu; off += 4u) {
        kprintf("gmacdump: sys_syscon+%02x = %08x\n", off, syscon[off / 4u]);
    }
}

void dwmac_dump_bringup(void) {
    struct dwmac *n = boot_unit;
    if (!n->present) {
        return;
    }
    dump_phy(n);
    dump_gmac1_clocks();
    dump_syscon();
}

/* The lowest MDIO address that answers with an identifier.
 *
 * Searched rather than taken from the tree's `phy-handle`, because the
 * probe found the same PHY answering at **two** addresses (0 and 1) and a
 * driver that trusted one number would be right by luck. The identifier is
 * the evidence that something is there: an address with nothing on it reads
 * as all-ones or all-zeroes. */
static int find_phy(struct dwmac *n) {
    for (uint32_t at = 0; at < 32u; at++) {
        uint16_t hi = 0, lo = 0;
        n->phy = at;
        if (phy_read(n, PHY_ID_HIGH, &hi) != KERR_OK || phy_read(n, PHY_ID_LOW, &lo) != KERR_OK) {
            return KERR_TIMEDOUT;
        }
        if (hi == 0xffffu || (hi == 0 && lo == 0)) {
            continue;
        }
        kprintf("dwmac: PHY at %u, id %04x%04x\n", at, hi, lo);
        return KERR_OK;
    }
    return KERR_NODEV;
}

#define YT_CHIP_CONFIG 0xa001u
#define YT_RXC_DLY_EN (1u << 8)    /* a fixed ~2 ns receive-clock delay */
#define YT_RGMII_CONFIG1 0xa003u
#define YT_RX_DELAY_SHIFT 10u      /* bits 13:10, 150 ps a step */
#define YT_GE_TX_DELAY_MASK 0x000fu /* bits 3:0, GIGABIT transmit, 150 ps a step (7:4 is 10/100, left at reset as Linux does) */
#define YT_TX_CLK_INVERTED (1u << 14) /* transmit clock inverted; chosen per speed (phy_apply_link_timing) */
#define YT_PAD_DRIVE 0xa010u
#define YT_RX_CLK_DRIVE_SHIFT 13u  /* bits 15:13 */
#define YT_DELAY_STEP_PS 150u
#define YT_FIXED_DELAY_PS 1900u

/* A device-tree number from the PHY node, or `fallback`. */
static uint32_t phy_prop(const struct fdt *fdt, const char *path, const char *name,
                         uint32_t fallback) {
    struct fdt_prop p;
    uint64_t v = 0;
    if (path == NULL || fdt_get_prop(fdt, path, name, &p) != KERR_OK ||
        fdt_prop_cells(&p, 0, 1, &v) != KERR_OK) {
        return fallback;
    }
    return (uint32_t)v;
}

/* The node the controller's `phy-handle` names, into `out`; NULL if none. */
static const char *phy_node(const struct fdt *fdt, const char *ctrl, char *out, uint32_t cap) {
    struct fdt_prop p;
    uint64_t handle = 0;
    if (fdt_get_prop(fdt, ctrl, "phy-handle", &p) != KERR_OK ||
        fdt_prop_cells(&p, 0, 1, &handle) != KERR_OK ||
        fdt_find_phandle(fdt, (uint32_t)handle, out, cap) != KERR_OK) {
        return NULL;
    }
    return out;
}

/* The YT8531's drive-strength code for a current, from its 1.8 V table:
 * the largest step not above `microamp`. */
static uint16_t yt_drive_code(uint32_t microamp) {
    static const uint16_t table[8] = {1200, 2100, 2700, 2910, 3110, 3600, 3970, 4350};
    uint16_t code = 0;
    for (uint16_t i = 0; i < 8u; i++) {
        code = table[i] <= microamp ? i : code;
    }
    return code;
}

/* The receive-clock delay the tree asks for (`rx-internal-delay-ps`):
 * under 1.9 ns it is the fine delay alone, otherwise the fixed 2 ns path
 * plus the rest in fine steps. */
static int yt_set_rx_delay(struct dwmac *n, uint32_t ps) {
    bool fixed = ps >= YT_FIXED_DELAY_PS;
    uint16_t steps = (uint16_t)(((fixed ? ps - YT_FIXED_DELAY_PS : ps) + YT_DELAY_STEP_PS / 2u) /
                                YT_DELAY_STEP_PS);
    int rc = phy_modify_ext(n, YT_CHIP_CONFIG, YT_RXC_DLY_EN, fixed ? YT_RXC_DLY_EN : 0);
    if (steps > 0xfu) {
        steps = 0xfu;
    }
    return rc != KERR_OK ? rc
                         : phy_modify_ext(n, YT_RGMII_CONFIG1, (uint16_t)(0xfu << YT_RX_DELAY_SHIFT),
                                          (uint16_t)(steps << YT_RX_DELAY_SHIFT));
}

/* **The PHY's RGMII timing, from the tree — what U-Boot used to do for us.**
 *
 * Out of reset the YT8531 adds a fixed ~2 ns to the receive clock; this
 * board's GMAC1 wiring wants 300 ps (`rx-internal-delay-ps`). A netboot
 * never noticed, because U-Boot had programmed the PHY before the kernel
 * ran; booting from the SD card with U-Boot's network untouched, the
 * controller received **nothing** — 3 DHCP requests sent, 0 frames in,
 * the receive DMA idle with every buffer free. Measured warm against cold
 * (`minikern.gmacdump`): 0xa001 8020/8120, 0xa003 08f0/00f1, 0xa010
 * cbff/6bff. The gigabit transmit delay is left at its reset value, as
 * U-Boot leaves it. Applied before the PHY's reset, which keeps them. */
static void phy_apply_tree_timing(struct dwmac *n, const struct fdt *fdt, const char *ctrl) {
    char path[128];
    const char *node = phy_node(fdt, ctrl, path, sizeof path);
    if (node == NULL || phy_prop(fdt, node, "rx-internal-delay-ps", ~0u) == ~0u) {
        return; /* nothing asked for: the PHY keeps whatever it has */
    }
    (void)yt_set_rx_delay(n, phy_prop(fdt, node, "rx-internal-delay-ps", 0));
    (void)phy_modify_ext(n, YT_RGMII_CONFIG1, YT_GE_TX_DELAY_MASK,
                         (uint16_t)(phy_prop(fdt, node, "tx-internal-delay-ps", 0) /
                                    YT_DELAY_STEP_PS));
    (void)phy_modify_ext(n, YT_PAD_DRIVE, (uint16_t)(0x7u << YT_RX_CLK_DRIVE_SHIFT),
                         (uint16_t)(yt_drive_code(phy_prop(fdt, node,
                                                           "motorcomm,rx-clk-drv-microamp", 0))
                                    << YT_RX_CLK_DRIVE_SHIFT));
    kprintf("dwmac: PHY timing from the tree: rx delay %u ps, tx delay %u ps\n",
            phy_prop(fdt, node, "rx-internal-delay-ps", 0),
            phy_prop(fdt, node, "tx-internal-delay-ps", 0));
}

/* Whether the node has the (valueless) property `name`. */
static bool phy_flag(const struct fdt *fdt, const char *path, const char *name) {
    struct fdt_prop p;
    return path != NULL && fdt_get_prop(fdt, path, name, &p) == KERR_OK;
}

/* The tree's flag for an inverted transmit clock at `mbit`. */
static const char *yt_tx_inversion_flag(uint32_t mbit) {
    return mbit == 1000u  ? "motorcomm,tx-clk-1000-inverted"
           : mbit == 100u ? "motorcomm,tx-clk-100-inverted"
                          : "motorcomm,tx-clk-10-inverted";
}

/* **The transmit clock's polarity, which only the negotiated speed decides.**
 *
 * The VF2 v1.3B tree asks GMAC1's YT8531 for an inverted transmit clock at
 * 100 Mbit (`motorcomm,tx-clk-100-inverted`) and a plain one at gigabit.
 * Left plain, a 100 Mbit link came up and lost ~95 % of frames both ways
 * (behind the Purple TestBed Bridge's 10/100 port, 2026-12-15: DHCP sent 3,
 * received 0) while every gigabit port worked. As Linux's
 * `yt8531_link_change_notify`: only when the tree sets
 * `motorcomm,tx-clk-adj-enabled`, and bit 14 is written either way, so a
 * polarity the firmware left behind does not survive. Called once the link
 * is up, since the speed is not known before. */
static void phy_apply_link_timing(struct dwmac *n, const struct fdt *fdt, const char *ctrl) {
    char path[128];
    const char *node = phy_node(fdt, ctrl, path, sizeof path);
    if (!phy_flag(fdt, node, "motorcomm,tx-clk-adj-enabled")) {
        kprintf("dwmac: the tree leaves the transmit clock's polarity alone\n");
        return;
    }
    bool inverted = phy_flag(fdt, node, yt_tx_inversion_flag(n->mbit));
    int rc = phy_modify_ext(n, YT_RGMII_CONFIG1, (uint16_t)YT_TX_CLK_INVERTED,
                            inverted ? (uint16_t)YT_TX_CLK_INVERTED : 0u);
    kprintf("dwmac: transmit clock %s at %u Mbit, as the tree asks (rc %d)\n",
            inverted ? "inverted" : "not inverted", n->mbit, rc);
}

/* Resets the PHY and lets it negotiate.
 *
 * **Reset, then wait for the reset bit to clear itself**, which is the
 * part a driver skips and pays for: the bit is self-clearing and the PHY
 * ignores everything written while it is set, so configuring a PHY that is
 * still resetting writes into nothing. The bound is generous because a PHY
 * reset is milliseconds and this runs once. */
static int phy_reset(struct dwmac *n) {
    uint16_t control = 0;
    int rc = phy_write(n, PHY_CONTROL, PHY_CONTROL_RESET);
    if (rc != KERR_OK) {
        return rc;
    }
    for (uint32_t i = 0; i < 1000000u; i++) {
        rc = phy_read(n, PHY_CONTROL, &control);
        if (rc != KERR_OK) {
            return rc;
        }
        if ((control & PHY_CONTROL_RESET) == 0) {
            return phy_write(n, PHY_CONTROL, PHY_CONTROL_AUTONEG | PHY_CONTROL_RESTART);
        }
    }
    return KERR_TIMEDOUT;
}

/* How long a link is waited for when the card is brought up: agreeing a
 * speed takes two to three seconds with a cable in. With none the wait was
 * bounded only by a count of reads, and a board that is on Wi-Fi alone
 * (plan K10.6) is not to stand at its start for that. */
#define LINK_WAIT_NS 6000000000ull

/* The speed and duplex the PHY agreed with its partner, into the unit.
 * Standard register 10 says whether gigabit was agreed, and registers 5/4
 * the rest: read in that order so the fastest agreement wins. */
static void take_what_was_agreed(struct dwmac *n) {
    uint16_t gig = 0, partner = 0;
    n->mbit = 10u;
    n->full_duplex = false;
    if (phy_read(n, 10u, &gig) == KERR_OK && (gig & 0x0800u) != 0) {
        n->mbit = 1000u;
        n->full_duplex = true;
    } else if (phy_read(n, 5u, &partner) == KERR_OK) {
        n->mbit = (partner & 0x0180u) != 0 ? 100u : 10u;
        n->full_duplex = (partner & 0x0140u) != 0;
    }
}

/* Waits for the link, and reports what it came up as.
 *
 * **The link status bit is latching-low on every PHY**: it reads zero once
 * after a link has been lost, and reading it again gives the current state.
 * So it is read twice before being believed, which is the difference
 * between "the cable is out" and "the cable was out at some point since I
 * last asked".
 *
 * Speed comes from the PHY rather than being assumed, because the MAC has
 * to be told the same thing — a MAC configured for a gigabit link that
 * negotiated a hundred megabits sends at the wrong rate and nothing
 * arrives. */
static int wait_for_link(struct dwmac *n) {
    uint64_t until = timer_ns() + LINK_WAIT_NS;
    for (uint32_t i = 0; i < 2000000u && timer_ns() < until; i++) {
        uint16_t status = 0;
        if (phy_read(n, PHY_STATUS, &status) != KERR_OK) {
            return KERR_TIMEDOUT;
        }
        if (phy_read(n, PHY_STATUS, &status) != KERR_OK) {
            return KERR_TIMEDOUT;
        }
        if ((status & PHY_STATUS_LINK) != 0 && (status & PHY_STATUS_AUTONEG_DONE) != 0) {
            take_what_was_agreed(n);
            return KERR_OK;
        }
    }
    return KERR_TIMEDOUT;
}

/* Tells the MAC what the PHY agreed to.
 *
 * `PS` and `FES` together name the speed: a gigabit link clears `PS`
 * (GMII), while 10 and 100 set it and are told apart by `FES`. Getting this
 * wrong does not fail loudly — the MAC runs at a rate the PHY is not using
 * and every frame is lost.
 *
 * **The CRC is stripped** (`CST`, `ACS`). Left on, a received length counts
 * the 4-byte FCS, so a full-size frame reads as 1518 bytes and the stack
 * drops it as malformed: small replies worked and every bulk TCP transfer
 * stalled, which is how netfs found it. */
static void configure_mac(struct dwmac *n) {
    uint32_t cfg = rd(n, MAC_CONFIG);
    cfg &= ~(MAC_CONFIG_PS | MAC_CONFIG_FES | MAC_CONFIG_DM);
    if (n->mbit != 1000u) {
        cfg |= MAC_CONFIG_PS;
        cfg |= n->mbit == 100u ? MAC_CONFIG_FES : 0u;
    }
    cfg |= n->full_duplex ? MAC_CONFIG_DM : 0u;
    cfg |= MAC_CONFIG_CST | MAC_CONFIG_ACS;
    wr(n, MAC_CONFIG, cfg);
}

/* The MAC address: the one the tree gives, or the one already in the
 * controller's registers.
 *
 * The firmware programmed those registers while it was using the device for
 * its own DHCP, so they hold the board's real address — and taking it from
 * there rather than inventing one means this kernel appears on the network
 * as the same machine U-Boot did. A made-up address would work and would be
 * a different host every boot. */
/* The receive filter, set deliberately.
 *
 * It was never written at all, so it held whatever the firmware left — which
 * is not a default, it is the previous program's state. Zero is what this
 * driver wants: match unicast against the address registers, accept
 * broadcast, drop the rest. Written explicitly so that the next person
 * reading this knows it was chosen. */
/* **Match unicast against our address, accept broadcast, drop the rest**
 * (filter 0) — strict, as the controller is documented to do it.
 *
 * It accepted no unicast at all for months, with registers that read back
 * byte-identical to a working run, and the board ran promiscuous (`PR`) as
 * the workaround. The cause was the order of the address writes: the
 * address registers are carried into the receive clock domain **when the
 * low word is written**, and this driver wrote the low word first, so the
 * high half — and `AE`, the bit that enables the match — never reached the
 * side that filters (see `program_the_address`). `minikern.netpromisc`
 * puts promiscuous mode back, for a capture of other hosts' traffic. */
/* **Multicast passes**: IPv6 neighbour discovery arrives at a group address
 * (33:33:ff:…), and the stack — which knows its groups — decides. */
static void set_the_receive_filter(struct dwmac *n) {
    wr(n, MAC_PACKET_FILTER, n->strict_filter ? MAC_FILTER_PM : MAC_FILTER_PR);
}

/* Programs the address this driver decided on, with the enable bit.
 *
 * **Unconditionally, whichever source the address came from.** It used to be
 * written only when the tree carried a `local-mac-address`, on the reasoning
 * that an address read back *from* the registers is already in them — which
 * is true of the address and false of `AE`, the bit beside it that says the
 * filter should use it. So on a board whose tree names no address, the
 * enable bit stayed as the firmware left it and nothing in this driver ever
 * set it. Writing both registers in one place is what makes the two paths
 * impossible to tell apart, which is the only way this stays fixed. */
static void program_the_address(struct dwmac *n) {
    /* **High word first.** The low word's write is what synchronises both
     * into the receive clock domain; written the other way round, the
     * filter matched against a high half it never received. */
    wr(n, MAC_ADDR0_HIGH, (uint32_t)n->mac[4] | ((uint32_t)n->mac[5] << 8) | MAC_ADDR_AE);
    wr(n, MAC_ADDR0_LOW, (uint32_t)n->mac[0] | ((uint32_t)n->mac[1] << 8) |
                          ((uint32_t)n->mac[2] << 16) | ((uint32_t)n->mac[3] << 24));
}

static void take_address(struct dwmac *n, const struct fdt *fdt, const char *path) {
    struct fdt_prop p;
    uint32_t high = rd(n, MAC_ADDR0_HIGH);
    uint32_t low = rd(n, MAC_ADDR0_LOW);
    set_the_receive_filter(n);
    if (n->asked) {
        for (uint32_t i = 0; i < 6u; i++) {
            n->mac[i] = n->asked_mac[i];
        }
    } else if (fdt_get_prop(fdt, path, "local-mac-address", &p) == KERR_OK && p.len == 6u) {
        for (uint32_t i = 0; i < 6u; i++) {
            n->mac[i] = p.value[i];
        }
    } else {
        n->mac[0] = (uint8_t)low;
        n->mac[1] = (uint8_t)(low >> 8);
        n->mac[2] = (uint8_t)(low >> 16);
        n->mac[3] = (uint8_t)(low >> 24);
        n->mac[4] = (uint8_t)high;
        n->mac[5] = (uint8_t)(high >> 8);
    }
    program_the_address(n);
    kprintf("dwmac: %s, version %08x, address %02x:%02x:%02x:%02x:%02x:%02x\n", path,
            rd(n, MAC_VERSION), n->mac[0], n->mac[1], n->mac[2], n->mac[3], n->mac[4], n->mac[5]);
}

static void unit_address(struct dwmac *n, uint8_t out[6]) {
    for (uint32_t i = 0; i < 6u; i++) {
        out[i] = n->mac[i];
    }
}

bool dwmac_link_up(uint32_t *mbit, bool *full_duplex) {
    struct dwmac *n = boot_unit;
    if (!n->present) {
        return false;
    }
    *mbit = n->mbit;
    *full_duplex = n->full_duplex;
    return n->mbit != 0;
}

static void unit_set_sink(struct dwmac *n, const struct frame_sink *sink) {
    n->sink = sink;
}

/* ── the descriptor rings ────────────────────────────────────────────── */

/* One receive descriptor, handed back to the controller.
 *
 * The buffer address goes in first and the ownership bit **last**, because
 * the controller may act on the descriptor the instant it sees that bit: a
 * descriptor published before its address was written is one the hardware
 * fills at whatever address happened to be there. This is the same
 * publish-last rule the page tables follow, for the same reason. */
static void rx_publish(struct dwmac *n, uint32_t i) {
    volatile uint32_t *d = n->rxd + i * 4u;
    /* The bus address of this slot's buffer. `n->rxb` is where the kernel
     * reaches it; the controller needs where it physically is. */
    phys_t buf = mmu_virt_to_phys(n->rxb + i * BUFFER);
    d[0] = (uint32_t)buf;
    d[1] = (uint32_t)(buf >> 32);
    d[2] = 0;
    /* **The ownership bit last, and fenced.** The controller may act on a
     * descriptor the instant it sees that bit, so one published before its
     * address was written is one the hardware fills at whatever address
     * happened to be there. `fence w, w` is the idiom `virtio.c` uses for
     * the same ordering problem against the same kind of reader. */
    __asm__ volatile("fence w, w" : : : "memory");
    d[3] = DESC_OWN | DESC_RX_BUF1V | DESC_RX_IOC;
}

/* The rings, and the DMA engine told where they are.
 *
 * `DMA_BUS_MODE_SWR` first: a software reset leaves every DMA register at
 * its default, which is the only state this driver knows how to build on —
 * the firmware has been using this controller for its own network and its
 * settings are not ours to inherit. The reset is self-clearing and is
 * waited for, because writing the ring addresses into a block that is still
 * resetting writes them nowhere. */
/* The rings' descriptors cleared, the receive buffers given to the DMA, and
 * the DMA told where they are and started: over memory `rings_up` took,
 * once at the start and again at a restart. */
static void program_rings(struct dwmac *n) {
    for (uint32_t i = 0; i < RING * 4u; i++) {
        n->txd[i] = 0;
        n->rxd[i] = 0;
    }
    for (uint32_t i = 0; i < RING; i++) {
        rx_publish(n, i);
    }
    n->tx_next = 0;
    n->rx_next = 0;
    wr(n, DMA_SYSBUS_MODE, rd(n, DMA_SYSBUS_MODE) | DMA_SYS_EAME | DMA_SYS_AAL | DMA_SYS_FB);
    wr(n, MTL_TXQ0_OPMODE, MTL_TXQ_ENABLE | MTL_TXQ_STORE_FWD);
    wr(n, MTL_RXQ0_OPMODE, MTL_RXQ_STORE_FWD);
    wr(n, DMA_CH0_TXLIST_HI, (uint32_t)((uint64_t)n->txd_phys >> 32));
    wr(n, DMA_CH0_TXLIST, (uint32_t)n->txd_phys);
    wr(n, DMA_CH0_RXLIST_HI, (uint32_t)((uint64_t)n->rxd_phys >> 32));
    wr(n, DMA_CH0_RXLIST, (uint32_t)n->rxd_phys);
    wr(n, DMA_CH0_TXRINGLEN, RING - 1u);
    wr(n, DMA_CH0_RXRINGLEN, RING - 1u);
    wr(n, DMA_CH0_RX_CTRL, (BUFFER << 1) | DMA_RX_START);
    wr(n, DMA_CH0_TX_CTRL, rd(n, DMA_CH0_TX_CTRL) | DMA_TX_START);
    wr(n, DMA_CH0_RXTAIL, (uint32_t)(n->rxd_phys + RING * 16u));
    wr(n, MAC_CONFIG, rd(n, MAC_CONFIG) | MAC_CONFIG_TE | MAC_CONFIG_RE);
}

static int rings_up(struct dwmac *n) {
    phys_t txd = 0, rxd = 0, txb = 0, rxb = 0;
    int rc = mem_alloc_pages(1, 1, &txd);
    rc = rc != KERR_OK ? rc : mem_alloc_pages(1, 1, &rxd);
    rc = rc != KERR_OK ? rc : mem_alloc_pages((RING * BUFFER + 4095u) / 4096u, 1, &txb);
    rc = rc != KERR_OK ? rc : mem_alloc_pages((RING * BUFFER + 4095u) / 4096u, 1, &rxb);
    if (rc != KERR_OK) {
        return rc;
    }
    n->txd_phys = txd;
    n->rxd_phys = rxd;
    n->txd = (volatile uint32_t *)mmu_phys_to_virt(txd);
    n->rxd = (volatile uint32_t *)mmu_phys_to_virt(rxd);
    n->txb = (uint8_t *)mmu_phys_to_virt(txb);
    n->rxb = (uint8_t *)mmu_phys_to_virt(rxb);
    kprintf("dwmac: rings at %llx/%llx, buffers at %llx/%llx\n", (unsigned long long)txd,
            (unsigned long long)rxd, (unsigned long long)txb, (unsigned long long)rxb);
    program_rings(n);
    return KERR_OK;
}

/* How long a full ring is waited on before a frame is given up: eight
 * full-size frames leave in under 100 us at a gigabit, so this is several
 * rings' worth. A frame dropped here costs the sender a retransmit timeout,
 * which is a second, not microseconds. */
#define TX_WAIT_SPINS 200000u

/* Whether the descriptor at d is the driver's (the controller has sent it),
 * waiting a bounded while for it to become so. */
static bool slot_frees(volatile uint32_t *d) {
    for (uint32_t i = 0; i < TX_WAIT_SPINS; i++) {
        if ((d[3] & DESC_OWN) == 0) {
            return true;
        }
    }
    return false;
}

/* **Whether the transmitter is keeping up**: a send that finds the frame
 * before it still owned by the controller. A ping reply goes out one frame at
 * a time, ~250 ms apart, so a previous frame still pending means the DMA is
 * holding frames — the question behind replies that reached the LAN in bursts
 * a second late (docs/STABILITY.md K2). */
static void note_if_tx_is_behind(struct dwmac *n) {
    uint32_t prev = (n->tx_next + RING - 1u) % RING;
    if (n->sent != 0 && (n->txd[prev * 4u + 3u] & DESC_OWN) != 0) {
        n->tx_behind++;
    }
}

static int dwmac_send(void *self, const uint8_t *frame, uint32_t len) {
    struct dwmac *n = self;
    volatile uint32_t *d;
    uint8_t *buf;
    if (!n->present || len == 0 || len > BUFFER) {
        return KERR_INVAL;
    }
    note_if_tx_is_behind(n);
    d = n->txd + n->tx_next * 4u;
    if (!slot_frees(d)) {
        n->tx_full++;
        return KERR_AGAIN; /* the controller still has this one */
    }
    buf = n->txb + n->tx_next * BUFFER;
    for (uint32_t i = 0; i < len; i++) {
        buf[i] = frame[i];
    }
    {
        /* **The address the device will fetch from.** A kernel pointer here
         * is a DMA to whatever that number happens to be physically, which
         * while the kernel was identity-mapped was the right page by
         * accident. */
        uint64_t bus = (uint64_t)mmu_virt_to_phys(buf);
        d[0] = (uint32_t)bus;
        d[1] = (uint32_t)(bus >> 32);
    }
    d[2] = DESC_TX_IOC | len;
    __asm__ volatile("fence w, w" : : : "memory");
    d[3] = DESC_OWN | DESC_TX_FD | DESC_TX_LD | len;
    n->tx_next = (n->tx_next + 1u) % RING;
    /* The tail tells the controller how far it may walk. Writing it is what
     * starts the transfer — a descriptor published without moving the tail
     * sits there for ever, which is the commonest way a dwmac driver
     * appears to do nothing at all. */
    wr(n, DMA_CH0_TXTAIL, (uint32_t)(n->txd_phys + n->tx_next * 16u));
    n->sent++;
    return KERR_OK;
}


/* Arms the receive interrupt, and says whether the tree gave us one.
 *
 * **Why this device needs it and the others did not.** Everything here was
 * polled from the housekeeping beat, which is enough for DHCP — a boot-time
 * exchange with a hart that has work to do anyway. It is not enough for a
 * blocking `recvfrom`: the waiting thread has no deadline, so under dynamic
 * ticks nothing is scheduled to fire, nothing polls the device, and the
 * reply sits in the ring while the only thread that wants it waits for
 * ever. The deadlock detector catches it, which is how it was found, and the
 * fix is not a shorter poll interval — a device that is only looked at when
 * something else happens cannot complete a wait that nothing else will end.
 */
static void unit_enable_rx_interrupt(struct dwmac *n) {
    if (!n->present) {
        return;
    }
    wr(n, DMA_CH0_INTR_ENA, DMA_INTR_RIE | DMA_INTR_NIE);
    n->rx_irq_on = true;
}

/* Takes every frame on the wire, for one question only.
 *
 * The board received the two broadcast DHCP replies and nothing else — no
 * ARP reply from the gateway, no DNS reply — and both of those are
 * **unicast** to this interface's address. So either they are not arriving
 * or the address filter is not matching them, and until that is settled
 * every other theory is guesswork. `MAC_PACKET_FILTER` was defined in this
 * driver and never written once, which is how a filter nobody configured
 * came to be the suspect. */
/* **What the filter is actually matching against**, read back rather than
 * assumed.
 *
 * Printed unconditionally, which is the whole point: it was first written
 * inside the promiscuous-mode diagnostic, so it only ever ran in the case
 * that *worked* — three board runs were spent reasoning about whether the
 * address and its enable bit were right in the failing case without ever
 * once printing them there. A diagnostic that only runs on the good path
 * answers the question nobody is asking. */
void dwmac_use_strict_filter(bool on) {
    struct dwmac *n = boot_unit;
    n->strict_filter = on;
}

void dwmac_use_address(const uint8_t mac[6]) {
    struct dwmac *n = boot_unit;
    for (uint32_t i = 0; i < 6u; i++) {
        n->asked_mac[i] = mac[i];
    }
    n->asked = true;
}

void dwmac_trace_destinations(bool on) {
    struct dwmac *n = boot_unit;
    n->trace_dest = on;
}

void dwmac_report_filter(void) {
    struct dwmac *n = boot_unit;
    if (!n->present) {
        return;
    }
    kprintf("dwmac: filter %08x, addr %08x/%08x, ours %02x:%02x:%02x:%02x:%02x:%02x\n",
            rd(n, MAC_PACKET_FILTER), rd(n, MAC_ADDR0_HIGH), rd(n, MAC_ADDR0_LOW), n->mac[0],
            n->mac[1], n->mac[2], n->mac[3], n->mac[4], n->mac[5]);
}

static uint32_t unit_irq(struct dwmac *n) {
    return n->present ? n->irq : 0u;
}

static uint32_t unit_poll(struct dwmac *n);

/* Acknowledges at the device and drains the ring. Returns how many frames
 * were delivered, so a handler that fires with nothing to show says so. */
static uint32_t unit_handle_interrupt(struct dwmac *n) {
    uint32_t status;
    if (!n->present) {
        return 0;
    }
    status = rd(n, DMA_CH0_STATUS);
    /* **Acknowledged before the ring is drained**, and only the bits that
     * were set: writing the register wholesale would clear causes this
     * driver does not handle and has not looked at. */
    wr(n, DMA_CH0_STATUS, status & (DMA_STATUS_RI | DMA_STATUS_NIS));
    {
        uint32_t delivered = unit_poll(n);
        n->irqs++;
        n->irq_frames += delivered;
        return delivered;
    }
}

static void unit_read_counters(struct dwmac *n, struct dwmac_counters *out) {
    *out = (struct dwmac_counters){
        .received = n->received,
        .by_interrupt = n->irq_frames,
        .interrupts = n->irqs,
        .resumed = n->rx_resumed,
        .dropped = n->dropped,
        .sent = n->sent,
        .tx_full = n->tx_full,
        .overlaps = n->overlaps,
        .tx_behind = n->tx_behind,
        .mac_debug = n->present ? rd(n, MAC_DEBUG) : 0u,
        .txq_debug = n->present ? rd(n, MTL_TXQ0_DEBUG) : 0u,
        .tx_flow = n->present ? rd(n, MAC_Q0_TX_FLOW) : 0u,
        .rx_flow = n->present ? rd(n, MAC_RX_FLOW) : 0u,
        .mbit = n->mbit,
        .present = n->present,
    };
}

/* Restarts a receive DMA that suspended for want of a descriptor.
 *
 * **It suspends with the ring full of free descriptors.** The DMA uses
 * those before the tail, and the tail is written just past the descriptor
 * the driver last handed back — so when the driver has caught up entirely,
 * the tail lands exactly where the DMA is waiting, current equals tail,
 * and it reads that as none available (measured: status RBU, state 4,
 * current = tail = slot 22, 63 of 64 owned by the controller, 28 frames
 * overflowed in the queue). Nothing more arrives, so nothing makes the
 * driver write the tail again: the board stopped receiving for good, 1 boot
 * in 8. Linux gets out of it because the RBU interrupt runs its refill;
 * here the poll checks for it. The tail goes one slot behind the driver,
 * off the DMA's position, and writing it resumes the DMA. */
static void resume_if_suspended(struct dwmac *n) {
    if ((rd(n, DMA_CH0_STATUS) & DMA_STATUS_RBU) == 0) {
        return;
    }
    wr(n, DMA_CH0_STATUS, DMA_STATUS_RBU); /* write-one-to-clear */
    wr(n, DMA_CH0_RXTAIL, (uint32_t)(n->rxd_phys + ((n->rx_next + RING - 1u) % RING) * 16u));
    n->rx_resumed++;
}

static uint32_t poll_ring(struct dwmac *n);

/* The ring and the stack behind it are one caller's at a time. Counted, so
 * a second caller — another hart's beat while the boot hart polls without
 * the kernel lock — shows up as a number rather than as a corrupt stream. */
static uint32_t unit_poll(struct dwmac *n) {
    uint32_t delivered;
    if (!n->present) {
        return 0;
    }
    if (__atomic_fetch_add(&n->polling, 1u, __ATOMIC_ACQ_REL) != 0) {
        n->overlaps++;
    }
    delivered = poll_ring(n);
    __atomic_fetch_sub(&n->polling, 1u, __ATOMIC_ACQ_REL);
    return delivered;
}

static uint32_t poll_ring(struct dwmac *n) {
    uint32_t delivered = 0;
    resume_if_suspended(n);
    for (uint32_t turn = 0; turn < RING; turn++) {
        volatile uint32_t *d = n->rxd + n->rx_next * 4u;
        uint32_t status = d[3];
        uint32_t len;
        if ((status & DESC_OWN) != 0) {
            break; /* the controller has not finished with it */
        }
        len = status & 0x7fffu;
        if ((status & DESC_RX_ERROR) != 0 || len == 0 || len > BUFFER) {
            n->dropped++;
        } else if (n->sink != NULL) {
            /* **The frame is valid only during the call**, which is the
             * port's contract and why the descriptor is handed back
             * afterwards rather than before: giving it to the controller
             * first would let the next frame overwrite this one while the
             * stack was still reading it. */
            const uint8_t *f = n->rxb + n->rx_next * BUFFER;
            if (n->trace_dest && n->traced < 12u && len >= 14u) {
                n->traced++;
                kprintf("dwmac: frame to %02x:%02x:%02x:%02x:%02x:%02x type %02x%02x len %u\n",
                        f[0], f[1], f[2], f[3], f[4], f[5], f[12], f[13], len);
            }
            n->sink->frame(n->sink->self, f, len);
            n->received++;
            delivered++;
        }
        rx_publish(n, n->rx_next);
        n->rx_next = (n->rx_next + 1u) % RING;
        wr(n, DMA_CH0_RXTAIL, (uint32_t)(n->rxd_phys + n->rx_next * 16u));
    }
    return delivered;
}

void dwmac_report(void) {
    struct dwmac *n = boot_unit;
    uint32_t owned = 0;
    if (!n->present) {
        return;
    }
    for (uint32_t i = 0; i < RING; i++) {
        owned += (n->rxd[i * 4u + 3u] & DESC_OWN) != 0 ? 1u : 0u;
    }
    kprintf("dwmac: rx dma status %08x (RBU bit 7, RPS bit 8, FBE bit 12), rx state %x, "
            "current %08x tail %08x, driver at %u, %u of %u owned by the controller; "
            "%llu suspensions resumed, %llu overlapping polls\n",
            rd(n, DMA_CH0_STATUS), (rd(n, DMA_DEBUG_STATUS0) >> 8) & 0xfu, rd(n, DMA_CH0_CUR_RXDESC),
            rd(n, DMA_CH0_RXTAIL), n->rx_next, owned, RING, (unsigned long long)n->rx_resumed,
            (unsigned long long)n->overlaps);
    kprintf("dwmac: rx queue missed/overflow %08x, debug %08x\n", rd(n, MTL_RXQ0_MISSED),
            rd(n, MTL_RXQ0_DEBUG));
}

/* Loops the MAC back on itself, so a frame sent is a frame received.
 *
 * **This is how the rings get tested without the network in the way.** The
 * first attempt sent a broadcast ARP and waited to see anything at all,
 * on the theory that a real segment is never quiet — and when nothing
 * came back there was no way to tell a broken receive ring from a switch
 * port with nobody else on it. The DMA status said transmit had finished
 * cleanly and receive was running with buffers free, which is consistent
 * with both.
 *
 * In loopback the question has one answer: the frame goes out, comes back
 * through the receive ring, and the bytes either match or they do not. A
 * test that depends on what else is plugged in is not a test of this
 * driver. */
void dwmac_set_loopback(bool on) {
    struct dwmac *n = boot_unit;
    if (!n->present && n->regs == NULL) {
        return;
    }
    wr(n, MAC_CONFIG, on ? (rd(n, MAC_CONFIG) | MAC_CONFIG_LM)
                      : (rd(n, MAC_CONFIG) & ~(uint32_t)MAC_CONFIG_LM));
}

uint32_t dwmac_dma_status(void) {
    struct dwmac *n = boot_unit;
    return n->present ? rd(n, DMA_CH0_STATUS) : 0;
}

/* Whether the controller has finished with the last descriptor posted, and
 * what it said about it.
 *
 * `sent` counting posts rather than completions is honest but not enough: a
 * descriptor the hardware never looks at leaves the count rising and the
 * wire silent, which is exactly the failure a tail pointer left unwritten
 * produces. The ownership bit clearing is the hardware saying it is done. */
uint32_t dwmac_last_tx_status(void) {
    struct dwmac *n = boot_unit;
    uint32_t i = (n->tx_next + RING - 1u) % RING;
    return n->present ? n->txd[i * 4u + 3u] : 0;
}

void dwmac_counters(uint64_t *sent, uint64_t *received, uint64_t *dropped) {
    struct dwmac *n = boot_unit;
    *sent = n->sent;
    *received = n->received;
    *dropped = n->dropped + n->tx_full;
}

/* ── bringing one up ─────────────────────────────────────────────────── */

/* The controller to use, which is **not** simply the first one found.
 *
 * The board has two and only one has a cable: the first bring-up measured
 * `ethernet@16030000` timing out on PHY negotiation while `@16040000`
 * negotiated a DHCP lease. So the second is tried first, and the first is
 * the fallback — a driver that bound them in tree order would report a dead
 * link on a working board, and that is a day of debugging the wrong layer.
 */
static const char *const CONTROLLERS[] = {
    "/soc/ethernet@16040000",
    "/soc/ethernet@16030000",
};

/* Everything that has to happen before a register can be read, in the order
 * the hardware requires it.
 *
 * The order is not a preference. The window must be **mapped** or the first
 * read is a page fault — nothing maps a peripheral a driver has not claimed,
 * which cost a board run and a wrong theory. The clocks must be **on** or
 * the registers read as zeroes. And `crg_enable_device` must be allowed to
 * answer "this clock has no gate" without that counting as failure, which is
 * what refused both of these controllers until the generator learned the
 * difference. */
/* This controller's PLIC source.
 *
 * **Two spellings, and this board uses the second.** `interrupts` is a list
 * of cells interpreted by the parent controller; `interrupts-extended` is a
 * list of (phandle, source) pairs, which a node uses when its interrupts go
 * to more than one controller — and on the JH7110 they do, so there is no
 * plain `interrupts` property at all. Reading only the first spelling gave
 * source 0, and a source of 0 is indistinguishable from "no interrupt", so
 * the handler was never registered and the failure was a silent fall back to
 * polling.
 *
 * The first pair's second cell is the source for the first controller named,
 * which is the PLIC. Printed when it is found so that the number in the log
 * is the number the PLIC was given. */
static uint32_t interrupt_from_tree(const struct fdt *fdt, const char *path) {
    struct fdt_prop p;
    uint64_t source = 0;
    if (fdt_get_prop(fdt, path, "interrupts", &p) == KERR_OK &&
        fdt_prop_cells(&p, 0, 1, &source) == KERR_OK && source != 0) {
        return (uint32_t)source;
    }
    if (fdt_get_prop(fdt, path, "interrupts-extended", &p) == KERR_OK &&
        fdt_prop_cells(&p, 1, 1, &source) == KERR_OK) {
        return (uint32_t)source;
    }
    kprintf("dwmac: the tree names no interrupt for %s\n", path);
    return 0;
}

/* Clocks and resets on, the controller answering, its DMA soft-reset: once
 * at the start and again at a restart. */
static int wake_the_controller(struct dwmac *n, const struct fdt *fdt, const char *path) {
    int rc = crg_enable_device(fdt, path);
    if (rc != KERR_OK) {
        return rc;
    }
    if ((rd(n, MAC_VERSION) & 0xffu) == 0) {
        kprintf("dwmac: %s reads version 0 — mapped but not running\n", path);
        return KERR_IO;
    }
    wr(n, DMA_BUS_MODE, rd(n, DMA_BUS_MODE) | DMA_BUS_MODE_SWR);
    for (uint32_t i = 0; i < 1000000u; i++) {
        if ((rd(n, DMA_BUS_MODE) & DMA_BUS_MODE_SWR) == 0) {
            return KERR_OK;
        }
    }
    kprintf("dwmac: the DMA block would not come out of reset\n");
    return KERR_TIMEDOUT;
}

static int open_controller(struct dwmac *n, const struct fdt *fdt, const char *path) {
    phys_t base = 0;
    uint64_t size = 0;
    void *at;
    int rc = fdt_device_reg(fdt, path, 0, &base, &size);
    if (rc != KERR_OK) {
        return rc;
    }
    at = mmu_map_device(base, size);
    if (at == NULL) {
        return KERR_NOMEM;
    }
    n->regs = (volatile uint32_t *)at;
    n->irq = interrupt_from_tree(fdt, path);
    return wake_the_controller(n, fdt, path);
}

/* **Said out loud, because nothing in this tree maintains caches.** NVMe
 * and virtio do DMA here without any flush or invalidate, which works
 * because their masters are coherent. If this one is not, frames will
 * arrive as stale bytes rather than not at all — so the tree's own answer
 * is printed, and a corrupt frame has a first suspect instead of a mystery. */
static void take_coherence(struct dwmac *n, const struct fdt *fdt, const char *path) {
    struct fdt_prop nc;
    n->noncoherent = fdt_get_prop(fdt, path, "dma-noncoherent", &nc) == KERR_OK;
    kprintf("dwmac: the tree says this controller is %s\n",
            n->noncoherent ? "dma-noncoherent — caches are NOT maintained here" : "cache-coherent");
}

static void select_rgmii(const struct fdt *fdt, const char *path);
static void take_the_transmit_clock_source(const struct fdt *fdt, const char *path);

/* The second port after a restore, whose controller the reboot reset as it
 * did the first's: awake, set as at its start, its rings programmed again.
 * Its link is taken up anew by the next `dwmac_second_carrier`. Said when it
 * does not come back; the first port's restart is not failed for it. */
static void restart_the_second(const struct fdt *fdt) {
    struct dwmac *n = second_unit;
    if (!n->present) {
        return;
    }
    n->mbit = 0;
    if (wake_the_controller(n, fdt, n->path) != KERR_OK || find_phy(n) != KERR_OK) {
        kprintf("dwmac: the second port did not come back\n");
        return;
    }
    select_rgmii(fdt, n->path);
    take_the_transmit_clock_source(fdt, n->path);
    set_the_receive_filter(n);
    program_the_address(n);
    phy_apply_tree_timing(n, fdt, n->path);
    (void)phy_reset(n);
    program_rings(n);
    if (n->rx_irq_on) {
        unit_enable_rx_interrupt(n);
    }
}

/* The PHY found, timed and reset, the link waited for, the MAC set to it:
 * once at the start and again at a restart. Says what failed. */
static int bring_up_the_link(struct dwmac *n, const struct fdt *fdt, const char *path) {
    if (find_phy(n) != KERR_OK) {
        kprintf("dwmac: no PHY answered\n");
        return KERR_NODEV;
    }
    phy_apply_tree_timing(n, fdt, path);
    if (phy_reset(n) != KERR_OK) {
        kprintf("dwmac: the PHY would not come out of reset\n");
        return KERR_IO;
    }
    if (wait_for_link(n) != KERR_OK) {
        kprintf("dwmac: no link on %s\n", path);
        return KERR_TIMEDOUT;
    }
    configure_mac(n);
    phy_apply_link_timing(n, fdt, path);
    return KERR_OK;
}

int dwmac_restart(const struct fdt *fdt) {
    struct dwmac *n = boot_unit;
    int rc;
    if (!n->present || n->path == NULL) {
        return KERR_NODEV;
    }
    rc = wake_the_controller(n, fdt, n->path);
    if (rc != KERR_OK) {
        return rc;
    }
    set_the_receive_filter(n);
    program_the_address(n);
    rc = bring_up_the_link(n, fdt, n->path);
    if (rc != KERR_OK) {
        return rc;
    }
    program_rings(n);
    if (n->rx_irq_on) {
        unit_enable_rx_interrupt(n);
    }
    restart_the_second(fdt);
    return KERR_OK;
}

/* The first controller in the tree that has a link, brought up whole.
 * Runs to 28 lines: each step's failure goes on to the next controller, and
 * a callee would need a sentinel for that `continue` (Rule 11, Control flow). */
int dwmac_init(const struct fdt *fdt, const struct netdev_port **port) {
    struct dwmac *n = boot_unit;
    for (uint32_t i = 0; i < sizeof CONTROLLERS / sizeof CONTROLLERS[0]; i++) {
        struct fdt_prop exists;
        int rc;
        if (fdt_get_prop(fdt, CONTROLLERS[i], "compatible", &exists) != KERR_OK) {
            continue;
        }
        rc = open_controller(n, fdt, CONTROLLERS[i]);
        if (rc != KERR_OK) {
            kprintf("dwmac: %s would not start (rc %d)\n", CONTROLLERS[i], rc);
            continue;
        }
        take_address(n, fdt, CONTROLLERS[i]);
        if (bring_up_the_link(n, fdt, CONTROLLERS[i]) != KERR_OK) {
            continue; /* the other controller may be the one with the cable */
        }
        take_coherence(n, fdt, CONTROLLERS[i]);
        if (rings_up(n) != KERR_OK) {
            kprintf("dwmac: the rings would not come up\n");
            continue;
        }
        n->present = true;
        n->path = CONTROLLERS[i];
        n->port = (struct netdev_port){.send = dwmac_send, .self = n};
        *port = &n->port;
        kprintf("dwmac: link up at %u Mbit, %s duplex\n", n->mbit,
                n->full_duplex ? "full" : "half");
        return KERR_OK;
    }
    return KERR_NODEV;
}

/* ── the other port (plan K11.1) ─────────────────────────────────────── */

#define SYSCON_MODE_RGMII 1u /* the interface-select field's value for RGMII; 3 bits wide */

/* The interface select the node's `starfive,syscon` names (the controller's
 * node, the register's offset, the field's shift), set to RGMII. The boot
 * port has it from the firmware, which used that port; nothing has to have
 * set the other's. Said when it changes a word, so the log shows what the
 * firmware had left. */
static void select_rgmii(const struct fdt *fdt, const char *path) {
    struct fdt_prop p;
    uint64_t handle = 0, offset = 0, shift = 0;
    char node[96];
    phys_t base = 0;
    uint64_t size = 0;
    volatile uint32_t *regs;
    uint32_t was, now;
    if (fdt_get_prop(fdt, path, "starfive,syscon", &p) != KERR_OK || fdt_prop_cells(&p, 0, 1, &handle) != KERR_OK ||
        fdt_prop_cells(&p, 1, 1, &offset) != KERR_OK || fdt_prop_cells(&p, 2, 1, &shift) != KERR_OK ||
        fdt_find_phandle(fdt, (uint32_t)handle, node, sizeof node) != KERR_OK ||
        fdt_device_reg(fdt, node, 0, &base, &size) != KERR_OK || offset + 4u > size || shift > 29u) {
        kprintf("dwmac: %s names no interface select; left as the firmware had it\n", path);
        return;
    }
    regs = mmu_map_device(base, size);
    if (regs == NULL) {
        return;
    }
    was = regs[offset / 4u];
    now = (was & ~(7u << shift)) | (SYSCON_MODE_RGMII << shift);
    regs[offset / 4u] = now;
    kprintf("dwmac: %s interface select %08x -> %08x\n", path, was, now);
}

/* The transmit clock's source as the node's `assigned-clocks` and
 * `assigned-clock-parents` name it. The tree gives the parent as a clock's
 * number; the mux wants its place among the sources, which for both ports'
 * transmit clocks is 0 for the generator's own 125 MHz and 1 for the clock
 * the PHY's side supplies, the one numbered just below it or four below
 * (aoncrg 5 from 4; syscrg 105 from 101). Another parent is said and left. */
static void take_the_transmit_clock_source(const struct fdt *fdt, const char *path) {
    struct fdt_prop clocks, parents;
    uint64_t handle = 0, clock = 0, parent = 0;
    enum crg_domain domain;
    if (fdt_get_prop(fdt, path, "assigned-clocks", &clocks) != KERR_OK ||
        fdt_get_prop(fdt, path, "assigned-clock-parents", &parents) != KERR_OK ||
        fdt_prop_cells(&clocks, 0, 1, &handle) != KERR_OK || fdt_prop_cells(&clocks, 1, 1, &clock) != KERR_OK ||
        fdt_prop_cells(&parents, 1, 1, &parent) != KERR_OK ||
        crg_domain_of_phandle(fdt, (uint32_t)handle, &domain) != KERR_OK) {
        return; /* the tree asks for nothing */
    }
    if (parent + 1u != clock && parent + 4u != clock) {
        kprintf("dwmac: %s wants clock %u from %u, a source this driver does not know; left\n", path,
                (uint32_t)clock, (uint32_t)parent);
        return;
    }
    kprintf("dwmac: %s transmit clock %u takes the PHY side's clock (rc %d)\n", path, (uint32_t)clock,
            crg_select_parent(domain, (uint32_t)clock, 1u));
}

/* An address for the second port when the tree and the firmware gave none
 * that can be used (none at all, everybody's, or the boot port's own): the
 * boot port's with its last byte one further. */
static void give_the_second_an_address_of_its_own(struct dwmac *n) {
    bool none = true, all = true, same = true;
    for (uint32_t i = 0; i < 6u; i++) {
        none = none && n->mac[i] == 0u;
        all = all && n->mac[i] == 0xffu;
        same = same && n->mac[i] == boot_unit->mac[i];
    }
    if (!none && !all && !same && (n->mac[0] & 1u) == 0u) {
        return;
    }
    for (uint32_t i = 0; i < 6u; i++) {
        n->mac[i] = boot_unit->mac[i];
    }
    n->mac[5]++;
    program_the_address(n);
    kprintf("dwmac: the second port had no address of its own; it takes %02x:%02x:%02x:%02x:%02x:%02x\n",
            n->mac[0], n->mac[1], n->mac[2], n->mac[3], n->mac[4], n->mac[5]);
}

/* The controller's own side of the second port: answering, its clocks and
 * interface as the tree says, an address, its PHY reset and asked to
 * negotiate, its rings. Says what failed. */
static int start_the_second(struct dwmac *n, const struct fdt *fdt, const char *path) {
    int rc = open_controller(n, fdt, path);
    if (rc != KERR_OK) {
        kprintf("dwmac: %s would not start (rc %d)\n", path, rc);
        return rc;
    }
    select_rgmii(fdt, path);
    take_the_transmit_clock_source(fdt, path);
    n->strict_filter = boot_unit->strict_filter;
    take_address(n, fdt, path);
    give_the_second_an_address_of_its_own(n);
    if (find_phy(n) != KERR_OK) {
        kprintf("dwmac: no PHY answered on %s\n", path);
        return KERR_NODEV;
    }
    phy_apply_tree_timing(n, fdt, path);
    if (phy_reset(n) != KERR_OK) {
        kprintf("dwmac: the PHY of %s would not come out of reset\n", path);
        return KERR_IO;
    }
    take_coherence(n, fdt, path);
    return rings_up(n);
}

int dwmac_second_open(const struct fdt *fdt, const struct netdev_port **port) {
    struct dwmac *n = second_unit;
    const char *path = NULL;
    struct fdt_prop exists;
    int rc;
    if (!boot_unit->present || n->present) {
        return KERR_NODEV;
    }
    for (uint32_t i = 0; i < sizeof CONTROLLERS / sizeof CONTROLLERS[0]; i++) {
        if (CONTROLLERS[i] != boot_unit->path) {
            path = CONTROLLERS[i];
        }
    }
    if (path == NULL || fdt_get_prop(fdt, path, "compatible", &exists) != KERR_OK) {
        return KERR_NODEV;
    }
    rc = start_the_second(n, fdt, path);
    if (rc != KERR_OK) {
        return rc;
    }
    n->present = true;
    n->path = path;
    n->mbit = 0; /* no cable known yet: `dwmac_second_carrier` */
    n->port = (struct netdev_port){.send = dwmac_send, .self = n};
    *port = &n->port;
    return KERR_OK;
}

/* Whether `n` has a link now. One that has just come is taken up: the MAC
 * told the speed, the PHY its timing for it. */
static bool unit_carrier(struct dwmac *n, const struct fdt *fdt, uint32_t *mbit, bool *full_duplex) {
    uint16_t status = 0;
    bool up;
    if (!n->present) {
        return false;
    }
    /* read twice: the link bit latches a past loss until it is read */
    up = phy_read(n, PHY_STATUS, &status) == KERR_OK && phy_read(n, PHY_STATUS, &status) == KERR_OK &&
         (status & PHY_STATUS_LINK) != 0 && (status & PHY_STATUS_AUTONEG_DONE) != 0;
    if (up && n->mbit == 0) {
        take_what_was_agreed(n);
        configure_mac(n);
        phy_apply_link_timing(n, fdt, n->path);
    } else if (!up) {
        n->mbit = 0;
    }
    *mbit = n->mbit;
    *full_duplex = n->full_duplex;
    return up;
}

bool dwmac_carrier(const struct fdt *fdt, uint32_t *mbit, bool *full_duplex) {
    return unit_carrier(boot_unit, fdt, mbit, full_duplex);
}

bool dwmac_second_carrier(const struct fdt *fdt, uint32_t *mbit, bool *full_duplex) {
    return unit_carrier(second_unit, fdt, mbit, full_duplex);
}

/* ── both units, by name ─────────────────────────────────────────────── */

void dwmac_set_sink(const struct frame_sink *sink) {
    unit_set_sink(boot_unit, sink);
}

void dwmac_second_set_sink(const struct frame_sink *sink) {
    unit_set_sink(second_unit, sink);
}

void dwmac_enable_rx_interrupt(void) {
    unit_enable_rx_interrupt(boot_unit);
}

void dwmac_second_enable_rx_interrupt(void) {
    unit_enable_rx_interrupt(second_unit);
}

uint32_t dwmac_irq(void) {
    return unit_irq(boot_unit);
}

uint32_t dwmac_second_irq(void) {
    return unit_irq(second_unit);
}

uint32_t dwmac_handle_interrupt(void) {
    return unit_handle_interrupt(boot_unit);
}

uint32_t dwmac_second_handle_interrupt(void) {
    return unit_handle_interrupt(second_unit);
}

uint32_t dwmac_poll(void) {
    return unit_poll(boot_unit);
}

uint32_t dwmac_second_poll(void) {
    return unit_poll(second_unit);
}

void dwmac_read_counters(struct dwmac_counters *out) {
    unit_read_counters(boot_unit, out);
}

void dwmac_second_read_counters(struct dwmac_counters *out) {
    unit_read_counters(second_unit, out);
}

void dwmac_address(uint8_t out[6]) {
    unit_address(boot_unit, out);
}

void dwmac_second_address(uint8_t out[6]) {
    unit_address(second_unit, out);
}
