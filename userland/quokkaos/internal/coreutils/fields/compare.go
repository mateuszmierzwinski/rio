package fields

import "strings"

// comparers is how each kind of sort key compares, by its letter (0 for text).
var comparers map[byte]keyComparer

func init() {
	comparers = map[byte]keyComparer{
		0:   textComparer{},
		'n': numericComparer{},
		'g': generalComparer{},
		'h': humanComparer{},
		'M': monthComparer{},
		'V': versionComparer{},
	}
}

// textComparer orders keys byte by byte (the C locale), after -f, -d, -i.
type textComparer struct{}

// Compare orders a and b as text.
func (textComparer) Compare(a, b string, f keyFlags) int {
	return strings.Compare(textKey(a, f), textKey(b, f))
}

// numericComparer is -n.
type numericComparer struct{}

// Compare orders a and b by their leading numbers.
func (numericComparer) Compare(a, b string, _ keyFlags) int { return compareNumeric(a, b) }

// generalComparer is -g.
type generalComparer struct{}

// Compare orders a and b by their leading floating-point numbers.
func (generalComparer) Compare(a, b string, _ keyFlags) int { return compareGeneral(a, b) }

// humanComparer is -h.
type humanComparer struct{}

// Compare orders a and b by their human-readable sizes (2K, 1G).
func (humanComparer) Compare(a, b string, _ keyFlags) int { return compareHuman(a, b) }

// monthComparer is -M.
type monthComparer struct{}

// Compare orders a and b by month name.
func (monthComparer) Compare(a, b string, _ keyFlags) int {
	return compareInts(monthNumber(a), monthNumber(b))
}

// versionComparer is -V.
type versionComparer struct{}

// Compare orders a and b as version numbers.
func (versionComparer) Compare(a, b string, _ keyFlags) int { return compareVersion(a, b) }

// newSorter is the sorter for o; with no -k, the whole line is the one key.
func newSorter(o sortOptions) sorter {
	keys := o.keys
	if len(keys) == 0 {
		keys = []sortKey{{startField: 1, startChar: 1, flags: o.global}}
	}
	return sorter{o: o, keys: keys}
}

// compare orders lines a and b.
func (s sorter) compare(a, b string) int {
	if d := s.compareKeys(a, b); d != 0 || s.o.unique || s.o.stable {
		return d
	}
	d := strings.Compare(a, b)
	if s.o.global.reverse {
		return -d
	}
	return d
}

// compareKeys orders a and b by the first key on which they differ.
func (s sorter) compareKeys(a, b string) int {
	for _, k := range s.keys {
		ka, kb := extractKey(a, k, s.o.tab), extractKey(b, k, s.o.tab)
		d := comparers[k.flags.kind].Compare(ka, kb, k.flags)
		if k.flags.reverse {
			d = -d
		}
		if d != 0 {
			return d
		}
	}
	return 0
}

// outOfOrder is whether b may not follow a: it sorts before a, or (-u)
// equals it.
func (s sorter) outOfOrder(a, b string) bool {
	d := s.compare(a, b)
	return d > 0 || (s.o.unique && d == 0)
}
