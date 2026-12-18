package fileinfo

import "sort"

// entryOrders are ls's sort keys; sortNone (-U) has none.
var entryOrders = map[int]entryOrder{
	sortName:    byName{},
	sortTime:    byTime{},
	sortSize:    bySize{},
	sortExt:     byExtension{},
	sortVersion: byVersion{},
}

// byName is ls's default order: by name, byte by byte (the C locale's).
type byName struct{}

func (byName) less(a, b *lsEntry) bool { return a.name < b.name }

// byTime is -t: newest first, then by name.
type byTime struct{}

func (byTime) less(a, b *lsEntry) bool {
	ta, tb := a.info.ModTime(), b.info.ModTime()
	if !ta.Equal(tb) {
		return ta.After(tb)
	}
	return a.name < b.name
}

// bySize is -S: largest first, then by name.
type bySize struct{}

func (bySize) less(a, b *lsEntry) bool {
	if a.info.Size() != b.info.Size() {
		return a.info.Size() > b.info.Size()
	}
	return a.name < b.name
}

// byExtension is -X: by what follows the last dot, then by name.
type byExtension struct{}

func (byExtension) less(a, b *lsEntry) bool {
	ea, eb := extensionOf(a.name), extensionOf(b.name)
	if ea != eb {
		return ea < eb
	}
	return a.name < b.name
}

// byVersion is -v: numbers within names compared as numbers.
type byVersion struct{}

func (byVersion) less(a, b *lsEntry) bool { return versionLess(a.name, b.name) }

// sortEntries puts entries in the order asked: the sort key (reversed with
// -r), then with --group-directories-first the directories ahead.
func (r *lsRun) sortEntries(entries []lsEntry) {
	if order, ok := entryOrders[r.o.sortBy]; ok {
		sort.SliceStable(entries, func(i, j int) bool {
			if r.o.reverse {
				return order.less(&entries[j], &entries[i])
			}
			return order.less(&entries[i], &entries[j])
		})
	}
	if r.o.groupDirsFirst {
		sort.SliceStable(entries, func(i, j int) bool {
			return isDirLike(&entries[i]) && !isDirLike(&entries[j])
		})
	}
}

// isDirLike is whether e is a directory or a link to one.
func isDirLike(e *lsEntry) bool {
	return e.info.IsDir() || (e.targetInfo != nil && e.targetInfo.IsDir())
}
