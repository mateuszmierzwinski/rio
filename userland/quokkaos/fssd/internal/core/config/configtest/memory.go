// Package configtest is an in-memory config.Repository for tests: the same
// copy semantics as the file store, no disk. Fail makes the next Update fail
// as a full disk would.
package configtest

import (
	"errors"
	"sync"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"
)

// ErrInjected is the failure Fail arranges.
var ErrInjected = errors.New("configtest: injected write failure")

// Memory is the in-memory repository.
type Memory struct {
	mu   sync.Mutex // protects doc and fail
	doc  config.Document
	fail bool
}

// New is a repository holding doc (normalized).
func New(doc config.Document) *Memory {
	return &Memory{doc: config.Normalize(doc)}
}

// Snapshot is a deep copy of the document.
func (m *Memory) Snapshot() config.Document {
	m.mu.Lock()
	defer m.mu.Unlock()
	return config.Clone(m.doc)
}

// Update applies fn to a copy and keeps it when fn succeeds.
func (m *Memory) Update(fn func(doc *config.Document) error) error {
	m.mu.Lock()
	defer m.mu.Unlock()
	if m.fail {
		m.fail = false
		return ErrInjected
	}
	next := config.Clone(m.doc)
	if err := fn(&next); err != nil {
		return err
	}
	m.doc = config.Normalize(next)
	return nil
}

// Fail makes the next Update fail.
func (m *Memory) Fail() {
	m.mu.Lock()
	defer m.mu.Unlock()
	m.fail = true
}
