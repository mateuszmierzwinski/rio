// Package drives is the board's disks as the panel shows them: listing
// (boot partitions hidden), mounting under the volumes directory, unmounting,
// and remembering which drives to mount again at start.
package drives

// Volumes is the system side (adapters/volumes).
type Volumes interface {
	// List is every volume on every attached disk.
	List() ([]Volume, error)
	// Mount mounts v at target (made if missing).
	Mount(v Volume, target string, readOnly bool) error
	// Unmount unmounts target. ErrBusy while a file on it is open.
	Unmount(target string) error
}

// Service manages the drives.
type Service interface {
	List() ([]Drive, error)
	Get(id string) (Drive, error)
	Mount(id string, readOnly bool) error
	Unmount(id string) error
	// SetAutomount records whether (and how) to mount a drive at start.
	SetAutomount(id string, automount, readOnly bool) error
	// MountAtStart mounts every drive marked automount that is not mounted,
	// answering one error per drive that failed.
	MountAtStart() []error
	// MountPoint is where a drive is mounted now, and whether read-only.
	MountPoint(id string) (dir string, readOnly bool, ok bool)
}
