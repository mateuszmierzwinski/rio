// SPDX-License-Identifier: MIT

package main

import (
	"fmt"
	"hash/fnv"
	"log"
	"path"
	"strings"

	"mattmierzwinski.com/rio/tools/planview/internal/adapters/shots"
)

// shotView is a screenshot on the dashboard: the picture, the row it is
// commented on (its review page), and when it was taken.
type shotView struct {
	Path  string
	Name  string
	Row   string
	Href  string
	Taken string
	stamp int64 // nanoseconds: a picture replaced within the minute still changes the signature
}

// screenshots is the newest pictures of cfg.shotsDir, each with the row whose
// evidence or notes name it, else cfg.shotsRow. Nothing when the directory
// is not set, not under refs/, or cannot be read (which is logged: the rest of
// the page does not depend on it).
func screenshots(cfg config, p *Plan) []shotView {
	if cfg.shotsDir == "" || cfg.shotsCount <= 0 {
		return nil
	}
	f, err := shots.New(repositoryOf(cfg.csvPath), cfg.shotsDir)
	if err != nil {
		log.Printf("screenshots: %v", err)
		return nil
	}
	found, err := f.Latest(cfg.shotsCount)
	if err != nil {
		log.Printf("screenshots: %v", err)
		return nil
	}
	views := make([]shotView, 0, len(found))
	for _, s := range found {
		row := rowOfShot(p, s.Path, cfg.shotsRow)
		views = append(views, shotView{Path: s.Path, Name: path.Base(s.Path), Row: row,
			Href: reviewHref(row, s.Path), Taken: s.Taken.Local().Format("2006-01-02 15:04"), stamp: s.Taken.UnixNano()})
	}
	return views
}

// rowOfShot is the first row whose evidence or notes name the picture's path;
// fallback when none does.
func rowOfShot(p *Plan, shot, fallback string) string {
	for _, r := range p.Rows {
		if strings.Contains(r.Evidence, shot) || strings.Contains(r.Notes, shot) {
			return r.ID
		}
	}
	return fallback
}

// shotsSignature changes whenever a picture is added or replaced, so an open
// dashboard reloads to show it: a short hash of the paths and times.
func shotsSignature(views []shotView) string {
	h := fnv.New32a()
	for _, v := range views {
		_, _ = fmt.Fprintf(h, "%s\x00%d\x00", v.Path, v.stamp)
	}
	return fmt.Sprintf("%08x", h.Sum32())
}
