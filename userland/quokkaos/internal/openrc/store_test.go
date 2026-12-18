package openrc

import (
	"sort"
	"sync"
)

// memStore is an in-memory StateStore.
type memStore struct {
	mu     sync.Mutex
	states map[string]State
	values map[string]string
}

func newMemStore() *memStore {
	return &memStore{states: map[string]State{}, values: map[string]string{}}
}

func (m *memStore) Mark(name string, st State) error {
	m.mu.Lock()
	defer m.mu.Unlock()
	if !ValidName(name) {
		return ErrBadName
	}
	m.states[name] = st
	return nil
}

func (m *memStore) StateOf(name string) State {
	m.mu.Lock()
	defer m.mu.Unlock()
	if st, ok := m.states[name]; ok {
		return st
	}
	return Stopped
}

func (m *memStore) SetValue(name, key, value string) error {
	m.mu.Lock()
	defer m.mu.Unlock()
	m.values[name+"/"+key] = value
	return nil
}

func (m *memStore) Value(name, key string) (string, bool) {
	m.mu.Lock()
	defer m.mu.Unlock()
	v, ok := m.values[name+"/"+key]
	return v, ok
}

func (m *memStore) List(st State) []string {
	m.mu.Lock()
	defer m.mu.Unlock()
	var out []string
	for name, s := range m.states {
		if s == st {
			out = append(out, name)
		}
	}
	sort.Strings(out)
	return out
}
