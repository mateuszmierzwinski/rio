package areas

import (
	"fmt"
	"strings"
)

type loader struct {
	configs Configs
	hasher  Hasher
	policy  Policy
}

// NewLoader wires the core to its ports.
func NewLoader(c Configs, h Hasher, p Policy) Loader {
	return &loader{configs: c, hasher: h, policy: p}
}

// Load measures and writes every entry. A line that fails is reported and the
// rest still load: one package's broken file must not take the system's names
// away. An error only when the configuration cannot be read at all.
func (l *loader) Load() (Report, error) {
	lines, err := l.configs.Lines()
	if err != nil {
		return Report{}, err
	}
	var r Report
	for _, c := range lines {
		if isBlank(c.Text) {
			continue
		}
		if err := l.loadOne(c.Text); err != nil {
			r.Problems = append(r.Problems, Problem{File: c.File, Number: c.Number, Err: err})
			continue
		}
		r.Loaded++
	}
	return r, nil
}

func (l *loader) loadOne(text string) error {
	line, err := l.measure(text)
	if err != nil {
		return err
	}
	return l.policy.Write(line)
}

// measure is the kernel's line for an entry: each member's program hashed as
// installed, unless it carries a hash already or is marked by path.
func (l *loader) measure(text string) (string, error) {
	words := strings.Fields(text)
	if entryKind(words) == "" {
		return "", ErrEntry
	}
	for i, w := range words[2:] {
		if !isMember(w) {
			continue
		}
		out, err := l.measureMember(w)
		if err != nil {
			return "", err
		}
		words[i+2] = out
	}
	return strings.Join(words, " "), nil
}

func (l *loader) measureMember(word string) (string, error) {
	path, byPath, hashed := memberPath(word)
	if !strings.HasPrefix(path, "/") {
		return "", ErrMember
	}
	if byPath {
		return memberRole(word) + path, nil
	}
	if hashed {
		return word, nil
	}
	sum, err := l.hasher.Hash(path)
	if err != nil {
		return "", fmt.Errorf("measuring %s: %w", path, err)
	}
	return withHash(word, sum), nil
}
