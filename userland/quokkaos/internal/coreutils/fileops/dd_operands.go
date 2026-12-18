package fileops

import (
	"errors"
	"fmt"
	"strings"
	"sync"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// ddOperand sets one key=value operand of dd into its options.
type ddOperand interface {
	set(o *ddOptions, value string) error
}

// ddFileOperand is if= or of=.
type ddFileOperand struct{ output bool }

// ddBlockOperand is bs=, ibs= or obs=, by which ('b', 'i' or 'o').
type ddBlockOperand struct{ which byte }

// ddCountOperand is count=, skip= or seek=, by which ('c', 'k' or 'e').
type ddCountOperand struct{ which byte }

// ddConvOperand is conv=.
type ddConvOperand struct{}

// ddStatusOperand is status=.
type ddStatusOperand struct{}

var (
	ddOperandsOnce sync.Once
	ddOperands     map[string]ddOperand
)

// ddOperandTable is dd's operands by key, built once.
func ddOperandTable() map[string]ddOperand {
	ddOperandsOnce.Do(func() {
		ddOperands = map[string]ddOperand{
			"if": ddFileOperand{}, "of": ddFileOperand{output: true},
			"bs": ddBlockOperand{which: 'b'}, "ibs": ddBlockOperand{which: 'i'}, "obs": ddBlockOperand{which: 'o'},
			"count": ddCountOperand{which: 'c'}, "skip": ddCountOperand{which: 'k'}, "seek": ddCountOperand{which: 'e'},
			"conv": ddConvOperand{}, "status": ddStatusOperand{},
		}
	})
	return ddOperands
}

// set stores the file name.
func (f ddFileOperand) set(o *ddOptions, v string) error {
	if f.output {
		o.outFile = v
	} else {
		o.inFile = v
	}
	return nil
}

// set stores a block size, which must be positive.
func (b ddBlockOperand) set(o *ddOptions, v string) error {
	n, err := parseDDSize(v)
	if err != nil || n <= 0 {
		return badOperand(errBadNumber, v)
	}
	switch b.which {
	case 'b':
		o.ibs, o.obs, o.bsGiven = n, n, true
	case 'i':
		o.ibs = n
	default:
		o.obs = n
	}
	return nil
}

// set stores a count of blocks.
func (c ddCountOperand) set(o *ddOptions, v string) error {
	n, err := parseDDSize(v)
	if err != nil {
		return badOperand(errBadNumber, v)
	}
	switch c.which {
	case 'c':
		o.count = n
	case 'k':
		o.skip = n
	default:
		o.seek = n
	}
	return nil
}

// set reads the conversions.
func (ddConvOperand) set(o *ddOptions, v string) error {
	c, err := parseConv(v, o.conv)
	if errors.Is(err, errBadConv) {
		return badOperand(errBadConv, v)
	}
	if err != nil {
		return err
	}
	o.conv = c
	return nil
}

// set checks the status level.
func (ddStatusOperand) set(o *ddOptions, v string) error {
	s, err := parseStatusLevel(v)
	if err != nil {
		return badOperand(errBadStatus, v)
	}
	o.status = s
	return nil
}

// parseDD reads dd's key=value operands; bs= wins over ibs= and obs=.
func parseDD(args []string) (ddOptions, error) {
	o := ddOptions{ibs: ddDefaultBlock, obs: ddDefaultBlock, count: -1, status: "default"}
	table := ddOperandTable()
	var bs string
	for _, a := range args {
		key, value, ok := strings.Cut(a, "=")
		h, known := table[key]
		if !ok || !known {
			return o, fmt.Errorf("%w %s", errBadOperand, coreutils.QuoteAlways(a))
		}
		if key == "bs" {
			bs = value
		}
		if err := h.set(&o, value); err != nil {
			return o, err
		}
	}
	if bs != "" {
		return o, table["bs"].set(&o, bs)
	}
	return o, nil
}

// badOperand is a refused dd operand value: the error with the value quoted.
func badOperand(err error, v string) error {
	return fmt.Errorf("%w: %s", err, coreutils.QuoteAlways(v))
}
