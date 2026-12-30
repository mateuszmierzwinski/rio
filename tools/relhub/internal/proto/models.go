// SPDX-License-Identifier: MIT

package proto

import "mattmierzwinski.com/rio/tools/relhub/internal/manifest"

// Release is one published artifact as the index lists it. The manifest is
// signed; the description and the publish time are the hub's word only and
// are never trusted for anything but display.
type Release struct {
	manifest.Manifest
	Description string `json:"description"`
	Published   int64  `json:"published"`
	Signature   string `json:"signature"`
	KeyID       string `json:"key_id"`
}

// Program is every release of one program, newest first.
type Program struct {
	Name     string    `json:"name"`
	Releases []Release `json:"versions"`
}

// Index is the machine index: every program the hub holds.
type Index struct {
	Programs []Program `json:"programs"`
}
