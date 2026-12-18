package main

import (
	"fmt"
	"io"
	"os"
	"syscall"
	"unsafe"
)

// Exit statuses: anything found is non-zero, and each cause has its own.
const (
	exitClean      = 0
	exitDamaged    = 1
	exitUnfinished = 2
	exitNotRun     = 3
)

// xfscheckRequest and xfsrepairRequest are minikern's _IOR('X', 240/241,
// struct xfscheck_report): the live check and the live repair.
const (
	xfscheckRequest  = 0x812058f0
	xfsrepairRequest = 0x812058f1
)

// checker asks the kernel for a check, or a repair, and reports it. A check
// writes nothing to the disk (ROADMAP §3 L2); a repair writes what it fixes,
// with every read on the volume still served (L3).
type checker struct {
	k      kernel
	out    io.Writer
	repair bool
}

// newChecker returns a checker over the given kernel call, printing to out.
func newChecker(k kernel, out io.Writer, repair bool) *checker {
	return &checker{k: k, out: out, repair: repair}
}

// Run checks the volume path is on and returns the exit status.
func (c *checker) Run(path string) (int, error) {
	raw, err := c.k.Examine(path, c.repair)
	if err != nil {
		return exitNotRun, fmt.Errorf("%s: %w", path, err)
	}
	r := decodeReport(raw)
	r.print(c.out, path, c.repair)
	switch {
	case r.RC == 0 && (r.Fixes == 0 || c.repair):
		return exitClean, nil
	case r.RC == -errnoUClean:
		return exitDamaged, nil
	default:
		return exitUnfinished, nil
	}
}

// minikernKernel is the real thing: XFSCHECK on a directory descriptor.
type minikernKernel struct{}

// Examine opens dir read-only and sends XFSCHECK (or XFSREPAIR) with a
// report to fill.
func (minikernKernel) Examine(dir string, repair bool) ([reportBytes]byte, error) {
	request := uintptr(xfscheckRequest)
	if repair {
		request = xfsrepairRequest
	}
	var raw [reportBytes]byte
	f, err := os.OpenFile(dir, os.O_RDONLY|syscall.O_DIRECTORY, 0)
	if err != nil {
		return raw, err
	}
	defer func() { _ = f.Close() }() // a read-only directory handle: nothing to lose on close
	_, _, errno := syscall.Syscall(syscall.SYS_IOCTL, f.Fd(), request,
		uintptr(unsafe.Pointer(&raw[0])))
	if errno != 0 {
		return raw, errno
	}
	return raw, nil
}
