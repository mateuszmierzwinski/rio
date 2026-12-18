/* kdl_io — KDL's polled console (kdl_io.h, K3.1). */
#include "core/kdl_io.h"

static struct kdl_uart_port port;
static struct kdl_io_stats stats;

void kdl_io_init(const struct kdl_uart_port *p) {
    port = p ? *p : (struct kdl_uart_port){0};
    stats = (struct kdl_io_stats){0};
}

/* ready is true once the port can be used. */
static bool ready(void) {
    return port.read != 0 && port.write != 0;
}

/* status reads the line status register. */
static uint8_t status(void) {
    return port.read(port.self, KDL_UART_LSR);
}

bool kdl_io_putc(char c) {
    if (!ready()) {
        return false;
    }
    for (uint32_t spin = 0; spin < KDL_IO_SPINS; spin++) {
        if ((status() & KDL_LSR_THR_EMPTY) != 0) {
            port.write(port.self, KDL_UART_THR, (uint8_t)c);
            stats.sent++;
            return true;
        }
    }
    stats.tx_timeouts++;
    return false;
}

void kdl_io_puts(const char *s) {
    for (; s && *s; s++) {
        if (*s == '\n') {
            (void)kdl_io_putc('\r');
        }
        (void)kdl_io_putc(*s);
    }
}

int kdl_io_getc(void) {
    if (!ready() || (status() & KDL_LSR_DATA_READY) == 0) {
        return -1;
    }
    stats.received++;
    return port.read(port.self, KDL_UART_RBR);
}

/* wait_byte polls for one byte, at most polls times (0 = for ever). */
static int wait_byte(uint32_t polls) {
    for (uint32_t n = 0; polls == 0 || n < polls; n++) {
        int c = kdl_io_getc();
        if (c >= 0) {
            return c;
        }
        if (!ready()) {
            return -1;
        }
    }
    return -1;
}

/* edit applies one typed byte to the line; true when it ends the line. */
static bool edit(char *buf, size_t cap, size_t *len, int c, bool echo) {
    if (c == '\r' || c == '\n') {
        return true;
    }
    if (c == 0x08 || c == 0x7f) {
        if (*len > 0) {
            (*len)--;
            if (echo) {
                kdl_io_puts("\b \b");
            }
        }
    } else if (c >= 0x20 && *len + 1u < cap) {
        buf[(*len)++] = (char)c;
        if (echo) {
            (void)kdl_io_putc((char)c);
        }
    }
    return false;
}

int kdl_io_readline(char *buf, size_t cap, bool echo, uint32_t wait_polls) {
    size_t len = 0;
    if (buf == 0 || cap == 0) {
        return -1;
    }
    for (;;) {
        int c = wait_byte(wait_polls);
        if (c < 0) {
            buf[len] = '\0';
            return -1;
        }
        if (edit(buf, cap, &len, c, echo)) {
            break;
        }
    }
    buf[len] = '\0';
    if (echo) {
        kdl_io_puts("\n");
    }
    return (int)len;
}

struct kdl_io_stats kdl_io_stats(void) {
    return stats;
}
