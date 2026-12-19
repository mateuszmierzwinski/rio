/* kdl — the kernel debugger: how it is entered, and the other harts (K3.2,
 * K3.3).
 *
 * Three ways in: a panic (`kdl_enter_panic`, from the trap path), a driver
 * that has found its device broken (`kdl_enter`), and a host that sends the
 * break-in sequence (core/kdl_break.h) down the console's UART. All of them
 * stop every other hart, print why, and read commands (core/kdl_cmd.h)
 * through the polled console (core/kdl_io.h) until `cont` or `reboot`. After
 * a panic there is no `cont`: the kernel's state is what was found broken.
 *
 * **Stopping a hart.** This kernel runs with interrupts off, so a hart that
 * waits for the kernel lock never takes the interrupt that asks it to stop.
 * Every hart therefore also looks (`kdl_stop_here`) whenever it wants that
 * lock and while it waits for it. One that does neither within a second is
 * in a loop of its own; it is named, and the debugger goes on without it.
 *
 * **The way in when the kernel hangs**: the UART's interrupt needs the lock
 * a hung hart may hold, so a hart that has waited two seconds for it reads
 * the UART itself (`kdl_listen`).
 *
 * KDL shows and changes anything. Whoever holds the UART holds the machine
 * already (the boot loader's prompt is there too); `minikern.kdlbreak=off`
 * closes the break-in all the same, and a panic then only prints. */
#ifndef MINIKERN_KERNEL_KDL_H
#define MINIKERN_KERNEL_KDL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct kdl_uart_port;
struct trapframe;

struct kdl_config {
    const struct kdl_uart_port *uart;
    const char *break_option; /* `minikern.kdlbreak`'s value, NULL when absent */
    size_t break_length;
    void (*while_waiting)(void); /* called as it waits for a key: the watchdog's feed; or NULL */
};

/* Makes KDL ready and registers its own commands. Before it, every way in is
 * a no-op. */
void kdl_init(const struct kdl_config *config);

/* Enters the debugger and returns when it is told to go on. */
void kdl_enter(const char *reason);

/* Enters it for good, with what the trap saw. */
void kdl_enter_panic(const struct trapframe *tf);

/* A byte the console received; enters when it completes the sequence. */
void kdl_received(uint8_t byte);

/* Stops here while a debugger wants the harts. Cheap when none does. */
bool kdl_stop_here(void);

/* Reads the UART for the sequence, for a hart that cannot get the lock. */
void kdl_listen(void);

/* Called each time the prompt is left, before the other harts go on: for
 * whoever judges lateness by the clock, which ran while they stood still. */
void kdl_set_went_on(void (*fn)(uint64_t now_ns));

/* The frame pointer of a hart that is parked, 0 for one that is not. */
uint64_t kdl_frame_of(uint32_t hart);

#endif
