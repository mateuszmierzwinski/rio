package fileinfo

import (
	"fmt"
	"io/fs"
	"strconv"
	"time"
	"unicode/utf8"
)

// writeListing writes entries in the chosen format; a directory's listing
// starts with its total in long format or with -s.
func (r *lsRun) writeListing(entries []lsEntry, isDir bool) {
	if isDir && (r.o.format == fmtLong || r.o.blocks) {
		r.writeTotal(entries)
	}
	if r.o.format == fmtLong {
		r.writeLong(entries)
		return
	}
	cells, lens := r.shortCells(entries)
	switch r.o.format {
	case fmtColumns, fmtAcross:
		across := r.o.format == fmtAcross
		writeGrid(r.env.Stdout, cells, lens, layoutGrid(lens, r.o.width, across), across)
	case fmtCommas:
		writeCommas(r.env.Stdout, cells, lens, r.o.width)
	default:
		for _, c := range cells {
			writeLine(r.env.Stdout, c, false)
		}
	}
}

// writeTotal writes "total N": the entries' allocated space in 1K blocks
// (or -h's units).
func (r *lsRun) writeTotal(entries []lsEntry) {
	var bytes uint64
	for i := range entries {
		bytes += allocated(&entries[i])
	}
	writeLine(r.env.Stdout, "total "+r.blockText(bytes), false)
}

// allocated is the bytes e takes on disk (its 512-byte blocks).
func allocated(e *lsEntry) uint64 {
	return uint64(max(e.meta.Blocks, 0)) * 512
}

// blockText is allocated space as ls shows it: 1K blocks, rounded up, or
// -h's units.
func (r *lsRun) blockText(bytes uint64) string {
	if r.o.human {
		return humanSize(bytes, 1024)
	}
	return strconv.FormatUint(ceilDiv(bytes, 1024), 10)
}

// shortCells is each entry as the short formats show it, with -i's inode
// and -s's size aligned before the name, and each cell's display length.
func (r *lsRun) shortCells(entries []lsEntry) ([]string, []int) {
	inodes, blocks := r.inodeTexts(entries), r.blockTexts(entries)
	wi, wb := maxLen(inodes), maxLen(blocks)
	cells, lens := make([]string, len(entries)), make([]int, len(entries))
	for i := range entries {
		c := alignedField(inodes[i], wi) + alignedField(blocks[i], wb) + r.shortName(&entries[i])
		cells[i], lens[i] = c, utf8.RuneCountInString(c)
	}
	return cells, lens
}

// alignedField is s right-aligned in width and a space; "" when width is
// 0 (the field is off).
func alignedField(s string, width int) string {
	if width == 0 {
		return ""
	}
	return fmt.Sprintf("%*s ", width, s)
}

// maxLen is the longest of texts.
func maxLen(texts []string) int {
	n := 0
	for _, t := range texts {
		n = max(n, utf8.RuneCountInString(t))
	}
	return n
}

// inodeTexts is each entry's inode number with -i, "" each without.
func (r *lsRun) inodeTexts(entries []lsEntry) []string {
	out := make([]string, len(entries))
	for i := range entries {
		if r.o.inode {
			out[i] = strconv.FormatUint(entries[i].meta.Ino, 10)
		}
	}
	return out
}

// blockTexts is each entry's allocated size with -s, "" each without.
func (r *lsRun) blockTexts(entries []lsEntry) []string {
	out := make([]string, len(entries))
	for i := range entries {
		if r.o.blocks {
			out[i] = r.blockText(allocated(&entries[i]))
		}
	}
	return out
}

// shortName is a name as the short formats show it, with its indicator.
func (r *lsRun) shortName(e *lsEntry) string {
	return displayName(e.name, r.o.quoting) + indicatorOf(e.info.Mode(), r.o.indicator)
}

// writeLong writes entries as ls -l.
func (r *lsRun) writeLong(entries []lsEntry) {
	inodes, blocks := r.inodeTexts(entries), r.blockTexts(entries)
	rows := make([]longRow, len(entries))
	for i := range entries {
		rows[i] = r.longRowOf(&entries[i])
		rows[i].inode, rows[i].blocks = inodes[i], blocks[i]
	}
	writeLongRows(r.env.Stdout, rows, longWidthsOf(rows))
}

// longRowOf is e's ls -l fields, before alignment.
func (r *lsRun) longRowOf(e *lsEntry) longRow {
	return longRow{
		mode:  modeString(e.info.Mode()),
		nlink: strconv.FormatUint(e.meta.Nlink, 10),
		owner: r.ownerText(e.meta.UID),
		group: r.groupText(e.meta.GID),
		size:  r.sizeText(e.info.Size()),
		date:  r.dateText(e.info.ModTime()),
		name:  r.longName(e),
	}
}

// longWidthsOf is the width of each aligned column over rows.
func longWidthsOf(rows []longRow) longWidths {
	var w longWidths
	for _, r := range rows {
		w.inode = max(w.inode, len(r.inode))
		w.blocks = max(w.blocks, len(r.blocks))
		w.nlink = max(w.nlink, len(r.nlink))
		w.owner = max(w.owner, utf8.RuneCountInString(r.owner))
		w.group = max(w.group, utf8.RuneCountInString(r.group))
		w.size = max(w.size, len(r.size))
	}
	return w
}

// ownerText is the owner column: a name, the number with -n, "" with -g.
func (r *lsRun) ownerText(uid int) string {
	switch {
	case r.o.noOwner:
		return ""
	case r.o.numeric:
		return strconv.Itoa(uid)
	}
	return r.names.user(uid)
}

// groupText is the group column: a name, the number with -n, "" with -o.
func (r *lsRun) groupText(gid int) string {
	switch {
	case r.o.noGroup:
		return ""
	case r.o.numeric:
		return strconv.Itoa(gid)
	}
	return r.names.group(gid)
}

// sizeText is the size column: bytes, or -h's units.
func (r *lsRun) sizeText(size int64) string {
	if r.o.human {
		return humanSize(uint64(max(size, 0)), 1024)
	}
	return strconv.FormatInt(size, 10)
}

// dateText is the date column: the recent or the old format of the style.
func (r *lsRun) dateText(t time.Time) string {
	if isRecent(t, r.now) {
		return formatStrftime(t, r.o.style.recent)
	}
	return formatStrftime(t, r.o.style.old)
}

// longName is the name column: a link as "name -> target" (the target with
// its indicator), anything else with its own.
func (r *lsRun) longName(e *lsEntry) string {
	name := displayName(e.name, r.o.quoting)
	if e.info.Mode()&fs.ModeSymlink == 0 {
		return name + indicatorOf(e.info.Mode(), r.o.indicator)
	}
	name += " -> " + displayName(e.target, r.o.quoting)
	if e.targetInfo != nil {
		name += indicatorOf(e.targetInfo.Mode(), r.o.indicator)
	}
	return name
}
