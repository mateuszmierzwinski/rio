// SPDX-License-Identifier: MIT

package client

import (
	"fmt"
	"io"
	"text/tabwriter"
)

// absent stands in a column for "none".
const absent = "-"

// WriteRows prints `rio-get list`.
func WriteRows(w io.Writer, rows []Row) error {
	table := tabwriter.NewWriter(w, 0, 0, 2, ' ', 0)
	if _, err := fmt.Fprintln(table, "PROGRAM\tAVAILABLE\tINSTALLED\tDESCRIPTION"); err != nil {
		return err
	}
	for _, row := range rows {
		if _, err := fmt.Fprintf(table, "%s\t%s\t%s\t%s\n", row.Name, orAbsent(row.Available), orAbsent(row.Installed), row.Description); err != nil {
			return err
		}
	}
	return table.Flush()
}

// WriteResults prints what happened to each program, one line each.
func WriteResults(w io.Writer, results []Result) error {
	for _, result := range results {
		if _, err := fmt.Fprintln(w, resultLine(result)); err != nil {
			return err
		}
	}
	return nil
}

// resultLine is one program's outcome as a sentence.
func resultLine(result Result) string {
	line := fmt.Sprintf("%s: %s", Printable(result.Name), result.Outcome)
	if result.Version != "" {
		line += " " + result.Version
	}
	if result.Previous != "" && result.Previous != result.Version {
		line += " (was " + result.Previous + ")"
	}
	return line
}

// orAbsent is text, or the mark for none.
func orAbsent(text string) string {
	if text == "" {
		return absent
	}
	return text
}
