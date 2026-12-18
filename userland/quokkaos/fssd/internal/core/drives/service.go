package drives

import (
	"sort"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"
)

// service is Service over the system's volumes and the configuration.
type service struct {
	vols Volumes
	repo config.Repository
	root string // the directory drives are mounted under ("/volumes")
}

// New is the drives service; root is where drives are mounted.
func New(vols Volumes, repo config.Repository, root string) Service {
	return &service{vols: vols, repo: repo, root: strings.TrimRight(root, "/")}
}

func (s *service) List() ([]Drive, error) {
	vols, err := s.vols.List()
	if err != nil {
		return nil, ErrList
	}
	doc := s.repo.Snapshot()
	out := make([]Drive, 0, len(vols))
	for _, v := range vols {
		if !v.Boot {
			out = append(out, driveOf(v, &doc))
		}
	}
	sort.Slice(out, func(i, j int) bool { return out[i].Name < out[j].Name })
	return out, nil
}

// driveOf joins a volume with its remembered preference.
func driveOf(v Volume, doc *config.Document) Drive {
	d := Drive{
		ID: DriveID(v), Name: v.Name, FSType: v.FSType, Label: v.Label, Bytes: v.Bytes,
		MountPoint: v.MountPoint, Mounted: v.MountPoint != "", ReadOnly: v.ReadOnly, Root: v.Root,
	}
	if i := config.FindDrivePref(doc, d.ID); i >= 0 {
		d.Automount, d.AutoReadOnly = doc.Drives[i].Automount, doc.Drives[i].ReadOnly
	}
	return d
}

func (s *service) Get(id string) (Drive, error) {
	_, d, err := s.find(id)
	return d, err
}

// find is the volume and drive with id; boot volumes do not exist here.
func (s *service) find(id string) (Volume, Drive, error) {
	vols, err := s.vols.List()
	if err != nil {
		return Volume{}, Drive{}, ErrList
	}
	doc := s.repo.Snapshot()
	for _, v := range vols {
		if !v.Boot && DriveID(v) == id {
			return v, driveOf(v, &doc), nil
		}
	}
	return Volume{}, Drive{}, ErrNotFound
}

func (s *service) Mount(id string, readOnly bool) error {
	v, d, err := s.find(id)
	if err != nil {
		return err
	}
	if d.Mounted {
		return ErrMounted
	}
	if !Mountable(v.FSType) {
		return ErrUnsupported
	}
	target, err := s.target(v)
	if err != nil {
		return err
	}
	return s.vols.Mount(v, target, readOnly)
}

// target is a free directory under root for v, named after its label.
func (s *service) target(v Volume) (string, error) {
	vols, err := s.vols.List()
	if err != nil {
		return "", ErrList
	}
	taken := map[string]bool{}
	prefix := s.root + "/"
	for _, o := range vols {
		if strings.HasPrefix(o.MountPoint, prefix) {
			taken[strings.TrimPrefix(o.MountPoint, prefix)] = true
		}
	}
	return prefix + UniqueDir(DirName(v.Label, v.Name), taken), nil
}

func (s *service) Unmount(id string) error {
	_, d, err := s.find(id)
	if err != nil {
		return err
	}
	if d.Root {
		return ErrSystemDrive
	}
	if !d.Mounted {
		return ErrNotMounted
	}
	return s.vols.Unmount(d.MountPoint)
}

func (s *service) SetAutomount(id string, automount, readOnly bool) error {
	if _, _, err := s.find(id); err != nil {
		return err
	}
	return s.repo.Update(func(doc *config.Document) error {
		pref := config.DrivePref{ID: id, Automount: automount, ReadOnly: readOnly}
		if i := config.FindDrivePref(doc, id); i >= 0 {
			doc.Drives[i] = pref
			return nil
		}
		doc.Drives = append(doc.Drives, pref)
		return nil
	})
}

func (s *service) MountAtStart() []error {
	drives, err := s.List()
	if err != nil {
		return []error{err}
	}
	var errs []error
	for _, d := range drives {
		if d.Automount && !d.Mounted {
			if err := s.Mount(d.ID, d.AutoReadOnly); err != nil {
				errs = append(errs, err)
			}
		}
	}
	return errs
}

func (s *service) MountPoint(id string) (string, bool, bool) {
	_, d, err := s.find(id)
	if err != nil || !d.Mounted {
		return "", false, false
	}
	return d.MountPoint, d.ReadOnly, true
}
