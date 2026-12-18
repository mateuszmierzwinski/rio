// Package shares is the contract between the protocols and the configured
// shares: which shares a caller sees over a protocol, and the confined Tree
// of one of them. The protocols never read the configuration themselves.
package shares

import (
	"context"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

// Directory answers for the shares.
//
// A share that does not exist, is not enabled for the protocol, or is not
// shared with the caller is the same ErrNoShare: a caller cannot probe for
// the names of shares it may not use. Settings are read on every call, so a
// change in the panel applies to the next request.
type Directory interface {
	// Shares lists what the caller may use over proto, sorted by name.
	Shares(ctx context.Context, who auth.Principal, proto Protocol) ([]View, error)
	// Open is one share as the caller may use it over proto.
	Open(ctx context.Context, who auth.Principal, proto Protocol, share string) (fsys.Tree, error)
	// Boot is the share TFTP serves, read-only and to anyone (a machine
	// booting has no password to give). ErrNoShare when none is chosen.
	Boot(ctx context.Context) (fsys.Tree, error)
}
