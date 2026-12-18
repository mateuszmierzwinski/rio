// Package lines is QuokkaOS's line-oriented text commands, GNU coreutils'
// options and output: cat, tac, head, tail, wc, nl, tee, rev, fold,
// expand, unexpand, yes and seq.
//
// Every command streams where GNU streams: cat, head, tail, wc, fold,
// expand, unexpand, tee, yes and seq hold no more than a buffer, a line or
// the N lines (bytes) they were asked to keep, whatever the input's size.
// tac reads each input whole, as GNU's does.
package lines

import "mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"

// Tools is every command of the package, by the name it is run as.
func Tools() map[string]coreutils.Tool {
	return map[string]coreutils.Tool{
		"cat":      catTool{},
		"tac":      tacTool{},
		"head":     headTool{},
		"tail":     tailTool{},
		"wc":       wcTool{},
		"nl":       nlTool{},
		"tee":      teeTool{},
		"rev":      revTool{},
		"fold":     foldTool{},
		"expand":   expandTool{},
		"unexpand": unexpandTool{},
		"yes":      yesTool{},
		"seq":      seqTool{},
	}
}
