package main

import (
	"encoding/json"
	"errors"
	"fmt"
	"io/fs"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
)

// config is the app as gui.json, next to main.go, describes it. Every field is optional.
type config struct {
	ID          string   `json:"id"`          // com.example.app; never change it once published
	Name        string   `json:"name"`        // under the icon
	Version     string   `json:"version"`     // what people see
	Build       int      `json:"build"`       // grows with every release
	Icon        string   `json:"icon"`        // a square PNG, 512 pixels or more
	Background  string   `json:"background"`  // #rrggbb, behind the icon while the app opens
	Orientation string   `json:"orientation"` // portrait or landscape; empty = as the device is held
	Files       []string `json:"files"`       // files and folders the program opens
	HTTP        bool     `json:"http"`        // allow http:// addresses besides localhost

	Permissions []string       `json:"permissions"` // Android's: CAMERA, or in full: android.permission.CAMERA
	IOS         map[string]any `json:"ios"`         // more of iOS's Info.plist, such as NSCameraUsageDescription

	dir      string // of the main package
	path     string // its import path
	terminal int    // the port of the device where "gui run" gets what the program prints, or 0
}

var (
	idPattern    = regexp.MustCompile(`^[a-zA-Z][a-zA-Z0-9_]*(\.[a-zA-Z][a-zA-Z0-9_]*)+$`)
	colorPattern = regexp.MustCompile(`^#[0-9a-fA-F]{6}$`)
)

func loadConfig(target, pkg string) (*config, error) {
	cmd := exec.Command("go", "list", "-f", "{{.Dir}}\n{{.ImportPath}}\n{{.Name}}", pkg)
	cmd.Env = append(os.Environ(), "GOOS="+target, "CGO_ENABLED=1")
	cmd.Stderr = os.Stderr
	out, err := cmd.Output()
	if err != nil {
		return nil, err
	}
	info := strings.Split(strings.ReplaceAll(string(out), "\r\n", "\n"), "\n")
	if len(info) < 3 || info[2] != "main" {
		return nil, fmt.Errorf("%s is not a main package", pkg)
	}
	c := &config{dir: info[0], path: info[1]}
	data, err := os.ReadFile(filepath.Join(c.dir, "gui.json"))
	if err == nil {
		d := json.NewDecoder(strings.NewReader(string(data)))
		d.DisallowUnknownFields()
		err = d.Decode(c)
	} else if errors.Is(err, fs.ErrNotExist) {
		err = nil
	}
	if err != nil {
		return nil, fmt.Errorf("gui.json: %w", err)
	}

	if c.Name == "" {
		c.Name = filepath.Base(c.dir)
	}
	if c.ID == "" {
		c.ID = defaultID(c.path)
	}
	if !idPattern.MatchString(c.ID) {
		return nil, fmt.Errorf("gui.json: id %q: use letters, digits and dots, as in com.example.app", c.ID)
	}
	if c.Version == "" {
		c.Version = "1.0"
	}
	if c.Build == 0 {
		c.Build = 1
	}
	if c.Background == "" {
		c.Background = "#ffffff"
	}
	if !colorPattern.MatchString(c.Background) {
		return nil, fmt.Errorf("gui.json: background %q: use #rrggbb", c.Background)
	}
	switch c.Orientation {
	case "", "portrait", "landscape":
	default:
		return nil, fmt.Errorf("gui.json: orientation %q: use portrait or landscape", c.Orientation)
	}
	return c, nil
}

// color is the background as 0xFFrrggbb.
func (c *config) color() uint32 {
	v, _ := strconv.ParseUint(c.Background[1:], 16, 32)
	return 0xFF000000 | uint32(v)
}

// eachFile calls add with every file the program brings: where it is, and the path the program opens
// it by, which is the same as on the computer.
func (c *config) eachFile(add func(path, name string) error) error {
	added := map[string]bool{}
	for _, name := range c.Files {
		if !filepath.IsLocal(filepath.FromSlash(name)) {
			return fmt.Errorf("gui.json: files: %q is outside the program's folder", name)
		}
		err := filepath.WalkDir(filepath.Join(c.dir, filepath.FromSlash(name)), func(path string, d fs.DirEntry, err error) error {
			if err != nil || d.IsDir() {
				return err
			}
			rel, err := filepath.Rel(c.dir, path)
			if err != nil || added[rel] {
				return err
			}
			added[rel] = true
			return add(path, filepath.ToSlash(rel))
		})
		if err != nil {
			return fmt.Errorf("gui.json: files: %w", err)
		}
	}
	return nil
}

// iconFile is where the icon is, or "" for the default one.
func (c *config) iconFile() string {
	if c.Icon == "" {
		return ""
	}
	return filepath.Join(c.dir, filepath.FromSlash(c.Icon))
}

// defaultID turns an import path into an id: github.com/ana/app is com.github.ana.app.
func defaultID(path string) string {
	parts := strings.Split(path, "/")
	if host := strings.Split(parts[0], "."); len(host) > 1 {
		for i, j := 0, len(host)-1; i < j; i, j = i+1, j-1 {
			host[i], host[j] = host[j], host[i]
		}
		parts = append(host, parts[1:]...)
	} else {
		parts = append([]string{"com", "example"}, parts...)
	}
	for i, p := range parts {
		p = strings.Map(func(r rune) rune {
			switch {
			case r >= 'a' && r <= 'z', r >= '0' && r <= '9':
				return r
			case r >= 'A' && r <= 'Z':
				return r + 'a' - 'A'
			}
			return '_'
		}, p)
		if p == "" || p[0] < 'a' || p[0] > 'z' {
			p = "a" + p
		}
		parts[i] = p
	}
	return strings.Join(parts, ".")
}
