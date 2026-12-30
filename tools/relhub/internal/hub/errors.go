// SPDX-License-Identifier: MIT

package hub

import "errors"

var (
	// ErrExists means releases are immutable; that version is already published.
	ErrExists = errors.New("hub: this version is already published and cannot be replaced")
	// ErrNotFound means no such program, version or target.
	ErrNotFound = errors.New("hub: no such release")
	// ErrTooLarge means the artifact is over the hub's limit.
	ErrTooLarge = errors.New("hub: the artifact is larger than this hub accepts")
	// ErrDescription means the description is not one short line of text.
	ErrDescription = errors.New("hub: the description must be one line of at most 200 bytes")
)
