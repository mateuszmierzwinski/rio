package localfs

import (
	"os"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

// readFile is an open file of a share.
type readFile struct {
	*os.File
	name string
}

func (r *readFile) Stat() (fsys.Info, error) {
	st, err := r.File.Stat()
	if err != nil {
		return fsys.Info{}, mapErr(err)
	}
	return infoOf(r.name, st), nil
}

// createFile is a new version of a file being written beside the share's
// files, put in place only by Close.
type createFile struct {
	f     *os.File
	tmp   string
	dst   string
	clean string
	t     *tree
	done  bool
}

func (c *createFile) Write(p []byte) (int, error) {
	n, err := c.f.Write(p)
	return n, mapErr(err)
}

// Close commits: the data reaches the disk, then the name moves over. The
// destination is checked again, so a directory made under that name while
// the upload ran is not replaced.
func (c *createFile) Close() error {
	if c.done {
		return nil
	}
	c.done = true
	err := c.f.Sync()
	if cerr := c.f.Close(); err == nil {
		err = cerr
	}
	if err == nil {
		_, _, err = c.t.target(c.clean)
	}
	if err == nil {
		err = os.Rename(c.tmp, c.dst)
	}
	if err != nil {
		_ = os.Remove(c.tmp)
	}
	return mapErr(err)
}

func (c *createFile) Abort() error {
	if c.done {
		return nil
	}
	c.done = true
	_ = c.f.Close()
	return mapErr(os.Remove(c.tmp))
}

// appendFile writes into a file in place.
type appendFile struct {
	f    *os.File
	done bool
}

func (a *appendFile) Write(p []byte) (int, error) {
	n, err := a.f.Write(p)
	return n, mapErr(err)
}

func (a *appendFile) Close() error {
	if a.done {
		return nil
	}
	a.done = true
	err := a.f.Sync()
	if cerr := a.f.Close(); err == nil {
		err = cerr
	}
	return mapErr(err)
}

// Abort keeps what was written: an interrupted FTP upload resumes from it.
func (a *appendFile) Abort() error {
	return a.Close()
}

// staged is a partial upload in the share's reserved area.
type staged struct {
	f    *os.File
	path string
	t    *tree
}

func (s *staged) WriteAt(p []byte, off int64) (int, error) {
	n, err := s.f.WriteAt(p, off)
	return n, mapErr(err)
}

func (s *staged) ReadAt(p []byte, off int64) (int, error) {
	n, err := s.f.ReadAt(p, off)
	if err != nil && n > 0 {
		return n, err
	}
	return n, mapErrKeepEOF(err)
}

func (s *staged) Size() (int64, error) {
	st, err := s.f.Stat()
	if err != nil {
		return 0, mapErr(err)
	}
	return st.Size(), nil
}

func (s *staged) Truncate(size int64) error {
	return mapErr(s.f.Truncate(size))
}

func (s *staged) Commit(name string) error {
	if err := s.t.writable(); err != nil {
		return err
	}
	_, p, err := s.t.target(name)
	if err != nil {
		return err
	}
	err = s.f.Sync()
	if cerr := s.f.Close(); err == nil {
		err = cerr
	}
	if err == nil {
		err = os.Rename(s.path, p)
	}
	return mapErr(err)
}

func (s *staged) Discard() error {
	_ = s.f.Close()
	return mapErr(os.Remove(s.path))
}

func (s *staged) Close() error {
	return mapErr(s.f.Close())
}
