// SPDX-License-Identifier: MIT

package main

import (
	"bytes"
	"crypto/sha256"
	"encoding/csv"
	"encoding/hex"
	"errors"
	"fmt"
	"io"
	"regexp"
	"strings"
)

// Header is the exact, ordered column set of the plan CSV.
var Header = []string{"id", "kind", "parent", "title", "done_when", "depends_on",
	"owner", "size", "status", "started", "finished", "evidence", "notes"}

// Allowed values.
var (
	Kinds = []string{"track", "task", "sub", "gate"}
	// "review": the work is finished and waits for the reviewer's look, who moves
	// it to done (the board's Review column, 2026-12-29).
	Statuses = []string{"todo", "doing", "blocked", "review", "done", "dropped", "later"}
	Sizes    = []string{"S", "M", "L"}
	dateRe   = regexp.MustCompile(`^\d{4}-\d{2}-\d{2}$`)
	idRe     = regexp.MustCompile(`^[A-Za-z0-9][A-Za-z0-9._-]*$`)
)

// Row is one CSV line. Computed fields are filled by Plan.compute.
type Row struct {
	ID       string   `json:"id"`
	Kind     string   `json:"kind"`
	Parent   string   `json:"parent"`
	Title    string   `json:"title"`
	DoneWhen string   `json:"done_when"`
	Deps     []string `json:"depends_on"`
	Owner    string   `json:"owner"`
	Size     string   `json:"size"`
	Status   string   `json:"status"`
	Started  string   `json:"started"`
	Finished string   `json:"finished"`
	Evidence string   `json:"evidence"`
	Notes    string   `json:"notes"`
	Line     int      `json:"line"`

	Ready     bool     `json:"ready"`
	UnmetDeps []string `json:"unmet_deps,omitempty"`
	Track     string   `json:"track"`
}

// Workable reports whether the row is an item that carries its own status.
func (r *Row) Workable() bool { return r.Kind == "sub" || r.Kind == "gate" }

// Counts aggregates statuses of workable rows.
type Counts struct {
	Todo    int `json:"todo"`
	Doing   int `json:"doing"`
	Blocked int `json:"blocked"`
	Review  int `json:"review"`
	Done    int `json:"done"`
	Dropped int `json:"dropped"`
	Later   int `json:"later"`
	Ready   int `json:"ready"`
}

// Active is the number of items that count towards progress.
func (c Counts) Active() int { return c.Todo + c.Doing + c.Blocked + c.Review + c.Done }

// Percent is the share of active items that are done, rounded down.
func (c Counts) Percent() int {
	if c.Active() == 0 {
		return 0
	}
	return c.Done * 100 / c.Active()
}

func (c *Counts) add(r *Row) {
	switch r.Status {
	case "todo":
		c.Todo++
	case "doing":
		c.Doing++
	case "blocked":
		c.Blocked++
	case "review":
		c.Review++
	case "done":
		c.Done++
	case "dropped":
		c.Dropped++
	case "later":
		c.Later++
	}
	if r.Ready {
		c.Ready++
	}
}

// Issue is a validation problem tied to a CSV line.
type Issue struct {
	Line int    `json:"line"`
	ID   string `json:"id,omitempty"`
	Msg  string `json:"msg"`
}

func (i Issue) String() string {
	if i.ID != "" {
		return fmt.Sprintf("line %d: %s: %s", i.Line, i.ID, i.Msg)
	}
	return fmt.Sprintf("line %d: %s", i.Line, i.Msg)
}

// Task groups subtasks.
type Task struct {
	Row    *Row
	Subs   []*Row
	Counts Counts
}

// Track groups tasks and gates.
type Track struct {
	Row    *Row
	Tasks  []*Task
	Gates  []*Row
	Counts Counts
}

// Plan is a parsed and validated CSV.
type Plan struct {
	Rows     []*Row
	ByID     map[string]*Row
	Tracks   []*Track
	Counts   Counts
	Errors   []Issue
	Warnings []Issue
	Version  string
}

func (p *Plan) errf(line int, id, format string, a ...any) {
	p.Errors = append(p.Errors, Issue{Line: line, ID: id, Msg: fmt.Sprintf(format, a...)})
}

func (p *Plan) warnf(line int, id, format string, a ...any) {
	p.Warnings = append(p.Warnings, Issue{Line: line, ID: id, Msg: fmt.Sprintf(format, a...)})
}

func contains(list []string, v string) bool {
	for _, s := range list {
		if s == v {
			return true
		}
	}
	return false
}

// Parse reads, validates and computes a plan. It never fails: problems end up in Errors.
func Parse(data []byte, owners []string) *Plan {
	sum := sha256.Sum256(data)
	p := &Plan{ByID: map[string]*Row{}, Version: hex.EncodeToString(sum[:])[:12]}

	r := csv.NewReader(bytes.NewReader(bytes.TrimPrefix(data, []byte("\xef\xbb\xbf"))))
	r.FieldsPerRecord = -1
	first := true
	for {
		rec, err := r.Read()
		if errors.Is(err, io.EOF) {
			break
		}
		line, _ := r.FieldPos(0)
		if err != nil {
			p.errf(line, "", "csv: %v", err)
			return p
		}
		if first {
			first = false
			if strings.Join(rec, ",") != strings.Join(Header, ",") {
				p.errf(line, "", "header must be exactly: %s", strings.Join(Header, ","))
				return p
			}
			continue
		}
		if len(rec) != len(Header) {
			p.errf(line, "", "expected %d fields, got %d", len(Header), len(rec))
			continue
		}
		if strings.TrimSpace(strings.Join(rec, "")) == "" {
			continue
		}
		for i := range rec {
			rec[i] = strings.TrimSpace(rec[i])
		}
		row := &Row{ID: rec[0], Kind: rec[1], Parent: rec[2], Title: rec[3], DoneWhen: rec[4],
			Deps: strings.Fields(rec[5]), Owner: rec[6], Size: rec[7], Status: rec[8],
			Started: rec[9], Finished: rec[10], Evidence: rec[11], Notes: rec[12], Line: line}
		if row.Deps == nil {
			row.Deps = []string{}
		}
		if !idRe.MatchString(row.ID) {
			p.errf(line, row.ID, "invalid id %q", row.ID)
			continue
		}
		if prev, dup := p.ByID[row.ID]; dup {
			p.errf(line, row.ID, "duplicate id (first on line %d)", prev.Line)
			continue
		}
		p.ByID[row.ID] = row
		p.Rows = append(p.Rows, row)
	}
	if first {
		p.errf(1, "", "empty file")
		return p
	}
	p.validate(owners)
	p.build()
	p.checkCycles()
	p.compute()
	return p
}

func (p *Plan) validate(owners []string) {
	for _, r := range p.Rows {
		if !contains(Kinds, r.Kind) {
			p.errf(r.Line, r.ID, "kind %q must be one of %s", r.Kind, strings.Join(Kinds, ", "))
			continue
		}
		if r.Title == "" {
			p.errf(r.Line, r.ID, "title is empty")
		}
		want := map[string]string{"task": "track", "sub": "task", "gate": "track"}[r.Kind]
		switch {
		case r.Kind == "track" && r.Parent != "":
			p.errf(r.Line, r.ID, "track must not have a parent")
		case want != "":
			par, ok := p.ByID[r.Parent]
			if !ok {
				p.errf(r.Line, r.ID, "parent %q not found", r.Parent)
			} else if par.Kind != want {
				p.errf(r.Line, r.ID, "parent %q is a %s, want a %s", r.Parent, par.Kind, want)
			} else if par.Line > r.Line {
				p.errf(r.Line, r.ID, "parent %q must appear above its children", r.Parent)
			}
		}
		if !r.Workable() {
			if r.Status != "" || r.Owner != "" || r.Size != "" || len(r.Deps) > 0 {
				p.errf(r.Line, r.ID, "%s rows carry no status, owner, size or depends_on (they are computed)", r.Kind)
			}
			continue
		}
		if !contains(Statuses, r.Status) {
			p.errf(r.Line, r.ID, "status %q must be one of %s", r.Status, strings.Join(Statuses, ", "))
		}
		if !contains(owners, r.Owner) {
			p.errf(r.Line, r.ID, "owner %q must be one of %s", r.Owner, strings.Join(owners, ", "))
		}
		if r.Kind == "sub" && !contains(Sizes, r.Size) {
			p.errf(r.Line, r.ID, "size %q must be one of %s", r.Size, strings.Join(Sizes, ", "))
		}
		if r.Kind == "gate" && r.Size != "" && !contains(Sizes, r.Size) {
			p.errf(r.Line, r.ID, "size %q must be empty or one of %s", r.Size, strings.Join(Sizes, ", "))
		}
		for _, d := range []struct{ name, v string }{{"started", r.Started}, {"finished", r.Finished}} {
			if d.v != "" && !dateRe.MatchString(d.v) {
				p.errf(r.Line, r.ID, "%s %q must be YYYY-MM-DD", d.name, d.v)
			}
		}
		for _, dep := range r.Deps {
			target, ok := p.ByID[dep]
			switch {
			case dep == r.ID:
				p.errf(r.Line, r.ID, "depends on itself")
			case !ok:
				p.errf(r.Line, r.ID, "depends_on %q not found", dep)
			case !target.Workable():
				p.errf(r.Line, r.ID, "depends_on %q is a %s; depend on its subtasks or a gate", dep, target.Kind)
			}
		}
		switch r.Status {
		case "done":
			if r.Finished == "" {
				p.warnf(r.Line, r.ID, "done without a finished date")
			}
			if r.Evidence == "" {
				p.warnf(r.Line, r.ID, "done without evidence")
			}
		case "doing":
			if r.Started == "" {
				p.warnf(r.Line, r.ID, "doing without a started date")
			}
		case "blocked":
			if r.Notes == "" {
				p.warnf(r.Line, r.ID, "blocked without a note saying why")
			}
		}
		if r.Status == "todo" || r.Status == "doing" || r.Status == "blocked" {
			for _, dep := range r.Deps {
				if t, ok := p.ByID[dep]; ok && t.Status == "later" {
					p.warnf(r.Line, r.ID, "active item depends on %q which is parked as later", dep)
				}
			}
		}
	}
}

func (p *Plan) build() {
	tracks := map[string]*Track{}
	tasks := map[string]*Task{}
	for _, r := range p.Rows {
		switch r.Kind {
		case "track":
			t := &Track{Row: r}
			r.Track = r.ID
			tracks[r.ID] = t
			p.Tracks = append(p.Tracks, t)
		case "task":
			if tr, ok := tracks[r.Parent]; ok {
				tk := &Task{Row: r}
				r.Track = tr.Row.ID
				tasks[r.ID] = tk
				tr.Tasks = append(tr.Tasks, tk)
			}
		case "gate":
			if tr, ok := tracks[r.Parent]; ok {
				r.Track = tr.Row.ID
				tr.Gates = append(tr.Gates, r)
			}
		case "sub":
			if tk, ok := tasks[r.Parent]; ok {
				r.Track = tk.Row.Track
				tk.Subs = append(tk.Subs, r)
			}
		}
	}
}

func (p *Plan) checkCycles() {
	const (
		white = iota
		grey
		black
	)
	color := map[string]int{}
	var stack []string
	var visit func(id string) bool
	visit = func(id string) bool {
		color[id] = grey
		stack = append(stack, id)
		for _, d := range p.ByID[id].Deps {
			if t, ok := p.ByID[d]; !ok || !t.Workable() {
				continue // reported by validate
			}
			switch color[d] {
			case grey:
				i := len(stack) - 1
				for i > 0 && stack[i] != d {
					i--
				}
				cycle := append(append([]string{}, stack[i:]...), d)
				p.errf(p.ByID[id].Line, id, "dependency cycle: %s", strings.Join(cycle, " -> "))
				return true
			case white:
				if visit(d) {
					return true
				}
			}
		}
		stack = stack[:len(stack)-1]
		color[id] = black
		return false
	}
	for _, r := range p.Rows {
		if r.Workable() && color[r.ID] == white {
			if visit(r.ID) {
				return
			}
		}
	}
}

func (p *Plan) compute() {
	for _, r := range p.Rows {
		if !r.Workable() || r.Status != "todo" {
			continue
		}
		var unmet []string
		for _, d := range r.Deps {
			t, ok := p.ByID[d]
			if !ok || (t.Status != "done" && t.Status != "dropped") {
				unmet = append(unmet, d)
			}
		}
		r.UnmetDeps = unmet
		r.Ready = len(unmet) == 0
	}
	for _, tr := range p.Tracks {
		for _, tk := range tr.Tasks {
			for _, s := range tk.Subs {
				tk.Counts.add(s)
				tr.Counts.add(s)
				p.Counts.add(s)
			}
		}
	}
}

// Filter returns workable rows matching fn, in file order.
func (p *Plan) Filter(fn func(*Row) bool) []*Row {
	var out []*Row
	for _, r := range p.Rows {
		if r.Workable() && fn(r) {
			out = append(out, r)
		}
	}
	return out
}

// DepsDone counts how many of a row's dependencies are done or dropped.
func (p *Plan) DepsDone(r *Row) int {
	n := 0
	for _, d := range r.Deps {
		if t, ok := p.ByID[d]; ok && (t.Status == "done" || t.Status == "dropped") {
			n++
		}
	}
	return n
}
