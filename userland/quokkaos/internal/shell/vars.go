package shell

import (
	"sort"
	"strings"
)

// varStore is a shell's variables. Scoping is dynamic, as in every sh: a
// function's `local` saves the caller's variable in the function's frame
// and the frame puts it back on return, so a function sees its callers'
// locals.
type varStore struct {
	vars   map[string]*variable
	frames []*frame
}

// newVarStore holds the environment, every variable of it exported.
func newVarStore(environ []string) *varStore {
	v := &varStore{vars: map[string]*variable{}}
	for _, kv := range environ {
		if k, val, ok := strings.Cut(kv, "="); ok && isName(k) {
			v.vars[k] = &variable{value: val, set: true, exported: true}
		}
	}
	return v
}

// get is a variable's value and whether it is set.
func (v *varStore) get(name string) (string, bool) {
	x := v.vars[name]
	if x == nil || !x.set {
		return "", false
	}
	return x.value, true
}

// lookup is the variable itself, nil when it has never been declared.
func (v *varStore) lookup(name string) *variable { return v.vars[name] }

// set assigns a value, keeping the variable's attributes; export makes it
// exported as well (set -a, or a prefix assignment).
func (v *varStore) set(name, value string, export bool) error {
	x := v.vars[name]
	if x == nil {
		x = &variable{}
		v.vars[name] = x
	}
	if x.readonly {
		return errReadonly
	}
	x.value, x.set = value, true
	x.exported = x.exported || export
	return nil
}

// unset removes a variable; a readonly one cannot be.
func (v *varStore) unset(name string) error {
	if x := v.vars[name]; x != nil && x.readonly {
		return errReadonly
	}
	delete(v.vars, name)
	return nil
}

// declare makes sure a variable exists (unset when new) so attributes can
// be put on it.
func (v *varStore) declare(name string) *variable {
	x := v.vars[name]
	if x == nil {
		x = &variable{}
		v.vars[name] = x
	}
	return x
}

// pushFrame opens a scope.
func (v *varStore) pushFrame() { v.frames = append(v.frames, &frame{saved: map[string]*variable{}}) }

// popFrame closes the innermost scope, restoring what it shadowed.
func (v *varStore) popFrame() {
	f := v.frames[len(v.frames)-1]
	v.frames = v.frames[:len(v.frames)-1]
	for name, old := range f.saved {
		if old == nil {
			delete(v.vars, name)
		} else {
			v.vars[name] = old
		}
	}
}

// shadow saves a variable in the innermost frame (once) and replaces it with
// a fresh, unset one: `local name`. ok is false outside any frame.
func (v *varStore) shadow(name string) (*variable, bool) {
	if len(v.frames) == 0 {
		return nil, false
	}
	f := v.frames[len(v.frames)-1]
	if _, done := f.saved[name]; !done {
		f.saved[name] = v.vars[name]
		v.vars[name] = &variable{}
	}
	return v.vars[name], true
}

// environ is the exported, set variables as KEY=VALUE, sorted.
func (v *varStore) environ() []string {
	out := make([]string, 0, len(v.vars))
	for k, x := range v.vars {
		if x.exported && x.set {
			out = append(out, k+"="+x.value)
		}
	}
	sort.Strings(out)
	return out
}

// names are the variable names, sorted.
func (v *varStore) names() []string {
	out := make([]string, 0, len(v.vars))
	for k := range v.vars {
		out = append(out, k)
	}
	sort.Strings(out)
	return out
}

// clone is a deep copy, for a subshell.
func (v *varStore) clone() *varStore {
	c := &varStore{vars: make(map[string]*variable, len(v.vars))}
	for k, x := range v.vars {
		cp := *x
		c.vars[k] = &cp
	}
	for _, f := range v.frames {
		cf := &frame{saved: make(map[string]*variable, len(f.saved))}
		for k, x := range f.saved {
			if x != nil {
				cp := *x
				x = &cp
			}
			cf.saved[k] = x
		}
		c.frames = append(c.frames, cf)
	}
	return c
}
