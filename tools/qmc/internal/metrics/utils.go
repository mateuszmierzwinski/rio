package metrics

// The atomic transforms the collector is built from. None of them knows
// about transport, and none of them reads a file or a clock: given a
// source's declarations and whatever it answered, they decide what the
// snapshot says.

// join pairs every metric a source declares with the sample that came back
// for it, and marks the rest unavailable.
func join(src Source, samples []Sample) []Reading {
	have := samplesByKey(samples)
	out := make([]Reading, 0, len(src.Provides()))
	for _, d := range src.Provides() {
		s, ok := have[d.Key]
		if !ok {
			out = append(out, unavailable(d, src.Name(), ErrNoValue.Error()))
			continue
		}
		out = append(out, available(d, src.Name(), s))
	}
	return out
}

// allUnavailable is every metric a source declares, with one reason: the
// source itself failed, so none of its numbers exist.
func allUnavailable(src Source, reason string) []Reading {
	out := make([]Reading, 0, len(src.Provides()))
	for _, d := range src.Provides() {
		out = append(out, unavailable(d, src.Name(), reason))
	}
	return out
}

// samplesByKey indexes what a source answered. A key sent twice keeps the
// first: a source contradicting itself is a defect in the source, and
// taking the later value would hide it behind a plausible number.
func samplesByKey(samples []Sample) map[string]Sample {
	out := make(map[string]Sample, len(samples))
	for _, s := range samples {
		if _, seen := out[s.Key]; !seen {
			out[s.Key] = s
		}
	}
	return out
}

// available is a reading that has a value.
func available(d Descriptor, source string, s Sample) Reading {
	return Reading{Descriptor: d, Source: source, Available: true, Value: s.Value, Note: s.Note}
}

// unavailable is a reading that has none, and says why. Value stays zero
// and Available says not to read it; nothing downstream may draw it.
func unavailable(d Descriptor, source, reason string) Reading {
	return Reading{Descriptor: d, Source: source, Available: false, Note: reason}
}

// Percent is part of whole as a percentage, and whether the question had an
// answer at all. A whole of zero is not 0 % and not 100 % — it is a
// machine that has reported no memory, which is a missing measurement
// rather than a full or an empty one.
func Percent(part, whole float64) (float64, bool) {
	if whole <= 0 || part < 0 {
		return 0, false
	}
	return min(part/whole*100, 100), true
}
