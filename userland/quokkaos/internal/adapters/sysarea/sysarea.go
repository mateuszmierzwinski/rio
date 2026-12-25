// Package sysarea is the stats PictureSource over the kernel's
// system-information area: /dev/system_info mapped read-only.
package sysarea

import (
	"errors"
	"os"
	"runtime"
	"sync/atomic"
	"syscall"
	"unsafe"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/stats"
)

// Path is where minikern has the area.
const Path = "/dev/system_info"

// changesAt is the offset of the word the kernel makes odd while it writes.
const changesAt = 8

// tries bounds the copies taken before giving up: the kernel writes for
// microseconds once a second, so two in a row is already rare.
const tries = 64

// ErrBusy is an area that was being written at every one of the tries.
var ErrBusy = errors.New("sysarea: the area kept changing")

// Area is the mapped area. It stays mapped for the life of the program.
type Area struct {
	mem []byte
}

// Open maps the area at path. The descriptor is closed again: the mapping
// keeps the device.
func Open(path string) (*Area, error) {
	f, err := os.Open(path) // #nosec G304 -- the composition root's fixed device path
	if err != nil {
		return nil, err
	}
	defer func() { _ = f.Close() }() // read-only: nothing a failed close could lose
	mem, err := syscall.Mmap(int(f.Fd()), 0, stats.SystemInfoBytes, syscall.PROT_READ, syscall.MAP_SHARED)
	if err != nil {
		return nil, err
	}
	return &Area{mem: mem}, nil
}

// Close unmaps the area.
func (a *Area) Close() error {
	return syscall.Munmap(a.mem)
}

// changes reads the kernel's change counter as one word: read byte by
// byte it could mix two values.
func (a *Area) changes() uint32 {
	return atomic.LoadUint32((*uint32)(unsafe.Pointer(&a.mem[changesAt]))) // #nosec G103 -- one aligned word of our own mapping
}

// Picture is a copy taken while the kernel was not writing: the counter was
// even before and the same after.
func (a *Area) Picture() ([]byte, error) {
	out := make([]byte, len(a.mem))
	for i := 0; i < tries; i++ {
		before := a.changes()
		if before&1 == 0 {
			copy(out, a.mem)
			if a.changes() == before {
				return out, nil
			}
		}
		runtime.Gosched()
	}
	return nil, ErrBusy
}
