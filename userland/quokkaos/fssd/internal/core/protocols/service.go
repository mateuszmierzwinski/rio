package protocols

import (
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// service is Service over the configuration.
type service struct {
	repo     config.Repository
	applier  Applier
	reserved []int // ports no protocol may take (the panel's)
}

// New is the settings service; reserved are ports already taken (the panel).
func New(repo config.Repository, applier Applier, reserved []int) Service {
	return &service{repo: repo, applier: applier, reserved: append([]int(nil), reserved...)}
}

func (s *service) Settings() map[shares.Protocol]config.ProtocolConfig {
	return s.repo.Snapshot().Protocols
}

func (s *service) Set(p shares.Protocol, c config.ProtocolConfig) error {
	if !supervised(p) {
		return ErrUnknownProtocol
	}
	var applied map[shares.Protocol]config.ProtocolConfig
	err := s.repo.Update(func(doc *config.Document) error {
		clean, err := s.validate(doc.Protocols, p, c)
		if err != nil {
			return err
		}
		doc.Protocols[p] = clean
		applied = config.Clone(*doc).Protocols
		return nil
	})
	if err != nil {
		return err
	}
	s.applier.Apply(applied)
	return nil
}

// validate checks c for p against the other protocols' settings and keeps
// only the fields p uses.
func (s *service) validate(all map[shares.Protocol]config.ProtocolConfig, p shares.Protocol, c config.ProtocolConfig) (config.ProtocolConfig, error) {
	if !ValidPort(c.Port) {
		return config.ProtocolConfig{}, ErrInvalidPort
	}
	used := PortsInUse(all, p, s.reserved)
	if used[c.Port] {
		return config.ProtocolConfig{}, ErrPortTaken
	}
	out := config.ProtocolConfig{Enabled: c.Enabled, Port: c.Port}
	switch p {
	case shares.FTP:
		return validateFTP(out, c, used)
	case shares.S3:
		if !ValidRegion(c.Region) {
			return config.ProtocolConfig{}, ErrInvalidRegion
		}
		out.Region = c.Region
	}
	return out, nil
}

// validateFTP checks FTP's passive range and public host.
func validateFTP(out, c config.ProtocolConfig, used map[int]bool) (config.ProtocolConfig, error) {
	if !ValidPassive(c.PassiveMin, c.PassiveMax) || !RangeFree(c.PassiveMin, c.PassiveMax, used) ||
		(c.Port >= c.PassiveMin && c.Port <= c.PassiveMax) {
		return config.ProtocolConfig{}, ErrInvalidPassive
	}
	if !ValidHost(c.PublicHost) {
		return config.ProtocolConfig{}, ErrInvalidHost
	}
	out.PassiveMin, out.PassiveMax, out.PublicHost = c.PassiveMin, c.PassiveMax, c.PublicHost
	return out, nil
}

func (s *service) ApplyCurrent() {
	s.applier.Apply(s.Settings())
}
