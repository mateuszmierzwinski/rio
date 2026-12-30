// SPDX-License-Identifier: MIT

package client

import "errors"

var (
	// ErrNoRelease means the hub offers no release of that program for this target.
	ErrNoRelease = errors.New("rio-get: the hub has no release of this program for this machine")
	// ErrForeignRelease means the hub listed another program's release under this name.
	ErrForeignRelease = errors.New("rio-get: the hub presents another program's release under this name")
	// ErrNotNewer means rollback protection; the offered version is not above the installed one.
	ErrNotNewer = errors.New("rio-get: the offered version is not newer than the installed one (use -force to install it anyway)")
	// ErrNotInstalled means there is no record of that program.
	ErrNotInstalled = errors.New("rio-get: this program was not installed by rio-get")
)
