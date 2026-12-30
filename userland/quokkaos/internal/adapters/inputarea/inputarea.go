// Package inputarea puts a VNC viewer's pointer and keys into displayd's
// input ring (plan E4.4): the named area core.servers.display.input, whose
// layout is userland/ui/displayd/src/input_ring.h. Change both together.
//
// An adapter: it knows the area and its bytes, and implements rfb.InputSink.
// displayd drains the ring each frame and never sleeps on it, so a write is
// a store and a counter, with no system call.
package inputarea

import (
	"encoding/binary"
	"io"
	"os"
	"sync"
	"sync/atomic"
	"syscall"
	"unsafe"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/rfb"
)

// The ring's layout (input_ring.h).
const (
	Device      = "/dev/area/core.servers.display.input"
	magic       = 0x494f4952 // "RIOI"
	offWritten  = 8
	offRead     = 12
	offWake     = 16
	offEvents   = 64
	eventBytes  = 32
	events      = 256
	areaBytes   = 12288 // the header and 256 events, in whole pages
	kindPointer = 1
	kindKey     = 2
)

// Sink is the ring as a viewer's input, closed when vncd ends.
type Sink interface {
	rfb.InputSink
	io.Closer
}

type ring struct {
	mu  sync.Mutex // one event at a time: several viewers' sessions write
	mem []byte
}

// Open maps the area at path (Device on the board).
func Open(path string) (Sink, error) {
	f, err := os.OpenFile(path, os.O_RDWR, 0) // #nosec G304 -- the input area's device, a constant or vncd's flag
	if err != nil {
		return nil, err
	}
	defer func() { _ = f.Close() }() // the mapping keeps the area
	mem, err := syscall.Mmap(int(f.Fd()), 0, areaBytes, syscall.PROT_READ|syscall.PROT_WRITE, syscall.MAP_SHARED)
	if err != nil {
		return nil, err
	}
	return &ring{mem: mem}, nil
}

// word is the 32-bit word at off, for atomic access: the ring is shared with
// displayd, a process of its own.
func (r *ring) word(off int) *uint32 {
	return (*uint32)(unsafe.Pointer(&r.mem[off])) // #nosec G103 -- a counter in shared memory, 4-aligned, in bounds
}

// put writes one event if displayd has set the ring up and there is room;
// otherwise it is dropped (input is never worth stalling a viewer for).
func (r *ring) put(fields [6]uint32) {
	r.mu.Lock()
	defer r.mu.Unlock()
	if atomic.LoadUint32(r.word(0)) != magic {
		return
	}
	written := atomic.LoadUint32(r.word(offWritten))
	if written-atomic.LoadUint32(r.word(offRead)) >= events {
		return
	}
	at := offEvents + int(written%events)*eventBytes
	for i, v := range fields {
		binary.LittleEndian.PutUint32(r.mem[at+4*i:], v)
	}
	atomic.StoreUint32(r.word(offWritten), written+1)
	atomic.AddUint32(r.word(offWake), 1)
}

// Pointer is the viewer's pointer at (x, y) with these buttons down.
func (r *ring) Pointer(x, y int, buttons uint8) {
	r.put([6]uint32{kindPointer, uint32(int32(x)), uint32(int32(y)), uint32(buttons), 0, 0}) // #nosec G115 -- RFB's 16-bit coordinates
}

// kindMotion is input_ring.h's INPUT_MOTION: the pointer moved, from wherever it is.
const kindMotion = 3

// motionMost bounds one event's movement: no hand moves a mouse further between two reports.
const motionMost = 4096

// Mover is the ring for a mouse that reports how far it moved, not where the pointer is.
type Mover interface {
	Motion(dx, dy int, buttons uint8, wheel int)
	io.Closer
}

// OpenMover maps the area at path for such a mouse.
func OpenMover(path string) (Mover, error) {
	sink, err := Open(path)
	if err != nil {
		return nil, err
	}
	return sink.(*ring), nil
}

// Motion is the pointer moved by (dx, dy) with these buttons down and the
// wheel turned `wheel` notches (away from the user positive). Movement and
// turns beyond what a hand does are cut to the bound.
func (r *ring) Motion(dx, dy int, buttons uint8, wheel int) {
	cut := func(v, most int) uint32 { return uint32(int32(min(max(v, -most), most))) } // #nosec G115 -- bounded just here
	r.put([6]uint32{kindMotion, cut(dx, motionMost), cut(dy, motionMost), uint32(buttons), cut(wheel, 8), 0})
}

// Key is a key pressed or released, an X11 keysym.
func (r *ring) Key(keysym uint32, down bool) {
	var d uint32
	if down {
		d = 1
	}
	r.put([6]uint32{kindKey, 0, 0, 0, keysym, d})
}

// Close unmaps the ring.
func (r *ring) Close() error {
	r.mu.Lock()
	defer r.mu.Unlock()
	return syscall.Munmap(r.mem)
}
