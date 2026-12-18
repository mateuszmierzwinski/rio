// Package procfs is the stats Source over the real filesystem.
package procfs

import "os"

// Files reads the running kernel's files.
type Files struct{}

// ReadFile reads one file whole.
func (Files) ReadFile(path string) ([]byte, error) {
	return os.ReadFile(path) // #nosec G304 -- the collector's fixed /proc and /sys paths, never request input
}

// ReadDir is a directory's entry names.
func (Files) ReadDir(path string) ([]string, error) {
	entries, err := os.ReadDir(path)
	if err != nil {
		return nil, err
	}
	names := make([]string, 0, len(entries))
	for _, e := range entries {
		names = append(names, e.Name())
	}
	return names, nil
}
