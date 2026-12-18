package files

import (
	"context"
	"errors"
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// service is Service over the Directory.
type service struct {
	dir    shares.Directory
	maxPut int64
}

// New is the file browser; maxPut caps one streamed upload.
func New(dir shares.Directory, maxPut int64) Service {
	return &service{dir: dir, maxPut: maxPut}
}

// open is a share's Tree for who over HTTP.
func (s *service) open(ctx context.Context, who auth.Principal, share string) (fsys.Tree, error) {
	return s.dir.Open(ctx, who, shares.HTTP, share)
}

func (s *service) Shares(ctx context.Context, who auth.Principal) ([]shares.View, error) {
	return s.dir.Shares(ctx, who, shares.HTTP)
}

func (s *service) List(ctx context.Context, who auth.Principal, share, dir string) (Listing, error) {
	t, err := s.open(ctx, who, share)
	if err != nil {
		return Listing{}, err
	}
	clean, err := fsys.Clean(dir)
	if err != nil {
		return Listing{}, err
	}
	entries, err := t.List(clean)
	if err != nil {
		return Listing{}, err
	}
	return Listing{Share: share, Path: clean, Perm: t.Perm(), Entries: entries}, nil
}

func (s *service) Open(ctx context.Context, who auth.Principal, share, name string) (fsys.ReadFile, fsys.Info, error) {
	t, err := s.open(ctx, who, share)
	if err != nil {
		return nil, fsys.Info{}, err
	}
	f, err := t.Open(name)
	if err != nil {
		return nil, fsys.Info{}, err
	}
	info, err := f.Stat()
	if err != nil {
		_ = f.Close()
		return nil, fsys.Info{}, err
	}
	return f, info, nil
}

func (s *service) Mkdir(ctx context.Context, who auth.Principal, share, name string) error {
	t, err := s.open(ctx, who, share)
	if err != nil {
		return err
	}
	return t.Mkdir(name)
}

func (s *service) Rename(ctx context.Context, who auth.Principal, share, from, to string) error {
	t, err := s.open(ctx, who, share)
	if err != nil {
		return err
	}
	return t.Rename(from, to)
}

func (s *service) Delete(ctx context.Context, who auth.Principal, share, name string) error {
	t, err := s.open(ctx, who, share)
	if err != nil {
		return err
	}
	return t.RemoveAll(name)
}

func (s *service) Put(ctx context.Context, who auth.Principal, share, name string, body io.Reader) (int64, error) {
	t, err := s.open(ctx, who, share)
	if err != nil {
		return 0, err
	}
	limit, err := s.putLimit(t)
	if err != nil {
		return 0, err
	}
	w, err := t.Create(name)
	if err != nil {
		return 0, err
	}
	return copyCapped(ctx, w, body, limit)
}

// putLimit is the most one streamed upload may write: the free space, and
// never more than the cap.
func (s *service) putLimit(t fsys.Tree) (int64, error) {
	if !fsys.CanWrite(t.Perm()) {
		return 0, fsys.ErrReadOnly
	}
	free, _, err := t.Usage()
	if err != nil {
		return s.maxPut, nil // free space unknown: the cap alone bounds it
	}
	return min(free, s.maxPut), nil
}

// copyCapped copies body into w and commits it, or aborts when body is
// longer than limit, the copy fails, or ctx ends — a half-received upload
// never replaces the old file.
func copyCapped(ctx context.Context, w fsys.WriteFile, body io.Reader, limit int64) (int64, error) {
	n, err := io.Copy(w, io.LimitReader(body, limit+1))
	switch {
	case err == nil && n > limit:
		err = ErrTooLarge
	case err == nil:
		err = ctx.Err()
	}
	if err != nil {
		_ = w.Abort()
		if errors.Is(err, fsys.ErrNoSpace) {
			return n, ErrTooLarge
		}
		return n, err
	}
	return n, w.Close()
}
