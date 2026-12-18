package main

import (
	"fmt"
	"io"
	"os"
	"os/signal"
	"path/filepath"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/rawterm"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/pager"
)

// input is one text to page: a file, or standard input.
type input struct {
	name string
	r    io.Reader
}

// run pages files (standard input when there are none) and answers the
// exit status: 1 when a file could not be opened, though the rest are
// still shown. Output that is not a terminal gets the text unchanged, as
// less and more both do, so `less f | grep x` works.
func run(files []string, asMore bool, o pager.Options) int {
	name := filepath.Base(os.Args[0])
	if len(files) == 0 && rawterm.IsTerminal(os.Stdin) {
		fmt.Fprintf(os.Stderr, "%s: missing filename (\"%s -help\" for help)\n", name, name)
		return 1
	}
	inputs, status := openInputs(name, files)
	if len(inputs) == 0 {
		return 1
	}
	if !rawterm.IsTerminal(os.Stdout) {
		return max(status, copyThrough(inputs))
	}
	return max(status, page(name, inputs, asMore, o))
}

// openInputs opens each file, reporting the ones that cannot be paged; the
// files are closed when the process exits.
func openInputs(name string, files []string) ([]input, int) {
	if len(files) == 0 {
		return []input{{name: "(standard input)", r: os.Stdin}}, 0
	}
	var inputs []input
	status := 0
	for _, path := range files {
		f, err := openFile(path)
		if err != nil {
			report(name, err)
			status = 1
			continue
		}
		inputs = append(inputs, input{name: path, r: f})
	}
	return inputs, status
}

// openFile opens a file to page, refusing a directory by name.
func openFile(path string) (*os.File, error) {
	f, err := os.Open(path) // #nosec G304 -- the file the user asked to read
	if err != nil {
		return nil, err
	}
	if fi, err := f.Stat(); err == nil && fi.IsDir() {
		_ = f.Close()
		return nil, fmt.Errorf("%s is a directory", path)
	}
	return f, nil
}

// copyThrough writes every input to standard output.
func copyThrough(inputs []input) int {
	for _, in := range inputs {
		if _, err := io.Copy(os.Stdout, in.r); err != nil {
			return 1
		}
	}
	return 0
}

// page shows the inputs on the terminal, the keys read from it.
func page(name string, inputs []input, asMore bool, o pager.Options) int {
	keys, err := keyboard()
	if err != nil {
		fmt.Fprintf(os.Stderr, "%s: no terminal to read keys from: %v\n", name, err)
		return 1
	}
	term, err := rawterm.Open(keys, os.Stdout, rawterm.Options{AltScreen: !asMore})
	if err != nil {
		report(name, err)
		return 1
	}
	defer term.Restore()
	if err := session(term, inputs, asMore, o).Run(); err != nil {
		term.Restore()
		report(name, err)
		return 1
	}
	return 0
}

// session is more or less over the inputs.
func session(term rawterm.Terminal, inputs []input, asMore bool, o pager.Options) pager.Session {
	docs := make([]pager.Document, 0, len(inputs))
	for _, in := range inputs {
		docs = append(docs, pager.NewDocument(in.name, in.r))
	}
	if asMore {
		return pager.NewMore(term, docs)
	}
	o.Redraw = windowChanges()
	return pager.NewLess(term, docs, o)
}

// keyboard is where keys come from: standard input when it is the
// terminal, otherwise (standard input is the text, `ls | less`) the
// process's controlling terminal.
func keyboard() (*os.File, error) {
	if rawterm.IsTerminal(os.Stdin) {
		return os.Stdin, nil
	}
	return os.OpenFile("/dev/tty", os.O_RDWR, 0)
}

// windowChanges is signalled on SIGWINCH, so less redraws for the new size
// at once. The forwarding goroutine lives as long as the process, which
// exits when the pager returns; nothing waits for it.
func windowChanges() <-chan struct{} {
	sig := make(chan os.Signal, 1)
	signal.Notify(sig, syscall.SIGWINCH)
	changed := make(chan struct{}, 1) // one pending redraw stands for any number of resizes
	go func() {
		for range sig {
			select {
			case changed <- struct{}{}:
			default:
			}
		}
	}()
	return changed
}

// report prints an error after the program's name, as less does.
func report(name string, err error) {
	fmt.Fprintf(os.Stderr, "%s: %v\n", name, err)
}
