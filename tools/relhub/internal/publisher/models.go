// SPDX-License-Identifier: MIT

package publisher

// Ports are the adapters the core works through.
type Ports struct {
	Secrets   Secrets
	KeyWriter KeyWriter
	Artifacts Artifacts
	Uploader  Uploader
}

// Request is what the publisher says about a release; the size and the
// digest are measured, not said.
type Request struct {
	Name        string
	Version     string
	Target      string
	File        string
	Description string
}

// KeyPair is where a new key pair was written, and its id.
type KeyPair struct {
	ID          string
	PrivatePath string
	PublicPath  string
}
