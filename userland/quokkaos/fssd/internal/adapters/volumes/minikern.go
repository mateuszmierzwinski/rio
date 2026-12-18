// Package volumes is the system side of the drives: minikern's
// /proc/volumes with mount(2) and umount2(2) on the board, and a
// development host's /proc/self/mountinfo (listing only) on a PC.
package volumes

import (
	"io"
	"os"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/drives"
)

// maxProcBytes bounds how much of a /proc file is read.
const maxProcBytes = 1 << 20


// minikern is drives.Volumes over /proc/volumes and mount(2).
type minikern struct {
	path string // /proc/volumes
}

// NewMinikern is the board's volumes, read from path (/proc/volumes).
func NewMinikern(path string) drives.Volumes { return &minikern{path: path} }

func (m *minikern) List() ([]drives.Volume, error) {
	data, err := readBounded(m.path)
	if err != nil {
		return nil, drives.ErrList
	}
	return ParseVolumes(data), nil
}

// Mount mounts /dev/<name> at target. minikern's /volumes is a virtual
// directory made from its mount table, so the target is not created first
// (that left a real /volumes directory on the root filesystem). The name
// was checked by the parser to be a bare device name, so "/dev/" + name
// cannot point anywhere else.
func (m *minikern) Mount(v drives.Volume, target string, readOnly bool) error {
	if !validDeviceName(v.Name) {
		return drives.ErrNotFound
	}
	var flags uintptr
	if readOnly {
		flags = syscall.MS_RDONLY
	}
	return MapMountErr(syscall.Mount("/dev/"+v.Name, target, v.FSType, flags, ""))
}

func (m *minikern) Unmount(target string) error {
	return MapUnmountErr(syscall.Unmount(target, 0))
}

// readBounded reads at most maxProcBytes of a file.
func readBounded(path string) (string, error) {
	f, err := os.Open(path) // #nosec G304 -- path is the operator's -volumes or -mountinfo flag (a /proc file), never request input
	if err != nil {
		return "", err
	}
	defer func() { _ = f.Close() }()
	data, err := io.ReadAll(io.LimitReader(f, maxProcBytes))
	if err != nil {
		return "", err
	}
	return string(data), nil
}
