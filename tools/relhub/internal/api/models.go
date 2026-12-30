// SPDX-License-Identifier: MIT

package api

import (
	"net"
	"time"
)

// Config is what the controller is told at start.
type Config struct {
	// MaxArtifact is the largest artifact accepted, in bytes.
	MaxArtifact int64
	// Allowed are the networks served besides this machine; none means all.
	Allowed []*net.IPNet
}

// Limits are the server's time limits: how long a caller may take to send
// its headers, to send its whole request, to read the answer, and to sit idle.
type Limits struct {
	ReadHeader time.Duration
	Read       time.Duration
	Write      time.Duration
	Idle       time.Duration
}

// programRow is one program on the release page.
type programRow struct {
	Name        string
	Version     string
	Description string
	Size        string
	Date        string
}

// indexPage is the release page.
type indexPage struct {
	Programs []programRow
}

// releaseRow is one release on a program's page.
type releaseRow struct {
	Version     string
	Target      string
	Description string
	Size        string
	Date        string
	SHA256      string
	KeyID       string
	Download    string
}

// programPage is one program's page.
type programPage struct {
	Name     string
	Releases []releaseRow
}

// errorResponse is the body of a refused API call.
type errorResponse struct {
	Error string `json:"error"`
}

// refusal pairs an error of the core with the status it is answered by.
type refusal struct {
	cause  error
	status int
}
