package aicboot

import (
	"errors"
	"testing"
	"time"
)

// chip is a boot ROM for the tests: a memory that answers the messages.
type chip struct {
	words   map[uint32]uint32
	blocks  map[uint32][]byte
	inbox   [][]byte
	started []uint32
	silent  bool
	order   []uint32 // the addresses written, in order
}

func newChip() *chip {
	return &chip{words: map[uint32]uint32{}, blocks: map[uint32][]byte{}}
}

func (c *chip) Send(t []byte) error {
	id, p := le.Uint16(t[8:]), t[headBytes:]
	addr := le.Uint32(p)
	switch id {
	case MsgRead:
		c.inbox = append(c.inbox, unit(id+1, words(addr, c.words[addr])))
	case MsgWrite:
		c.words[addr] = le.Uint32(p[4:])
		c.order = append(c.order, addr)
		c.inbox = append(c.inbox, unit(id+1, words(addr, 0)))
	case MsgMaskedWrite:
		c.words[addr] = c.words[addr]&^le.Uint32(p[4:]) | le.Uint32(p[8:])&le.Uint32(p[4:])
		c.order = append(c.order, addr)
		c.inbox = append(c.inbox, unit(id+1, nil))
	case MsgBlockWrite:
		c.blocks[addr] = append([]byte(nil), p[8:8+le.Uint32(p[4:])]...)
		c.inbox = append(c.inbox, unit(0x0999, nil), unit(id+1, words(0))) // something else first
	case MsgStart:
		c.started = append(c.started, addr, le.Uint32(p[4:]))
	}
	return nil
}

func (c *chip) Receive(time.Duration) ([]byte, error) {
	if c.silent || len(c.inbox) == 0 {
		return nil, errors.New("nothing came")
	}
	t := c.inbox[0]
	c.inbox = c.inbox[1:]
	return t, nil
}

type files map[string][]byte

func (f files) ReadFirmware(name string) ([]byte, error) {
	if b, ok := f[name]; ok {
		return b, nil
	}
	return nil, errors.New("no file " + name)
}

type napper struct{ slept time.Duration }

func (n *napper) Sleep(d time.Duration) { n.slept += d }

func theFiles() files {
	return files{
		"fmacfw.bin":         make([]byte, BlockBytes+10),
		"fw_adid.bin":        {1, 2, 3, 4},
		"fw_patch.bin":       {5, 6},
		"fw_patch_table.bin": table(entry("TRAP", 1, Pair{0x400810a0, 9}), entry("POWER", EntryPowerOn, Pair{0x4050003C, 0x80000})),
	}
}

func TestIdentify(t *testing.T) {
	c := newChip()
	c.words[AddrRevision], c.words[AddrSubRevision] = 0x00030000, 0x00000100
	s, err := NewUploader(c, theFiles(), &napper{}).Identify()
	if err != nil || s.Revision != RevisionU02 || s.SubRevision != 0x10 {
		t.Fatalf("identify: %+v %v", s, err)
	}
}

func TestUploadWritesEverythingInOrderAndStarts(t *testing.T) {
	c, nap := newChip(), &napper{}
	c.words[ConfigBaseAddr] = 0x00171974
	if err := NewUploader(c, theFiles(), nap).Upload(Silicon{Revision: RevisionU02}); err != nil {
		t.Fatal(err)
	}
	if len(c.blocks[AddrFirmware]) != BlockBytes || len(c.blocks[AddrFirmware+BlockBytes]) != 10 {
		t.Fatalf("the firmware's blocks: %d and %d bytes", len(c.blocks[AddrFirmware]), len(c.blocks[AddrFirmware+BlockBytes]))
	}
	if len(c.blocks[AddrFunctions]) != 4 || len(c.blocks[AddrPatch]) != 2 {
		t.Fatalf("the other files: %d and %d bytes", len(c.blocks[AddrFunctions]), len(c.blocks[AddrPatch]))
	}
	if c.words[0x50017008] != 0 || c.words[0x400810a0] != 9 || c.words[0x001E531C] != 54 || c.words[0x001E6000] != 0x00171974+0x44 {
		t.Fatalf("words: %x %x %d %x", c.words[0x50017008], c.words[0x400810a0], c.words[0x001E531C], c.words[0x001E6000])
	}
	if c.order[0] != 0x40040000 || c.order[len(c.order)-1] != 0x40344058 {
		t.Fatalf("first %08x, last %08x", c.order[0], c.order[len(c.order)-1])
	}
	if nap.slept != 100*time.Millisecond {
		t.Fatalf("slept %v", nap.slept)
	}
	if len(c.started) != 2 || c.started[0] != AddrFirmware || c.started[1] != StartAuto {
		t.Fatalf("started %v", c.started)
	}
}

func TestUploadMendsTheRomOfAChipThatNeedsIt(t *testing.T) {
	c, f := newChip(), theFiles()
	f["fw_adid_u03.bin"], f["fw_patch_u03.bin"], f["fw_patch_table_u03.bin"] = f["fw_adid.bin"], f["fw_patch.bin"], f["fw_patch_table.bin"]
	f[RomFixName] = words(0xAAAA, 0xBBBB)
	if err := NewUploader(c, f, &napper{}).Upload(Silicon{Revision: RevisionU03, SubRevision: 0x20}); err != nil {
		t.Fatal(err)
	}
	if c.words[0x0019B804] != 0xBBBB || c.words[0x40040080] != 0xF || len(c.started) != 2 {
		t.Fatalf("mending %x, switch %x, started %v", c.words[0x0019B804], c.words[0x40040080], c.started)
	}
}

func TestUploadStopsWhenTheChipIsSilentOrAFileIsMissing(t *testing.T) {
	c := newChip()
	c.silent = true
	if _, err := NewUploader(c, theFiles(), &napper{}).Identify(); !errors.Is(err, ErrNoAnswer) {
		t.Fatalf("a silent chip: %v", err)
	}
	missing := theFiles()
	delete(missing, "fw_patch.bin")
	c = newChip()
	if err := NewUploader(c, missing, &napper{}).Upload(Silicon{Revision: RevisionU02}); err == nil || len(c.order) != 0 {
		t.Fatalf("a missing file: %v, %d writes made", err, len(c.order))
	}
	broken := theFiles()
	broken["fw_patch_table.bin"] = []byte("not a table")
	if err := NewUploader(newChip(), broken, &napper{}).Upload(Silicon{Revision: RevisionU02}); !errors.Is(err, ErrNotAPatchTable) {
		t.Fatalf("a broken table: %v", err)
	}
	if err := NewUploader(newChip(), theFiles(), &napper{}).Upload(Silicon{Revision: RevisionU03, SubRevision: 0x20}); !errors.Is(err, ErrNoRomFix) {
		t.Fatalf("a chip whose mending file is missing: %v", err)
	}
	if len(c.started) != 0 {
		t.Fatalf("started after a failure: %v", c.started)
	}
}
