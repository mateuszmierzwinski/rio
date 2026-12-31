package aicboot

import (
	"bytes"
	"errors"
	"testing"
)

func TestRequestLayout(t *testing.T) {
	got := ReadRequest(0x40500000)
	want := []byte{16, 0, 0x11, 0, 0, 0, 0, 0, 0x00, 0x04, 1, 0, 100, 0, 4, 0, 0x00, 0x00, 0x50, 0x40}
	if !bytes.Equal(got, want) {
		t.Fatalf("read request\n got % x\nwant % x", got, want)
	}
	if w := WriteRequest(1, 2); len(w) != 24 || w[0] != 20 || w[8] != 0x02 || w[9] != 0x04 {
		t.Fatalf("write request % x", w)
	}
	if m := MaskedWriteRequest(1, 2, 3); len(m) != 28 || m[8] != 0x11 || m[24] != 3 {
		t.Fatalf("masked write % x", m)
	}
	if s := StartRequest(AddrFirmware, StartAuto); s[8] != 0x0D || s[18] != 0x11 || s[20] != 1 {
		t.Fatalf("start % x", s)
	}
}

func TestBlockWriteIsAlwaysAWholeBlock(t *testing.T) {
	b, err := BlockWriteRequest(0x00110000, []byte{9, 8, 7})
	if err != nil || len(b) != 1048 || b[0] != 0x14 || b[1] != 0x04 {
		t.Fatalf("block: %v, %d bytes, head % x", err, len(b), b[:4])
	}
	if le.Uint32(b[16:]) != 0x00110000 || le.Uint32(b[20:]) != 3 || b[24] != 9 || b[27] != 0 {
		t.Fatalf("block params % x", b[16:28])
	}
	if _, err := BlockWriteRequest(0, make([]byte, BlockBytes+1)); !errors.Is(err, ErrBlockTooLong) {
		t.Fatalf("an over-long block: %v", err)
	}
}

// unit is a transfer's unit as the chip sends one: the answer to a request.
func unit(id uint16, params []byte) []byte {
	out := make([]byte, headBytes+len(params))
	le.PutUint16(out[0:], uint16(len(out)-4))
	out[2] = frameType
	le.PutUint16(out[4:], id)
	le.PutUint16(out[10:], uint16(len(params)))
	copy(out[headBytes:], params)
	for len(out)%4 != 0 {
		out = append(out, 0)
	}
	return out
}

func TestRepliesInOneTransfer(t *testing.T) {
	transfer := append(unit(0x0401, words(5, 0x00070000)), unit(0x0403, []byte{1, 2, 3})...)
	transfer = append(transfer, 0, 0, 0, 0, 0xff, 0xff)
	got := Replies(transfer)
	if len(got) != 2 || got[0].ID != 0x0401 || le.Uint32(got[0].Params[4:]) != 0x00070000 || got[1].ID != 0x0403 || len(got[1].Params) != 3 {
		t.Fatalf("replies %+v", got)
	}
}

func TestRepliesRefuseWhatDoesNotFit(t *testing.T) {
	data := unit(0x0401, words(1, 2))
	data[2] = 0x00 // a data frame, not an answer
	if got := Replies(data); len(got) != 0 {
		t.Fatalf("a data unit taken as a reply: %+v", got)
	}
	long := unit(0x0401, words(1, 2))
	le.PutUint16(long[0:], 400) // says more than the transfer holds
	if got := Replies(long); len(got) != 0 {
		t.Fatalf("an over-long unit: %+v", got)
	}
	lying := unit(0x0401, words(1, 2))
	le.PutUint16(lying[10:], 200) // parameters past the unit
	if got := Replies(lying); len(got) != 0 {
		t.Fatalf("parameters past the unit: %+v", got)
	}
	if got := Replies([]byte{1, 2, 3}); got != nil {
		t.Fatalf("a scrap: %+v", got)
	}
}

func TestSiliconAndFileNames(t *testing.T) {
	s := SiliconFrom(0x00070000, 0x00000200)
	if s.Revision != RevisionU03 || s.SubRevision != 0x20 {
		t.Fatalf("silicon %+v", s)
	}
	if n := NamesFor(s); n.Patch != "fw_patch_u03.bin" || n.Firmware != "fmacfw.bin" {
		t.Fatalf("names %+v", n)
	}
	if n := NamesFor(Silicon{Revision: RevisionU02}); n.PatchTable != "fw_patch_table.bin" || n.Functions != "fw_adid.bin" {
		t.Fatalf("names %+v", n)
	}
}

func TestSystemSteps(t *testing.T) {
	u02, err := SystemSteps(Silicon{Revision: RevisionU02}, nil)
	if err != nil || len(u02) != 10 || u02[0].Addr != 0x40040000 || u02[9].Addr != 0x50017008 || u02[9].Value != 0 {
		t.Fatalf("U02: %v %+v", err, u02)
	}
	u03, err := SystemSteps(Silicon{Revision: RevisionU03, SubRevision: 0x10}, nil)
	if err != nil || len(u03) != 6 || u03[0].Addr != 0x40500014 {
		t.Fatalf("U03: %v %+v", err, u03)
	}
}

func TestAChipThatNeedsItsRomMended(t *testing.T) {
	chip := Silicon{Revision: RevisionU03, SubRevision: 0x20}
	steps, err := SystemSteps(chip, words(0x11, 0x22))
	if err != nil || len(steps) != 4+2+3+6 {
		t.Fatalf("%d steps, %v", len(steps), err)
	}
	if steps[4].Addr != 0x0019B800 || steps[4].Value != 0x11 || steps[5].Addr != 0x0019B804 || steps[6].Addr != 0x40040084 || steps[6].Value != 0x0019B800 {
		t.Fatalf("the mending: %+v", steps[4:7])
	}
	for name, fix := range map[string][]byte{"none": nil, "not whole words": {1, 2, 3}, "too long": make([]byte, BlockBytes+4)} {
		if _, err := SystemSteps(chip, fix); !errors.Is(err, ErrNoRomFix) {
			t.Errorf("%s: %v", name, err)
		}
	}
	if NeedsRomFix(Silicon{Revision: RevisionU03, SubRevision: 0x10}) || NeedsRomFix(Silicon{Revision: RevisionU02, SubRevision: 0x20}) {
		t.Error("a chip that needs no mending said to need it")
	}
}

func TestImageStepsCutAFileIntoBlocks(t *testing.T) {
	steps, err := ImageSteps(0x1000, make([]byte, 2*BlockBytes+5))
	if err != nil || len(steps) != 3 || steps[1].Addr != 0x1400 || len(steps[2].Data) != 5 || steps[2].Addr != 0x1800 {
		t.Fatalf("steps: %v %+v", err, steps)
	}
	whole, _ := ImageSteps(0, make([]byte, BlockBytes))
	if len(whole) != 1 || len(whole[0].Data) != BlockBytes {
		t.Fatalf("a file of one block: %d steps", len(whole))
	}
	if _, err := ImageSteps(0, nil); !errors.Is(err, ErrEmptyFile) {
		t.Fatalf("an empty file: %v", err)
	}
}

// entry is a patch table entry as the file has it.
func entry(name string, kind uint32, pairs ...Pair) []byte {
	out := make([]byte, entryHead)
	copy(out, name)
	le.PutUint32(out[16:], kind)
	le.PutUint32(out[20:], uint32(len(pairs)))
	for _, p := range pairs {
		out = append(out, words(p.Addr, p.Value)...)
	}
	return out
}

func table(entries ...[]byte) []byte {
	out := make([]byte, tagBytes)
	copy(out, tableTag)
	for _, e := range entries {
		out = append(out, e...)
	}
	return out
}

func TestPatchTable(t *testing.T) {
	file := table(entry("TRAP", 1, Pair{0x10, 1}, Pair{0x14, 2}), entry("MODE", EntryMode, Pair{0x20, 77}, Pair{0x24, 78}),
		entry("POWER", EntryPowerOn, Pair{0x30, 3}), entry("VER", EntryVersion, Pair{0x41424344, 0x45464748}), entry("ODD", 1000))
	entries, err := ParsePatchTable(file)
	if err != nil || len(entries) != 5 || entries[0].Name != "TRAP" || len(entries[0].Pairs) != 2 || entries[4].Pairs != nil {
		t.Fatalf("entries: %v %+v", err, entries)
	}
	steps := PatchSteps(entries)
	want := []Step{{Kind: StepWrite, Addr: 0x10, Value: 1}, {Kind: StepWrite, Addr: 0x14, Value: 2},
		{Kind: StepWrite, Addr: 0x20, Value: 1}, {Kind: StepWrite, Addr: 0x24, Value: 0xFFFFFFFF},
		{Kind: StepWrite, Addr: 0x30, Value: 3}, {Kind: StepPause, Millis: 100}}
	if len(steps) != len(want) {
		t.Fatalf("%d steps, want %d: %+v", len(steps), len(want), steps)
	}
	for i := range want {
		if steps[i].Kind != want[i].Kind || steps[i].Addr != want[i].Addr || steps[i].Value != want[i].Value || steps[i].Millis != want[i].Millis {
			t.Errorf("step %d: %+v, want %+v", i, steps[i], want[i])
		}
	}
}

func TestPatchTableRefusesABrokenFile(t *testing.T) {
	for name, file := range map[string][]byte{
		"no tag":        make([]byte, 64),
		"short":         []byte("AICBT"),
		"cut head":      append(table(), make([]byte, 10)...),
		"count too big": table(entry("X", 1)[:20], words(1000)),
	} {
		if _, err := ParsePatchTable(file); !errors.Is(err, ErrNotAPatchTable) {
			t.Errorf("%s: %v", name, err)
		}
	}
	if e, err := ParsePatchTable(table()); err != nil || len(e) != 0 {
		t.Errorf("a table with no entries: %v %v", e, err)
	}
}

func TestConfigSteps(t *testing.T) {
	steps := ConfigSteps(0x00171974)
	if len(steps) != 2+2*27+1 {
		t.Fatalf("%d steps", len(steps))
	}
	if steps[0].Addr != 0x001E5318 || steps[0].Value != 0x001E6000 || steps[1].Value != 54 {
		t.Fatalf("where and how many: %+v %+v", steps[0], steps[1])
	}
	if steps[2].Addr != 0x001E6000 || steps[2].Value != 0x00171974+0x44 || steps[3].Addr != 0x001E6004 || steps[3].Value != 2 {
		t.Fatalf("the first setting: %+v %+v", steps[2], steps[3])
	}
	last := steps[len(steps)-1]
	if last.Kind != StepMasked || last.Addr != 0x40344058 || last.Mask != 0x00800000 || last.Value != 0 {
		t.Fatalf("the radio's bit: %+v", last)
	}
}

func TestStepRequest(t *testing.T) {
	if r, err := StepRequest(Step{Kind: StepPause}); r != nil || err != nil {
		t.Fatalf("a pause: % x %v", r, err)
	}
	if r, _ := StepRequest(Step{Kind: StepBlock, Addr: 4, Data: []byte{1}}); len(r) != 1048 {
		t.Fatalf("a block: %d bytes", len(r))
	}
	if r, _ := StepRequest(Step{Kind: StepMasked, Addr: 4, Mask: 8}); len(r) != 28 {
		t.Fatalf("a masked write: %d bytes", len(r))
	}
}

func TestRomFixRequests(t *testing.T) {
	r, err := RomFixRequests(words(7))
	if err != nil || len(r) != 4+1+3 || le.Uint32(r[4][16:]) != 0x0019B800 || le.Uint32(r[4][20:]) != 7 {
		t.Fatalf("%d requests, %v", len(r), err)
	}
	if _, err := RomFixRequests(nil); !errors.Is(err, ErrNoRomFix) {
		t.Fatalf("no file: %v", err)
	}
}

func BenchmarkRomFixRequests(b *testing.B) {
	fix := words(1, 2, 3, 4)
	for b.Loop() {
		_, _ = RomFixRequests(fix)
	}
}

func BenchmarkRequest(b *testing.B) {
	p := words(1, 2)
	for b.Loop() {
		Request(MsgWrite, p)
	}
}

func BenchmarkBlockWriteRequest(b *testing.B) {
	data := make([]byte, BlockBytes)
	for b.Loop() {
		_, _ = BlockWriteRequest(0x00110000, data)
	}
}

func BenchmarkReplies(b *testing.B) {
	transfer := append(unit(0x0401, words(5, 7)), unit(0x0403, words(1, 2))...)
	for b.Loop() {
		Replies(transfer)
	}
}

func BenchmarkParsePatchTable(b *testing.B) {
	file := table(entry("TRAP", 1, Pair{0x10, 1}, Pair{0x14, 2}), entry("MODE", EntryMode, Pair{0x20, 77}))
	for b.Loop() {
		_, _ = ParsePatchTable(file)
	}
}

func BenchmarkPatchSteps(b *testing.B) {
	entries, _ := ParsePatchTable(table(entry("TRAP", 1, Pair{0x10, 1}, Pair{0x14, 2}), entry("POWER", EntryPowerOn, Pair{0x30, 3})))
	for b.Loop() {
		PatchSteps(entries)
	}
}

func BenchmarkConfigSteps(b *testing.B) {
	for b.Loop() {
		ConfigSteps(0x00171974)
	}
}

func BenchmarkImageSteps(b *testing.B) {
	image := make([]byte, 64*BlockBytes)
	for b.Loop() {
		_, _ = ImageSteps(AddrFirmware, image)
	}
}

func BenchmarkSystemSteps(b *testing.B) {
	for b.Loop() {
		_, _ = SystemSteps(Silicon{Revision: RevisionU02}, nil)
	}
}

func BenchmarkSiliconFrom(b *testing.B) {
	for b.Loop() {
		SiliconFrom(0x00070000, 0x200)
	}
}

func BenchmarkNamesFor(b *testing.B) {
	for b.Loop() {
		NamesFor(Silicon{Revision: RevisionU03})
	}
}

func BenchmarkStepRequest(b *testing.B) {
	for b.Loop() {
		_, _ = StepRequest(Step{Kind: StepWrite, Addr: 1, Value: 2})
	}
}
