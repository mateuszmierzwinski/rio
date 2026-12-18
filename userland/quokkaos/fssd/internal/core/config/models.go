package config

import (
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// CurrentVersion is the configuration document's schema version.
const CurrentVersion = 1

// Document is the whole of fssd's configuration: one JSON file, read at
// start and rewritten (atomically) on every change made in the panel.
type Document struct {
	Version   int                                `json:"version"`
	Users     []User                             `json:"users"`
	Shares    []Share                            `json:"shares"`
	Protocols map[shares.Protocol]ProtocolConfig `json:"protocols"`
	// BootShare is the share TFTP serves ("" for none).
	BootShare string      `json:"boot_share"`
	Drives    []DrivePref `json:"drives"`
}

// User is one account. Hash is a bcrypt hash; S3Secret is the S3 secret
// sealed (AES-256-GCM) under the state directory's key file. Neither ever
// leaves the configuration file.
type User struct {
	Name        string    `json:"name"`
	Hash        string    `json:"hash"`
	Admin       bool      `json:"admin"`
	S3AccessKey string    `json:"s3_access_key"`
	S3Secret    string    `json:"s3_secret_sealed"`
	Created     time.Time `json:"created"`
}

// Access is what a grant allows, as it is written in the file.
type Access string

// The two grants a user can have on a share.
const (
	AccessRead  Access = "read"
	AccessWrite Access = "write"
)

// Share is a directory on a drive, offered over some protocols to some
// users. Drive is the drive's stable ID; Path is relative to its mount point.
type Share struct {
	Name      string            `json:"name"`
	Drive     string            `json:"drive"`
	Path      string            `json:"path"`
	Protocols []shares.Protocol `json:"protocols"`
	Grants    map[string]Access `json:"grants"`
}

// ProtocolConfig is one protocol's global settings. It is comparable, so the
// supervisor restarts a server exactly when its settings changed. Fields a
// protocol does not use stay zero.
type ProtocolConfig struct {
	Enabled    bool   `json:"enabled"`
	Port       int    `json:"port"`
	PassiveMin int    `json:"passive_min,omitempty"`
	PassiveMax int    `json:"passive_max,omitempty"`
	PublicHost string `json:"public_host,omitempty"`
	Region     string `json:"region,omitempty"`
}

// DrivePref is what fssd remembers about a drive: whether to mount it at
// start, and how.
type DrivePref struct {
	ID        string `json:"id"`
	Automount bool   `json:"automount"`
	ReadOnly  bool   `json:"read_only"`
}
