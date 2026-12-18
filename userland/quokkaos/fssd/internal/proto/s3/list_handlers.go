package s3

import (
	"net/http"
	"net/url"
)

// listV2Handler is ListObjectsV2 (GET /bucket?list-type=2). The
// continuation token is the base64 of the last key or prefix a page
// covered; fetch-owner is accepted and ignored.
type listV2Handler struct{ e *env }

func (h *listV2Handler) serve(c *call) error {
	q, enc, err := parseListV2(c.query)
	if err != nil {
		return err
	}
	tree, err := h.e.buckets.open(c.ctx, c.who, c.bucket, false)
	if err != nil {
		return err
	}
	res, err := listObjects(tree, q, h.e.cfg.ListWalkLimit)
	if err != nil {
		return err
	}
	out := ListBucketResultV2{
		listBucketBase:    listBase(c, q, res, h.e.etags, enc),
		KeyCount:          len(res.objects) + len(res.prefixes),
		ContinuationToken: c.query.Get("continuation-token"),
		StartAfter:        encodeListValue(c.query.Get("start-after"), enc),
	}
	if res.truncated {
		out.NextContinuationToken = encodeToken(res.next)
	}
	return writeXML(c, http.StatusOK, out)
}

// listV1Handler is ListObjects (V1, GET /bucket), paged by marker.
type listV1Handler struct{ e *env }

func (h *listV1Handler) serve(c *call) error {
	q, enc, err := parseListCommon(c.query)
	if err != nil {
		return err
	}
	q.marker = c.query.Get("marker")
	tree, err := h.e.buckets.open(c.ctx, c.who, c.bucket, false)
	if err != nil {
		return err
	}
	res, err := listObjects(tree, q, h.e.cfg.ListWalkLimit)
	if err != nil {
		return err
	}
	out := ListBucketResultV1{listBucketBase: listBase(c, q, res, h.e.etags, enc), Marker: encodeListValue(q.marker, enc)}
	if res.truncated {
		out.NextMarker = encodeListValue(res.next, enc)
	}
	return writeXML(c, http.StatusOK, out)
}

// parseListCommon reads what V1 and V2 share: prefix, delimiter,
// max-keys (at most 1000) and encoding-type (only "url").
func parseListCommon(q url.Values) (listQuery, bool, error) {
	maxKeys, err := parseMaxKeys(q.Get("max-keys"), maxListKeys, maxListKeys)
	if err != nil {
		return listQuery{}, false, err
	}
	enc := q.Get("encoding-type")
	if enc != "" && enc != "url" {
		return listQuery{}, false, errInvalidEncoding
	}
	return listQuery{prefix: q.Get("prefix"), delimiter: q.Get("delimiter"), maxKeys: maxKeys}, enc == "url", nil
}

// parseListV2 adds V2's start: the continuation token, else start-after.
func parseListV2(q url.Values) (listQuery, bool, error) {
	lq, enc, err := parseListCommon(q)
	if err != nil {
		return listQuery{}, false, err
	}
	lq.marker = q.Get("start-after")
	if tok := q.Get("continuation-token"); tok != "" {
		if lq.marker, err = decodeToken(tok); err != nil {
			return listQuery{}, false, err
		}
	}
	return lq, enc, nil
}
