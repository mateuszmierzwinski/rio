package main

import "os"

// diskStore is the store on the filesystem. A file is written beside its
// place as "<name>.part" and takes its name when it is whole.
type diskStore struct{}

// MkdirAll makes the folder.
func (diskStore) MkdirAll(dir string) error {
	return os.MkdirAll(dir, 0o755) // #nosec G301 -- a folder of pictures its user asked for, as any they make
}

// Size gives a regular file's size.
func (diskStore) Size(path string) (int64, bool) {
	info, err := os.Stat(path)
	if err != nil || !info.Mode().IsRegular() {
		return 0, false
	}
	return info.Size(), true
}

// partFile is a file being written under its temporary name.
type partFile struct {
	f    *os.File
	dest string
}

// Create starts the file.
func (diskStore) Create(path string) (newFile, error) {
	// #nosec G304 G302 -- the place its user names on the command line; the device's own names are made safe before (ptp.SafeName)
	f, err := os.OpenFile(path+".part", os.O_WRONLY|os.O_CREATE|os.O_TRUNC, 0o644)
	if err != nil {
		return nil, err
	}
	return &partFile{f: f, dest: path}, nil
}

// Write writes on.
func (p *partFile) Write(b []byte) (int, error) { return p.f.Write(b) }

// Abandon ends the file and removes what was written of it.
func (p *partFile) Abandon() {
	_ = p.f.Close()
	_ = os.Remove(p.dest + ".part")
}

// Keep ends the file and gives it its name.
func (p *partFile) Keep() error {
	if err := p.f.Close(); err != nil {
		return err
	}
	return os.Rename(p.dest+".part", p.dest)
}
