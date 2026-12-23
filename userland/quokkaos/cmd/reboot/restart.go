package main

import (
	"errors"
	"syscall"
)

// errUnknownAction is returned for an action other than restart or poweroff.
var errUnknownAction = errors.New("unknown action: want restart or poweroff")

// actions maps the command's action names to the kernel's reboot commands.
// Linux's values: minikern answers exactly these two.
var actions = map[string]int{
	"restart":  syscall.LINUX_REBOOT_CMD_RESTART,
	"poweroff": syscall.LINUX_REBOOT_CMD_POWER_OFF,
}

// restarter puts the machine down: what the filesystems hold in memory is
// written first, because the kernel's reboot call itself writes nothing.
type restarter struct {
	k kernel
	d desktop
}

// newRestarter returns a restarter over the given kernel calls.
func newRestarter(k kernel, d desktop) *restarter {
	return &restarter{k: k, d: d}
}

// Do tells the desktop, syncs, then asks for the action. It returns only if the kernel refused.
func (r *restarter) Do(action string) error {
	cmd, ok := actions[action]
	if !ok {
		return errUnknownAction
	}
	r.d.Farewell(action)
	r.k.Sync()
	return r.k.Reboot(cmd)
}

// linuxKernel is the real thing, through package syscall.
type linuxKernel struct{}

// Sync asks the kernel to write every filesystem's dirty blocks.
func (linuxKernel) Sync() { syscall.Sync() }

// Reboot makes the reboot call with Linux's magic numbers.
func (linuxKernel) Reboot(cmd int) error { return syscall.Reboot(cmd) }
