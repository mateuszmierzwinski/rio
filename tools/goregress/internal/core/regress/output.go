package regress

import (
	"encoding/json"
	"fmt"
	"io"
)

// WriteJSON writes the report as indented JSON (the B6.5 result file).
func WriteJSON(w io.Writer, r Report) error {
	enc := json.NewEncoder(w)
	enc.SetIndent("", "  ")
	return enc.Encode(r)
}

// WriteSummary writes one line per check and a verdict line, for a person.
func WriteSummary(w io.Writer, r Report) error {
	for _, res := range r.Results {
		mark := "PASS"
		if !res.Pass {
			mark = "FAIL"
		}
		if _, err := fmt.Fprintf(w, "%s  %-34s %6d ms  %s\n", mark, res.Name, res.DurationMS, res.Detail); err != nil {
			return err
		}
	}
	verdict := "PASS"
	if !r.Pass {
		verdict = "FAIL"
	}
	_, err := fmt.Fprintf(w, "goregress: %s — %d passed, %d failed (board %s, booted %t)\n",
		verdict, r.Passed, r.Failed, r.Board, r.Booted)
	return err
}
