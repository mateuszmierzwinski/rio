// SPDX-License-Identifier: MIT

package hubhttp

import (
	"context"
	"encoding/json"
	"io"

	"mattmierzwinski.com/rio/tools/relhub/internal/client"
	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

// hub is the reading side: the index and downloads.
type hub struct {
	endpoint *endpoint
}

// NewHub is the hub at base as rio-get reads it.
func NewHub(base string, options Options) (client.Hub, error) {
	endpoint, err := newEndpoint(base, options)
	if err != nil {
		return nil, err
	}
	return &hub{endpoint: endpoint}, nil
}

// Index implements client.Hub. One byte more than the limit is read, so an
// index that is too large is known to be without reading the rest.
func (h *hub) Index(ctx context.Context) (proto.Index, error) {
	response, err := h.endpoint.get(ctx, proto.PathIndex)
	if err != nil {
		return proto.Index{}, err
	}
	defer func() { _ = response.Body.Close() }()
	text, err := io.ReadAll(io.LimitReader(response.Body, h.endpoint.maxIndex+1))
	if err != nil {
		return proto.Index{}, err
	}
	if int64(len(text)) > h.endpoint.maxIndex {
		return proto.Index{}, ErrIndexTooLarge
	}
	var index proto.Index
	if err := json.Unmarshal(text, &index); err != nil {
		return proto.Index{}, ErrIndexFormat
	}
	return index, nil
}

// Download implements client.Hub. A hub that announces more than the signed
// size is refused before its body is read; one that sends more without
// announcing it is cut off one byte past the signed size, which is enough
// for the core to see the mismatch.
func (h *hub) Download(ctx context.Context, wanted manifest.Manifest, w io.Writer) (int64, error) {
	if err := manifest.Validate(wanted); err != nil {
		return 0, err
	}
	response, err := h.endpoint.get(ctx, proto.DownloadPath(wanted))
	if err != nil {
		return 0, err
	}
	defer func() { _ = response.Body.Close() }()
	if response.ContentLength > wanted.Size {
		return 0, manifest.ErrSizeMismatch
	}
	return io.Copy(w, io.LimitReader(response.Body, wanted.Size+1))
}
