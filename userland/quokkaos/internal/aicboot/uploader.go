package aicboot

import (
	"fmt"
	"time"
)

const answerWithin = 2 * time.Second

type uploader struct {
	link  Link
	files FileReader
	sleep Sleeper
}

// NewUploader makes an Uploader over a link to the chip.
func NewUploader(link Link, files FileReader, sleep Sleeper) Uploader {
	return &uploader{link: link, files: files, sleep: sleep}
}

// ask sends one request and waits for its confirmation: the message whose
// id is the request's plus one. Anything else that comes first is passed over.
func (u *uploader) ask(id uint16, request []byte) (Reply, error) {
	if err := u.link.Send(request); err != nil {
		return Reply{}, err
	}
	for deadline := time.Now().Add(answerWithin); time.Now().Before(deadline); {
		transfer, err := u.link.Receive(time.Until(deadline))
		if err != nil {
			break
		}
		for _, r := range Replies(transfer) {
			if r.ID == id+1 {
				return r, nil
			}
		}
	}
	return Reply{}, fmt.Errorf("%w (message %04x)", ErrNoAnswer, id)
}

func (u *uploader) read(addr uint32) (uint32, error) {
	r, err := u.ask(MsgRead, ReadRequest(addr))
	if err != nil {
		return 0, err
	}
	if len(r.Params) < 8 {
		return 0, fmt.Errorf("%w (a read's answer of %d bytes)", ErrNoAnswer, len(r.Params))
	}
	return le.Uint32(r.Params[4:]), nil
}

func (u *uploader) Identify() (Silicon, error) {
	revision, err := u.read(AddrRevision)
	if err != nil {
		return Silicon{}, err
	}
	sub, err := u.read(AddrSubRevision)
	if err != nil {
		return Silicon{}, err
	}
	return SiliconFrom(revision, sub), nil
}

func (u *uploader) do(steps []Step) error {
	ids := map[StepKind]uint16{StepWrite: MsgWrite, StepBlock: MsgBlockWrite, StepMasked: MsgMaskedWrite}
	for _, s := range steps {
		if s.Kind == StepPause {
			u.sleep.Sleep(time.Duration(s.Millis) * time.Millisecond)
			continue
		}
		request, err := StepRequest(s)
		if err != nil {
			return err
		}
		if _, err := u.ask(ids[s.Kind], request); err != nil {
			return fmt.Errorf("at %08x: %w", s.Addr, err)
		}
	}
	return nil
}

// load reads the chip's files and gives them as steps, in the order they go.
func (u *uploader) fileSteps(s Silicon) ([]Step, error) {
	names := NamesFor(s)
	var steps []Step
	for _, f := range []struct {
		name string
		addr uint32
	}{{names.Firmware, AddrFirmware}, {names.Functions, AddrFunctions}, {names.Patch, AddrPatch}} {
		image, err := u.files.ReadFirmware(f.name)
		if err != nil {
			return nil, err
		}
		part, err := ImageSteps(f.addr, image)
		if err != nil {
			return nil, fmt.Errorf("%s: %w", f.name, err)
		}
		steps = append(steps, part...)
	}
	table, err := u.files.ReadFirmware(names.PatchTable)
	if err != nil {
		return nil, err
	}
	entries, err := ParsePatchTable(table)
	if err != nil {
		return nil, fmt.Errorf("%s: %w", names.PatchTable, err)
	}
	return append(steps, PatchSteps(entries)...), nil
}

func (u *uploader) systemSteps(s Silicon) ([]Step, error) {
	var fix []byte
	if NeedsRomFix(s) {
		var err error
		if fix, err = u.files.ReadFirmware(RomFixName); err != nil {
			return nil, fmt.Errorf("%w: %w", ErrNoRomFix, err)
		}
	}
	return SystemSteps(s, fix)
}

func (u *uploader) Upload(s Silicon) error {
	system, err := u.systemSteps(s)
	if err != nil {
		return err
	}
	files, err := u.fileSteps(s)
	if err != nil {
		return err
	}
	if err := u.do(append(system, files...)); err != nil {
		return err
	}
	base, err := u.read(ConfigBaseAddr)
	if err != nil {
		return err
	}
	if err := u.do(ConfigSteps(base)); err != nil {
		return err
	}
	return u.link.Send(StartRequest(AddrFirmware, StartAuto))
}
