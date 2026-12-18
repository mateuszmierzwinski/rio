// Package files is the panel's file browser and HTTP file access: what a
// signed-in user may see and do in the shares granted to them over HTTP.
// Everything goes through shares.Directory and fsys.Tree, so the confinement
// and permission rules are the ones every protocol has.
package files

import (
	"context"
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// Service is the file browser.
type Service interface {
	Shares(ctx context.Context, who auth.Principal) ([]shares.View, error)
	List(ctx context.Context, who auth.Principal, share, dir string) (Listing, error)
	// Open is a file to download; the caller closes it.
	Open(ctx context.Context, who auth.Principal, share, name string) (fsys.ReadFile, fsys.Info, error)
	Mkdir(ctx context.Context, who auth.Principal, share, name string) error
	Rename(ctx context.Context, who auth.Principal, share, from, to string) error
	// Delete removes a file or a directory with everything in it.
	Delete(ctx context.Context, who auth.Principal, share, name string) error
	// Put streams body into a new version of a file, at most the volume's
	// free space and the service's cap; it answers the bytes written.
	Put(ctx context.Context, who auth.Principal, share, name string, body io.Reader) (int64, error)
}
