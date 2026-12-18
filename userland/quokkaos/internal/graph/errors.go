package graph

import (
	"fmt"
	"strings"
)

// CycleError names the cycle by service, in order, closing back on itself.
//
// The names are the requirement: an admin reading "a -> b -> c -> a" can see
// which edge to remove, where "a dependency cycle was detected" sends them
// to read every file.
type CycleError struct {
	Names []string
}

func (e *CycleError) Error() string {
	return "dependency cycle: " + strings.Join(e.Names, " -> ")
}

// MaskedError is a hard dependency on a masked service.
//
// Masked means never started, even as a dependency — so a dependent cannot
// quietly pull it in, and must fail saying exactly this.
type MaskedError struct {
	Service string
	On      string
}

func (e *MaskedError) Error() string {
	return fmt.Sprintf("%s needs %s, which is masked", e.Service, e.On)
}

// UnknownError is a hard dependency on a name nothing provides.
type UnknownError struct {
	Service string
	On      string
}

func (e *UnknownError) Error() string {
	return fmt.Sprintf("%s needs %s, which no service provides", e.Service, e.On)
}

// BlockedError is a service whose prerequisite was itself refused.
//
// It carries the reason rather than restating it, so the root cause appears
// once and the chain to it is visible.
type BlockedError struct {
	Service string
	On      string
	Because error
}

func (e *BlockedError) Error() string {
	return fmt.Sprintf("%s cannot start because %s cannot: %v", e.Service, e.On, e.Because)
}

func (e *BlockedError) Unwrap() error { return e.Because }
