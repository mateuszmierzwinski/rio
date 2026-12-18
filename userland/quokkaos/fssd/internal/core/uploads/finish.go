package uploads

import (
	"context"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
)

// Complete commits the staged file into place once every chunk arrived.
// A commit that fails (the directory was removed meanwhile) keeps the
// upload, so the uploader can fix the cause and complete it again.
func (s *service) Complete(ctx context.Context, who auth.Principal, id string) error {
	rec, err := s.owned(who, id)
	if err != nil {
		return err
	}
	if CountBits(rec.Received) != ChunkCount(rec.Size, rec.ChunkSize) {
		return ErrIncomplete
	}
	t, err := s.writable(ctx, who, rec.Share)
	if err != nil {
		return err
	}
	st, err := t.Stage(id)
	if err != nil {
		return err
	}
	defer func() { _ = st.Close() }()
	if err := st.Truncate(rec.Size); err != nil {
		return err
	}
	if err := st.Commit(rec.Path); err != nil {
		return err
	}
	return s.forget(id)
}

// Abort discards an upload. The record goes even when the share can no
// longer be opened (access revoked, drive unmounted).
func (s *service) Abort(ctx context.Context, who auth.Principal, id string) error {
	rec, err := s.owned(who, id)
	if err != nil {
		return err
	}
	s.discard(ctx, rec)
	return s.forget(id)
}

// discard deletes a record's staged bytes, best effort.
func (s *service) discard(ctx context.Context, rec Record) {
	t, err := s.writable(ctx, auth.Principal{User: rec.User}, rec.Share)
	if err != nil {
		return
	}
	if st, err := t.Stage(rec.ID); err == nil {
		_ = st.Discard()
	}
}

// forget removes a record and journals the removal.
func (s *service) forget(id string) error {
	s.mu.Lock()
	defer s.mu.Unlock()
	delete(s.records, id)
	return s.save()
}

func (s *service) Sweep(ctx context.Context) int {
	expired := s.expired()
	for _, rec := range expired {
		s.discard(ctx, rec)
		_ = s.forget(rec.ID)
	}
	return len(expired)
}

// expired is a copy of every record past the expiry.
func (s *service) expired() []Record {
	now := s.clock.Now()
	s.mu.Lock()
	defer s.mu.Unlock()
	var out []Record
	for _, r := range s.records {
		if !now.Before(r.Created.Add(s.policy.Expiry)) {
			out = append(out, *r)
		}
	}
	return out
}
