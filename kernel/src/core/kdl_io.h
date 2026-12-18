/* kdl_io — the kernel debugger's own console: polled, lock-free, no memory (K3.1).
 *
 * **Why KDL does not use the console.** KDL is entered when the kernel is
 * broken: a panic, a GPU hang, a stuck lock. The console driver queues
 * program output, takes a spinlock and is fed by the UART's interrupt; any of
 * those may be the thing that broke. So KDL talks to the 16550 itself, through
 * a register port the board fills once at boot, and needs nothing else: no
 * interrupts (it runs with them off, every other hart parked, K3.3), no
 * allocator, no lock, no state shared with the driver beyond the register
 * address.
 *
 * **Bounded waits.** Every wait for the transmitter gives up after
 * KDL_IO_SPINS polls and counts it (`kdl_io_stats().tx_timeouts`): a UART that
 * is not answering must not turn a diagnosis into a second hang.
 *
 * Pure, no `arch/` include: host-tested against a fake 16550 (kdl_io_test).
 */
#ifndef MINIKERN_CORE_KDL_IO_H
#define MINIKERN_CORE_KDL_IO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* 16550 registers (in units of the board's register spacing) and bits. */
#define KDL_UART_THR 0u /* write: transmit holding */
#define KDL_UART_RBR 0u /* read: receive buffer */
#define KDL_UART_LSR 5u /* line status */
#define KDL_LSR_DATA_READY 0x01u
#define KDL_LSR_THR_EMPTY 0x20u

/* How many times the transmitter is polled before a byte is given up on.
 * At 115200 baud a byte leaves in 87 us; a million polls is far longer than
 * any working UART takes, and short enough not to look like a hang. */
#define KDL_IO_SPINS 1000000u

/* The register file, as the board reaches it (spacing and width included). */
struct kdl_uart_port {
    uint8_t (*read)(void *self, uint32_t reg);
    void (*write)(void *self, uint32_t reg, uint8_t value);
    void *self;
};

struct kdl_io_stats {
    uint64_t sent;        /* bytes written to the transmitter */
    uint64_t tx_timeouts; /* bytes given up on: the transmitter never emptied */
    uint64_t received;    /* bytes read */
};

/* Takes a copy of port. Before it is called (or with NULL functions), output
 * is dropped and input reads as "nothing", never a fault. */
void kdl_io_init(const struct kdl_uart_port *port);

/* One byte, untranslated. False when the transmitter never emptied. */
bool kdl_io_putc(char c);

/* A string, each "\n" sent as "\r\n" (a terminal needs both). */
void kdl_io_puts(const char *s);

/* One received byte, or -1 when there is none (non-blocking). */
int kdl_io_getc(void);

/* Reads one line into buf (at most cap - 1 bytes and a NUL), polling until
 * CR or LF. Backspace (0x08) and DEL (0x7f) erase; other control bytes are
 * dropped; bytes past the capacity are dropped. With echo, what is typed is
 * echoed (erasures as "\b \b"). wait_polls bounds the wait for each byte
 * (0 = wait for ever, which is KDL's normal mode). Returns the length, or -1
 * when a byte's wait ran out before the line ended. */
int kdl_io_readline(char *buf, size_t cap, bool echo, uint32_t wait_polls);

struct kdl_io_stats kdl_io_stats(void);

#endif
