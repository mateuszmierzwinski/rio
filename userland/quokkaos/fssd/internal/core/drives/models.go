package drives

// Volume is one partition as the system reports it (/proc/volumes on
// minikern, /proc/self/mountinfo on a development PC).
type Volume struct {
	// Name is the kernel's device name ("nvme0n1p1"); the device is /dev/<Name>.
	Name   string
	FSType string
	Label  string
	UUID   string
	Bytes  int64
	// MountPoint is "" when the volume is not mounted.
	MountPoint string
	ReadOnly   bool
	// Boot is the partition the firmware boots from (hidden from the panel).
	Boot bool
	// Root holds the running system (it is never unmounted).
	Root bool
}

// Drive is a volume as the panel shows it, with what fssd remembers of it.
type Drive struct {
	ID         string
	Name       string
	FSType     string
	Label      string
	Bytes      int64
	MountPoint string
	Mounted    bool
	ReadOnly   bool
	Root       bool
	// Automount and AutoReadOnly are the remembered preference: mount at
	// start, and how.
	Automount    bool
	AutoReadOnly bool
}

// Filesystem types fssd can mount (minikern's drivers).
const (
	FSTypeXFS     = "xfs"
	FSTypeVFAT    = "vfat"
	FSTypeUnknown = "unknown"
)
