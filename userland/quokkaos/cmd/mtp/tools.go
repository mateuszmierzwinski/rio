package main

import (
	"fmt"
	"io"
	"path"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/ptp"
)

// browser does the program's commands on one device.
type browser struct {
	dev     ptp.Device
	files   store
	out     io.Writer
	storage int // which of the device's storages, from 0
}

// storageID gives the chosen storage's id.
func (b *browser) storageID() (uint32, error) {
	all, err := b.dev.Storages()
	if err != nil {
		return 0, err
	}
	if b.storage < 0 || b.storage >= len(all) {
		return 0, errNoStorage
	}
	return all[b.storage].ID, nil
}

// aboutCommand says who the device is and what storages it has.
type aboutCommand struct {
	*browser
	info ptp.DeviceInfo
}

// Run prints the device and its storages.
func (c aboutCommand) Run([]string) error {
	_, _ = fmt.Fprintf(c.out, "%s %s (version %s, serial %s)\n", c.info.Manufacturer, c.info.Model, c.info.Version, c.info.Serial)
	all, err := c.dev.Storages()
	if err != nil {
		return err
	}
	for i, s := range all {
		_, _ = fmt.Fprintf(c.out, "storage %d: %s, %d MiB free of %d\n", i, s.Description, s.Free>>20, s.Capacity>>20)
	}
	return nil
}

// listCommand lists a folder.
type listCommand struct{ *browser }

// Run prints the folder's entries: a folder with a slash, a file with its size.
func (c listCommand) Run(args []string) error {
	where := ""
	if len(args) > 0 {
		where = args[0]
	}
	id, err := c.storageID()
	if err != nil {
		return err
	}
	at, err := ptp.Find(c.dev, id, where)
	if err != nil {
		return err
	}
	if !at.IsFolder() {
		_, _ = fmt.Fprintf(c.out, "%10d  %s  %s\n", at.Size, at.Modified, at.Name)
		return nil
	}
	children, err := c.dev.Children(id, at.Handle)
	if err != nil {
		return err
	}
	for _, o := range children {
		if o.IsFolder() {
			_, _ = fmt.Fprintf(c.out, "%10s  %s  %s/\n", "", o.Modified, o.Name)
			continue
		}
		_, _ = fmt.Fprintf(c.out, "%10d  %s  %s\n", o.Size, o.Modified, o.Name)
	}
	return nil
}

// fetchTo copies one object into a file; a file that ends in an error is
// not left under its name.
func (b *browser) fetchTo(o ptp.Object, dest string) (int64, error) {
	f, err := b.files.Create(dest)
	if err != nil {
		return 0, err
	}
	n, err := b.dev.Fetch(o.Handle, f)
	if err != nil {
		f.Abandon()
		return n, err
	}
	return n, f.Keep()
}

// getCommand copies one file.
type getCommand struct{ *browser }

// Run copies the file named to the place named, or to its own name here.
func (c getCommand) Run(args []string) error {
	if len(args) < 1 || len(args) > 2 {
		return errUsage
	}
	id, err := c.storageID()
	if err != nil {
		return err
	}
	o, err := ptp.Find(c.dev, id, args[0])
	if err != nil {
		return err
	}
	if o.IsFolder() {
		return errIsFolder
	}
	dest := ptp.SafeName(o.Name)
	if len(args) == 2 {
		dest = args[1]
	}
	n, err := c.fetchTo(o, dest)
	if err != nil {
		return err
	}
	_, _ = fmt.Fprintf(c.out, "%s: %d bytes\n", dest, n)
	return nil
}

// picturesCommand copies everything under the device's DCIM folder.
type picturesCommand struct{ *browser }

// Run copies the pictures into the folder named; a file already there with
// the same size is left.
func (c picturesCommand) Run(args []string) error {
	if len(args) != 1 {
		return errUsage
	}
	id, err := c.storageID()
	if err != nil {
		return err
	}
	top, err := ptp.Find(c.dev, id, picturesFolder)
	if err != nil {
		return err
	}
	var done tally
	if err := c.copyFolder(id, top, args[0], 0, &done); err != nil {
		return err
	}
	_, _ = fmt.Fprintf(c.out, "%d copied (%d MiB), %d already there\n", done.copied, done.bytes>>20, done.skipped)
	return nil
}

// copyFolder copies a folder's files and walks its folders.
func (b *browser) copyFolder(storage uint32, folder ptp.Object, dest string, depth int, done *tally) error {
	if depth > maxDepth {
		return errTooDeep
	}
	children, err := b.dev.Children(storage, folder.Handle)
	if err != nil {
		return err
	}
	if err := b.files.MkdirAll(dest); err != nil {
		return err
	}
	for _, o := range children {
		to := path.Join(dest, ptp.SafeName(o.Name))
		if o.IsFolder() {
			err = b.copyFolder(storage, o, to, depth+1, done)
		} else {
			err = b.copyFile(o, to, done)
		}
		if err != nil {
			return err
		}
	}
	return nil
}

// copyFile copies one file unless one of its size is there already.
func (b *browser) copyFile(o ptp.Object, to string, done *tally) error {
	if have, there := b.files.Size(to); there && o.Size != unknownSize && have == int64(o.Size) {
		done.skipped++
		return nil
	}
	if done.copied >= maxFiles {
		return ptp.ErrTooMany
	}
	n, err := b.fetchTo(o, to)
	if err != nil {
		return fmt.Errorf("%s: %w", o.Name, err)
	}
	done.copied++
	done.bytes += n
	_, _ = fmt.Fprintf(b.out, "%s\n", to)
	return nil
}
