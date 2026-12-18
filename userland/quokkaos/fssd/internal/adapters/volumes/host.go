package volumes

import (
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/drives"
)

// host is drives.Volumes on a development PC: the host's own mounts, listed
// from mountinfo, and never mounted or unmounted by fssd.
type host struct {
	path string // /proc/self/mountinfo
}

// NewHost is a development host's volumes, read from path.
func NewHost(path string) drives.Volumes { return &host{path: path} }

func (h *host) List() ([]drives.Volume, error) {
	data, err := readBounded(h.path)
	if err != nil {
		return nil, drives.ErrList
	}
	vols := ParseMountinfo(data)
	for i := range vols {
		vols[i].Bytes = totalBytes(vols[i].MountPoint)
	}
	return vols, nil
}

func (h *host) Mount(drives.Volume, string, bool) error { return drives.ErrHostMode }
func (h *host) Unmount(string) error                    { return drives.ErrHostMode }

// totalBytes is a mounted filesystem's size, 0 when it cannot be read.
func totalBytes(mountPoint string) int64 {
	var st syscall.Statfs_t
	if syscall.Statfs(mountPoint, &st) != nil {
		return 0
	}
	bs := int64(st.Bsize)        //nolint:unconvert // Bsize's type differs between architectures
	return int64(st.Blocks) * bs // #nosec G115 -- statfs counts of a real filesystem (XFS max 8 EiB) fit int64
}
