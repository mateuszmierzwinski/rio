package procsource

import (
	"fmt"
	"strconv"
	"strings"
	"unicode"
)

// The parsers, each pure and each tested on both the shape it expects and
// the shapes a kernel actually produces.

// keyValues reads lines of `key: value` into a map, ignoring anything that
// is not one. A key sent twice keeps the first: a file contradicting
// itself is a defect in whoever wrote it, and taking the later value would
// hide it behind a plausible number.
func keyValues(text string) map[string]string {
	out := map[string]string{}
	for _, line := range strings.Split(text, "\n") {
		key, value, found := strings.Cut(line, ":")
		key = strings.TrimSpace(key)
		if !found || key == "" {
			continue
		}
		if _, seen := out[key]; !seen {
			out[key] = strings.TrimSpace(value)
		}
	}
	return out
}

// number is a field's value as a number, naming the field's content when
// it is not one — a parser that only said "invalid syntax" would leave the
// next reader bisecting a file.
func number(text string) (float64, error) {
	value, err := strconv.ParseFloat(strings.TrimSpace(text), 64)
	if err != nil {
		return 0, fmt.Errorf("%w: %q", ErrNotANumber, clip(text))
	}
	return value, nil
}

// kilobytes is a meminfo field in bytes. The file writes "16318656 kB",
// and its kB is 1024 bytes however the unit is spelled.
func kilobytes(fields map[string]string, name string) (float64, error) {
	text, ok := fields[name]
	if !ok {
		return 0, fmt.Errorf("%w: %s", ErrNoField, name)
	}
	value, err := number(strings.TrimSuffix(strings.TrimSpace(text), "kB"))
	if err != nil {
		return 0, err
	}
	return value * 1024, nil
}

// parseCPUTimes reads /proc/stat's aggregate line: the time that went to
// work, and the time in total.
//
// Idle and iowait are both idling — a processor waiting for a disk is not
// doing work, and counting it as busy is how a storage stall is reported
// as a CPU problem. The units are the kernel's own ticks and cancel in the
// subtraction, so their length is never needed.
func parseCPUTimes(text string) (cpuTimes, error) {
	values, err := cpuFields(text)
	if err != nil {
		return cpuTimes{}, err
	}
	times := cpuTimes{}
	for i, value := range values {
		times.total += value
		if i != 3 && i != 4 {
			times.busy += value
		}
	}
	return times, nil
}

// cpuFields is the numbers of the aggregate cpu line. A line with fewer
// than four of them cannot say what is idle, so it is no more usable than
// a missing one.
func cpuFields(text string) ([]float64, error) {
	for _, line := range strings.Split(text, "\n") {
		fields := strings.Fields(line)
		if len(fields) == 0 || fields[0] != "cpu" {
			continue
		}
		if len(fields) < 5 {
			return nil, ErrNoCPULine
		}
		return numbers(fields[1:])
	}
	return nil, ErrNoCPULine
}

// numbers is a run of fields as numbers.
func numbers(fields []string) ([]float64, error) {
	out := make([]float64, 0, len(fields))
	for _, f := range fields {
		value, err := number(f)
		if err != nil {
			return nil, err
		}
		out = append(out, value)
	}
	return out, nil
}

// maxQuoted bounds how much of a bad value is quoted back into an error.
// The text comes from a file, and a file on this board is written by a
// kernel — but an error message is still not a place to paste a kilobyte.
const maxQuoted = 32

// clip is a text short enough to put in an error message.
func clip(text string) string {
	if len(text) <= maxQuoted {
		return text
	}
	return text[:maxQuoted] + "…"
}

// count is a whole, non-negative number — a pid, a byte count, a number of
// seconds — naming the text when it is not one.
func count(text string) (uint64, error) {
	value, err := strconv.ParseUint(strings.TrimSpace(text), 10, 64)
	if err != nil {
		return 0, fmt.Errorf("%w: %q", ErrNotANumber, clip(text))
	}
	return value, nil
}

// firstLine is a text's first line, without surrounding space.
func firstLine(text string) string {
	line, _, _ := strings.Cut(text, "\n")
	return strings.TrimSpace(line)
}

// processName is a name fit for a person's terminal: control characters
// replaced and the length bounded. The kernel writes it, but the program
// chose it, so it is treated as untrusted text.
func processName(name string) string {
	clean := strings.Map(func(r rune) rune {
		if unicode.IsControl(r) {
			return '?'
		}
		return r
	}, name)
	if runes := []rune(clean); len(runes) > maxName {
		return string(runes[:maxName]) + "…"
	}
	return clean
}
