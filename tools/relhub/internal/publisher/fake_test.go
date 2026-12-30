// SPDX-License-Identifier: MIT

package publisher

import (
	"bytes"
	"context"
	"errors"
	"io"

	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

// fakeDisk is the secrets, the key writer and the artifacts in memory.
type fakeDisk struct {
	files   map[string][]byte
	handed  [][]byte
	written KeyPair
}

func (d *fakeDisk) Read(path string) ([]byte, error) {
	content, ok := d.files[path]
	if !ok {
		return nil, errors.New("no such secret")
	}
	copied := bytes.Clone(content)
	d.handed = append(d.handed, copied)
	return copied, nil
}

func (d *fakeDisk) Write(dir, id string, private, public []byte) (KeyPair, error) {
	d.files[dir+"/key"], d.files[dir+"/pub"] = bytes.Clone(private), bytes.Clone(public)
	d.written = KeyPair{ID: id, PrivatePath: dir + "/key", PublicPath: dir + "/pub"}
	return d.written, nil
}

type closingReader struct{ *bytes.Reader }

func (closingReader) Close() error { return nil }

func (d *fakeDisk) Open(path string) (io.ReadSeekCloser, error) {
	content, ok := d.files[path]
	if !ok {
		return nil, errors.New("no such artifact")
	}
	return closingReader{bytes.NewReader(content)}, nil
}

// fakeUploader remembers the one upload.
type fakeUploader struct {
	token   string
	release proto.Release
	body    []byte
	err     error
}

func (u *fakeUploader) Publish(_ context.Context, token []byte, release proto.Release, artifact io.Reader) error {
	u.token, u.release = string(token), release
	u.body, _ = io.ReadAll(artifact)
	return u.err
}
