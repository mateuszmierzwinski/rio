package sharecfg

import (
	"sort"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// service is Service over the configuration.
type service struct {
	repo   config.Repository
	mounts Mounts
	trees  TreeFactory
}

// New is the share configuration service.
func New(repo config.Repository, mounts Mounts, trees TreeFactory) Service {
	return &service{repo: repo, mounts: mounts, trees: trees}
}

func (s *service) List() []config.Share {
	doc := s.repo.Snapshot()
	out := doc.Shares
	sort.Slice(out, func(i, j int) bool { return out[i].Name < out[j].Name })
	return out
}

func (s *service) Get(name string) (config.Share, error) {
	doc := s.repo.Snapshot()
	i := config.FindShare(&doc, name)
	if i < 0 {
		return config.Share{}, ErrNotFound
	}
	return doc.Shares[i], nil
}

func (s *service) Create(sh config.Share) error {
	clean, err := s.validate(sh)
	if err != nil {
		return err
	}
	return s.repo.Update(func(doc *config.Document) error {
		if err := checkGrants(doc, clean.Grants); err != nil {
			return err
		}
		if config.FindShare(doc, clean.Name) >= 0 {
			return ErrExists
		}
		if overlapsAnother(doc, clean, -1) {
			return ErrOverlap
		}
		doc.Shares = append(doc.Shares, clean)
		return nil
	})
}

func (s *service) Update(name string, sh config.Share) error {
	clean, err := s.validate(sh)
	if err != nil {
		return err
	}
	return s.repo.Update(func(doc *config.Document) error {
		i := config.FindShare(doc, name)
		if i < 0 {
			return ErrNotFound
		}
		if j := config.FindShare(doc, clean.Name); j >= 0 && j != i {
			return ErrExists
		}
		if overlapsAnother(doc, clean, i) {
			return ErrOverlap
		}
		if err := checkGrants(doc, clean.Grants); err != nil {
			return err
		}
		renameBoot(doc, doc.Shares[i].Name, clean)
		doc.Shares[i] = clean
		return nil
	})
}

// renameBoot keeps the boot choice pointing at a renamed share, and drops
// it when the share stops being offered over TFTP.
func renameBoot(doc *config.Document, old string, next config.Share) {
	if !strings.EqualFold(doc.BootShare, old) {
		return
	}
	doc.BootShare = ""
	if config.HasProtocol(next, shares.TFTP) {
		doc.BootShare = next.Name
	}
}

func (s *service) Delete(name string) error {
	return s.repo.Update(func(doc *config.Document) error {
		i := config.FindShare(doc, name)
		if i < 0 {
			return ErrNotFound
		}
		if strings.EqualFold(doc.BootShare, doc.Shares[i].Name) {
			doc.BootShare = ""
		}
		doc.Shares = append(doc.Shares[:i], doc.Shares[i+1:]...)
		return nil
	})
}

// validate checks everything that needs no other record, and answers the
// share as it will be stored (path cleaned, protocols normalised). The
// directory must exist when the drive is mounted now; on an unmounted drive
// it is checked when the share is opened.
func (s *service) validate(sh config.Share) (config.Share, error) {
	if !ValidShareName(sh.Name) {
		return config.Share{}, ErrInvalidName
	}
	if sh.Drive == "" {
		return config.Share{}, ErrNoDrive
	}
	clean, err := fsys.Clean(sh.Path)
	if err != nil {
		return config.Share{}, ErrInvalidPath
	}
	protos, err := NormalizeProtocols(sh.Protocols)
	if err != nil {
		return config.Share{}, err
	}
	if err := s.checkDirectory(sh.Drive, clean); err != nil {
		return config.Share{}, err
	}
	out := config.CloneShare(sh)
	out.Path, out.Protocols = clean, protos
	return out, nil
}

// checkDirectory confirms the share's directory exists, when the drive is mounted.
func (s *service) checkDirectory(driveID, clean string) error {
	mount, _, ok := s.mounts.MountPoint(driveID)
	if !ok {
		return nil
	}
	t, err := s.trees.New(mount, fsys.PermRead)
	if err != nil {
		return ErrNoDirectory
	}
	if info, err := t.Stat(clean); err != nil || !info.Dir {
		return ErrNoDirectory
	}
	return nil
}

// checkGrants confirms every grant names an existing user with a valid access.
func checkGrants(doc *config.Document, grants map[string]config.Access) error {
	for user, a := range grants {
		if !config.ValidAccess(a) {
			return ErrInvalidAccess
		}
		if config.FindUser(doc, user) < 0 {
			return ErrUnknownUser
		}
	}
	return nil
}

func (s *service) BootShare() string {
	return s.repo.Snapshot().BootShare
}

func (s *service) SetBootShare(name string) error {
	return s.repo.Update(func(doc *config.Document) error {
		if name == "" {
			doc.BootShare = ""
			return nil
		}
		i := config.FindShare(doc, name)
		if i < 0 {
			return ErrNotFound
		}
		if !config.HasProtocol(doc.Shares[i], shares.TFTP) {
			return ErrBootNeedsTFTP
		}
		doc.BootShare = doc.Shares[i].Name
		return nil
	})
}

func (s *service) Dirs(driveID, path string) ([]string, error) {
	mount, _, ok := s.mounts.MountPoint(driveID)
	if !ok {
		return nil, ErrDriveNotMounted
	}
	t, err := s.trees.New(mount, fsys.PermRead)
	if err != nil {
		return nil, ErrNoDirectory
	}
	entries, err := t.List(path)
	if err != nil {
		return nil, ErrNoDirectory
	}
	out := []string{}
	for _, e := range entries {
		if e.Dir {
			out = append(out, e.Name)
		}
	}
	return out, nil
}

func (s *service) Roots() []string {
	doc := s.repo.Snapshot()
	seen := map[string]bool{}
	out := []string{}
	for _, sh := range doc.Shares {
		mount, _, ok := s.mounts.MountPoint(sh.Drive)
		if dir := JoinDir(mount, sh.Path); ok && !seen[dir] {
			seen[dir] = true
			out = append(out, dir)
		}
	}
	sort.Strings(out)
	return out
}
