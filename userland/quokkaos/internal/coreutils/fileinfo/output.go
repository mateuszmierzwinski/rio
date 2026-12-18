package fileinfo

import (
	"fmt"
	"io"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// usageError prints "cmd: msg" and is the error that makes status 2.
func usageError(env *coreutils.Env, cmd, msg string) error {
	_, _ = fmt.Fprintf(env.Stderr, "%s: %s\n", cmd, msg)
	return getopt.ErrUsage
}

// missingOperand is usageError for a command given no operand.
func missingOperand(env *coreutils.Env, cmd string) error {
	return usageError(env, cmd, coreutils.ErrMissingOperand.Error())
}

// extraOperand is usageError for an operand a command does not take.
func extraOperand(env *coreutils.Env, cmd, operand string) error {
	return usageError(env, cmd, fmt.Sprintf("%v %s", coreutils.ErrExtraOperand, coreutils.QuoteAlways(operand)))
}

// terminator is the end of an output line: a newline, or NUL with -z.
func terminator(zero bool) string {
	if zero {
		return "\x00"
	}
	return "\n"
}

// writeLine writes s and its terminator.
func writeLine(w io.Writer, s string, zero bool) {
	_, _ = io.WriteString(w, s+terminator(zero))
}

// writeGrid writes cells (of display lengths lens) in the columns layout
// gives: down the columns for -C, along the rows for -x.
func writeGrid(w io.Writer, cells []string, lens []int, layout gridLayout, across bool) {
	rows := (len(cells) + layout.cols - 1) / layout.cols
	for row := 0; row < rows; row++ {
		var line []int
		for col := 0; col < layout.cols; col++ {
			if i := gridIndex(row, col, rows, layout.cols, across); i < len(cells) {
				line = append(line, i)
			}
		}
		writeGridRow(w, cells, lens, layout.widths, line)
	}
}

// gridIndex is which cell sits at row, col.
func gridIndex(row, col, rows, cols int, across bool) int {
	if across {
		return row*cols + col
	}
	return col*rows + row
}

// writeGridRow writes one row of cells, each padded to its column with
// GNU's tabs and spaces, the last not padded.
func writeGridRow(w io.Writer, cells []string, lens []int, widths []int, line []int) {
	var b strings.Builder
	pos := 0
	for col, i := range line {
		b.WriteString(cells[i])
		if col+1 < len(line) {
			b.WriteString(indentText(pos+lens[i], pos+widths[col]))
			pos += widths[col]
		}
	}
	b.WriteByte('\n')
	_, _ = io.WriteString(w, b.String())
}

// writeCommas writes cells as ls -m: separated by ", ", a line broken
// before a cell that would reach width.
func writeCommas(w io.Writer, cells []string, lens []int, width int) {
	if len(cells) == 0 {
		return
	}
	var b strings.Builder
	pos := 0
	for i, c := range cells {
		if i > 0 {
			pos = commaSeparator(&b, pos, lens[i], width)
		}
		b.WriteString(c)
		pos += lens[i]
	}
	b.WriteByte('\n')
	_, _ = io.WriteString(w, b.String())
}

// commaSeparator writes the ", " or ",\n" before a cell of length n at
// column pos, and returns the column the cell starts at.
func commaSeparator(b *strings.Builder, pos, n, width int) int {
	if pos+n+2 < width {
		b.WriteString(", ")
		return pos + 2
	}
	b.WriteString(",\n")
	return 0
}

// writeLongRows writes ls -l's rows with their columns aligned: numbers to
// the right, owner and group to the left.
func writeLongRows(w io.Writer, rows []longRow, wd longWidths) {
	for _, r := range rows {
		var b strings.Builder
		writeOptionalField(&b, r.inode, wd.inode)
		writeOptionalField(&b, r.blocks, wd.blocks)
		fmt.Fprintf(&b, "%s %*s ", r.mode, wd.nlink, r.nlink)
		writeOwnerField(&b, r.owner, wd.owner)
		writeOwnerField(&b, r.group, wd.group)
		fmt.Fprintf(&b, "%*s %s %s\n", wd.size, r.size, r.date, r.name)
		_, _ = io.WriteString(w, b.String())
	}
}

// writeOptionalField writes a right-aligned column that -i or -s adds;
// nothing when width is 0 (the column is off).
func writeOptionalField(b *strings.Builder, s string, width int) {
	if width > 0 {
		fmt.Fprintf(b, "%*s ", width, s)
	}
}

// writeOwnerField writes a left-aligned owner or group column; nothing
// when width is 0 (-g or -o turned it off).
func writeOwnerField(b *strings.Builder, s string, width int) {
	if width > 0 {
		fmt.Fprintf(b, "%-*s ", width, s)
	}
}

// writeTable writes df's table: each column as wide as its widest cell or
// its least width, one space between, the last column not padded.
func writeTable(w io.Writer, cols []dfColumn, rows [][]string) {
	widths := tableWidths(cols, rows)
	all := append([][]string{headings(cols)}, rows...)
	for _, row := range all {
		var b strings.Builder
		for i, cell := range row {
			b.WriteString(tableCell(cell, widths[i], cols[i].right, i == len(row)-1))
		}
		b.WriteByte('\n')
		_, _ = io.WriteString(w, b.String())
	}
}

// tableCell is one cell padded to width, followed by the separating
// space unless it is the last.
func tableCell(cell string, width int, right, last bool) string {
	if last {
		return cell
	}
	if right {
		return fmt.Sprintf("%*s ", width, cell)
	}
	return fmt.Sprintf("%-*s ", width, cell)
}

// headings is the columns' headings, as a row.
func headings(cols []dfColumn) []string {
	out := make([]string, len(cols))
	for i, c := range cols {
		out[i] = c.heading
	}
	return out
}

// tableWidths is each column's width over its heading, cells and least width.
func tableWidths(cols []dfColumn, rows [][]string) []int {
	widths := make([]int, len(cols))
	for i, c := range cols {
		widths[i] = max(c.minWidth, len(c.heading))
	}
	for _, row := range rows {
		for i, cell := range row {
			widths[i] = max(widths[i], len(cell))
		}
	}
	return widths
}
