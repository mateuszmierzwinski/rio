// SPDX-License-Identifier: MIT

package hubconf

import (
	"fmt"
	"path/filepath"
	"strings"

	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
)

// Defaults is the configuration of a board of that architecture before its
// file is read: everything but the hub.
func Defaults(target string) Config {
	return Config{Keys: DefaultKeys, Root: DefaultRoot, State: DefaultState, Target: target}
}

// Parse reads the configuration file's text over the defaults and checks
// the result.
func Parse(text []byte, config Config) (Config, error) {
	for number, line := range strings.Split(string(text), "\n") {
		line = strings.TrimSpace(line)
		if line == "" || strings.HasPrefix(line, "#") {
			continue
		}
		key, value, found := strings.Cut(line, "=")
		if !found {
			return Config{}, fmt.Errorf("%w (line %d)", ErrSyntax, number+1)
		}
		if err := set(&config, strings.TrimSpace(key), strings.TrimSpace(value)); err != nil {
			return Config{}, fmt.Errorf("%w (line %d)", err, number+1)
		}
	}
	return config, check(config)
}

// set stores one setting.
func set(config *Config, key, value string) error {
	switch key {
	case "hub":
		config.Hub = value
	case "keys":
		config.Keys = value
	case "root":
		config.Root = value
	case "state":
		config.State = value
	case "target":
		config.Target = value
	default:
		return ErrUnknownKey
	}
	return nil
}

// check refuses a configuration rio-get could not safely work from.
func check(config Config) error {
	if config.Hub == "" {
		return ErrNoHub
	}
	for _, path := range []string{config.Keys, config.Root, config.State} {
		if !filepath.IsAbs(path) {
			return ErrPath
		}
	}
	if !manifest.ValidTarget(config.Target) {
		return ErrTarget
	}
	return nil
}
