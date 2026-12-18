package fbdev

import (
	"os"
	"syscall"
	"unsafe"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/rfb"
)

const (
	fbiogetVscreeninfo = 0x4600
	fbiogetFscreeninfo = 0x4602
)

type device struct {
	file *os.File
	pix  []byte // the shared mapping, read-only
	g    geometry
}

// Open maps `path` read-only and checks it is XRGB8888.
func Open(path string) (Framebuffer, error) {
	f, err := os.Open(path) // #nosec G304 -- the operator's -fb flag, a device path
	if err != nil {
		return nil, err
	}
	g, err := readGeometry(f)
	if err == nil {
		err = checkGeometry(g)
	}
	var pix []byte
	if err == nil {
		pix, err = syscall.Mmap(int(f.Fd()), 0, g.stride*g.height, syscall.PROT_READ, syscall.MAP_SHARED)
	}
	if err != nil {
		_ = f.Close()
		return nil, err
	}
	return &device{file: f, pix: pix, g: g}, nil
}

// readGeometry asks the device for its variable and fixed screen info.
func readGeometry(f *os.File) (geometry, error) {
	v, fix := make([]byte, varBytes), make([]byte, fixBytes)
	for _, q := range []struct {
		req uintptr
		buf []byte
	}{{fbiogetVscreeninfo, v}, {fbiogetFscreeninfo, fix}} {
		// #nosec G103 -- an ioctl's argument is a pointer to the struct it fills; there is no other way to pass it
		_, _, errno := syscall.Syscall(syscall.SYS_IOCTL, f.Fd(), q.req, uintptr(unsafe.Pointer(&q.buf[0])))
		if errno != 0 {
			return geometry{}, errno
		}
	}
	return parseGeometry(v, fix), nil
}

// Snapshot copies the visible lines out of the mapping.
func (d *device) Snapshot() (rfb.Frame, error) {
	pix := make([]byte, d.g.stride*d.g.height)
	copy(pix, d.pix)
	return rfb.Frame{Width: d.g.width, Height: d.g.height, Stride: d.g.stride, Pix: pix}, nil
}

// Close unmaps the pixels and closes the device.
func (d *device) Close() error {
	err := syscall.Munmap(d.pix)
	if cerr := d.file.Close(); err == nil {
		err = cerr
	}
	return err
}
