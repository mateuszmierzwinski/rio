package boot

import (
	"fmt"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/control"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/openrc"
)

// Handle answers one control request. Every request gets an answer, an
// error included, so a client never waits for nothing.
func (b *Boot) Handle(req control.Request) control.Response {
	if req.Op != control.OpList && req.Op != control.OpRunlevel && !openrc.ValidName(req.Name) {
		return control.Response{Error: fmt.Sprintf("%q: %v", req.Name, openrc.ErrBadName)}
	}
	switch req.Op {
	case control.OpList:
		return control.Response{Services: b.Statuses()}
	case control.OpStatus:
		return b.status(req.Name)
	case control.OpRunlevel:
		return errorOf(b.changer.Change(req.Name))
	}
	return b.run(req.Op, req.Name)
}

// run runs start, stop or restart on a known service.
func (b *Boot) run(op, name string) control.Response {
	if !b.known(name) {
		return control.Response{Error: fmt.Sprintf("%s: no such service", name)}
	}
	if code := b.runner.Run(name, op); code != 0 {
		return control.Response{Error: fmt.Sprintf("%s %s: status %d", name, op, code)}
	}
	return b.status(name)
}

// status is one service's status.
func (b *Boot) status(name string) control.Response {
	for _, st := range b.Statuses() {
		if st.Name == name {
			return control.Response{Services: []control.Status{st}}
		}
	}
	return control.Response{Error: fmt.Sprintf("%s: no such service", name)}
}

// known reports whether boot knows the service.
func (b *Boot) known(name string) bool {
	b.mu.Lock()
	defer b.mu.Unlock()
	_, ok := b.records[name]
	return ok
}

// errorOf is a response carrying err, or an empty success.
func errorOf(err error) control.Response {
	if err != nil {
		return control.Response{Error: err.Error()}
	}
	return control.Response{}
}
