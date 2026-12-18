// Package config is the shape of fssd's configuration and the repository
// every service reads and changes it through. The services own the rules
// (who may be created, what a share may name); this package owns only the
// document and the copy semantics that keep concurrent readers safe.
package config

// Repository holds the configuration document.
//
// Snapshot is a deep copy: a caller may keep or change it without affecting
// anyone else. Update runs fn on a deep copy and, when fn succeeds, writes
// the result durably and makes it current — all under one lock, so two
// panel requests changing users at once cannot lose either change. When fn
// or the write fails, nothing changes.
type Repository interface {
	Snapshot() Document
	Update(fn func(doc *Document) error) error
}
