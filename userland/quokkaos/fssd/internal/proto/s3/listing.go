package s3

import (
	"errors"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

// walker produces one page of a listing by walking a share depth-first in
// key order. Siblings are visited sorted by entrySortName, which makes the
// depth-first order exactly S3's lexicographic key order; a subtree that
// lies wholly before the marker, outside the prefix, or inside one rolled-
// up common prefix is never entered. An empty directory is listed as its
// folder-marker key "dir/". At most limit entries are visited per page:
// past it the page ends early, truncated, and the next continues where
// this one stopped.
type walker struct {
	tree       fsys.Tree
	q          listQuery
	res        listResult
	visits     int
	limit      int
	stop       bool
	lastPrefix string
	processed  string
}

// listObjects is one page of tree's keys under q.
func listObjects(tree fsys.Tree, q listQuery, limit int) (listResult, error) {
	w := &walker{tree: tree, q: q, limit: limit}
	_, err := w.walkDir(listStartDir(q.prefix))
	return w.res, err
}

// walkDir visits one directory's entries and answers how many it has. A
// directory that is not there (or a name no Tree accepts) lists nothing.
func (w *walker) walkDir(dir string) (int, error) {
	entries, err := w.tree.List(dir)
	if errors.Is(err, fsys.ErrNotFound) || errors.Is(err, fsys.ErrNotDir) || errors.Is(err, fsys.ErrInvalidName) {
		return 0, nil
	}
	if err != nil {
		return 0, err
	}
	sortByKeyOrder(entries)
	for _, e := range entries {
		if w.stop {
			break
		}
		if err := w.visit(dir, e); err != nil {
			return len(entries), err
		}
	}
	return len(entries), nil
}

// visit handles one entry. Entries outside the prefix or wholly before the
// marker are passed over without counting; a directory not rolled up is
// walked into (not counted either); a file or a rolled-up directory counts
// towards the walk limit — so every counted entry is progress, and a page
// cut at the limit always ends past where it began.
func (w *walker) visit(dir string, e fsys.Info) error {
	key := fsys.Join(dir, e.Name)
	if e.Dir {
		key += "/"
	}
	if !keyRelevant(key, w.q.prefix, e.Dir) || w.beforeMarker(key, e.Dir) {
		return nil
	}
	if e.Dir && !w.rollsUp(key) {
		return w.descend(key, e)
	}
	if w.visits++; w.visits > w.limit {
		w.cut()
		return nil
	}
	if e.Dir {
		w.offerPrefix(rollup(key, w.q.prefix, w.q.delimiter))
	} else {
		w.offerObject(key, e)
	}
	w.processed = key
	return nil
}

// beforeMarker reports whether an entry's keys all lie at or before the
// marker: a file's key, or every key of a directory's subtree.
func (w *walker) beforeMarker(key string, dir bool) bool {
	if dir {
		return w.q.marker > key && !strings.HasPrefix(w.q.marker, key)
	}
	return key <= w.q.marker
}

// rollsUp reports whether a directory's whole subtree folds into one
// common prefix.
func (w *walker) rollsUp(key string) bool {
	return strings.HasPrefix(key, w.q.prefix) && rollup(key, w.q.prefix, w.q.delimiter) != ""
}

// descend walks into a directory whose key is "dir/"; an empty one is
// offered as its folder marker.
func (w *walker) descend(key string, e fsys.Info) error {
	n, err := w.walkDir(strings.TrimSuffix(key, "/"))
	if err == nil && n == 0 && strings.HasPrefix(key, w.q.prefix) {
		w.offerObject(key, fsys.Info{Name: e.Name, ModTime: e.ModTime, Dir: true})
		w.processed = key
	}
	return err
}

// offerObject adds a key past the marker, or its common prefix.
func (w *walker) offerObject(key string, info fsys.Info) {
	if key <= w.q.marker {
		return
	}
	if cp := rollup(key, w.q.prefix, w.q.delimiter); cp != "" {
		w.offerPrefix(cp)
		return
	}
	if w.full() {
		return
	}
	w.res.objects = append(w.res.objects, listedObject{key: key, info: info})
	w.res.next = key
}

// offerPrefix adds a common prefix past the marker, once.
func (w *walker) offerPrefix(cp string) {
	if cp <= w.q.marker || cp == w.lastPrefix {
		return
	}
	if w.full() {
		return
	}
	w.res.prefixes = append(w.res.prefixes, cp)
	w.lastPrefix = cp
	w.res.next = cp
}

// full reports (and records) that the page has maxKeys entries already
// and another is waiting: the page is truncated.
func (w *walker) full() bool {
	if len(w.res.objects)+len(w.res.prefixes) < w.q.maxKeys {
		return false
	}
	w.res.truncated, w.stop = true, true
	return true
}

// cut ends a page at the visit limit: truncated, continuing after the
// last key fully processed (never before the marker).
func (w *walker) cut() {
	w.res.truncated, w.stop = true, true
	w.res.next = max(w.res.next, w.processed, w.q.marker)
}
