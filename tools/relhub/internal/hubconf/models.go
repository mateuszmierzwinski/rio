// SPDX-License-Identifier: MIT

// Package hubconf reads rio-get's configuration file: "key = value" lines,
// '#' for comments.
//
//	hub    = http://192.168.86.119:8140     the hub (required)
//	keys   = /etc/rio/hub-keys.d            trusted publisher public keys
//	root   = /usr/bin                       where programs are installed
//	state  = /var/lib/rio-get               what is installed, per program
//	target = riscv64                        this machine's architecture
package hubconf

// Config is rio-get's configuration.
type Config struct {
	Hub    string
	Keys   string
	Root   string
	State  string
	Target string
}

// The defaults of a board.
const (
	DefaultPath  = "/etc/rio/hub.conf"
	DefaultKeys  = "/etc/rio/hub-keys.d"
	DefaultRoot  = "/usr/bin"
	DefaultState = "/var/lib/rio-get"
)
