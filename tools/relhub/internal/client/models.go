// SPDX-License-Identifier: MIT

package client

import (
	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
	"mattmierzwinski.com/rio/tools/relhub/internal/trust"
)

// Ports are the adapters the core works through.
type Ports struct {
	Hub   Hub
	Ring  trust.Ring
	Files Files
	State State
	Clock Clock
}

// Record is what the state directory keeps about an installed program: the
// signed manifest it was installed from and the signature that vouched for it.
type Record struct {
	manifest.Manifest
	Signature string `json:"signature"`
	KeyID     string `json:"key_id"`
	Installed int64  `json:"installed"`
}

// Row is one line of `rio-get list`.
type Row struct {
	Name        string
	Available   string
	Installed   string
	Description string
}

// Result is what happened to one program.
type Result struct {
	Name     string
	Version  string
	Previous string
	Outcome  string
}

// The outcomes of a Result.
const (
	OutcomeInstalled = "installed"
	OutcomeUpdated   = "updated"
	OutcomeCurrent   = "up to date"
	OutcomeVerified  = "verified"
	OutcomeFailed    = "failed"
)
