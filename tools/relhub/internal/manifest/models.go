// SPDX-License-Identifier: MIT

// Package manifest is the canonical description of one release: what a
// publisher signs and what a board checks before it installs anything.
//
// It is pure and shared by the hub, relsign and rio-get, so the three cannot
// disagree about the signed bytes or about which names are acceptable.
package manifest

// Manifest names one artifact exactly: every field is covered by the
// publisher's signature, so none of them can be changed by a hub.
type Manifest struct {
	Name    string `json:"name"`
	Version string `json:"version"`
	Target  string `json:"target"`
	SHA256  string `json:"sha256"`
	Size    int64  `json:"size"`
}
