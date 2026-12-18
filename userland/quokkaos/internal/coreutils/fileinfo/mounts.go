package fileinfo

import "mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"

// mountsFile is the kernel's table of mounted file systems.
const mountsFile = "/proc/mounts"

// readMounts is /proc/mounts' entries, read through env's file system.
func readMounts(env *coreutils.Env) ([]mountEntry, error) {
	data, err := coreutils.ReadFile(env, mountsFile)
	if err != nil {
		return nil, err
	}
	return parseMounts(string(data)), nil
}
