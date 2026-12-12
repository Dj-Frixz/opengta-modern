package main

import (
	"archive/zip"
	"crypto/sha256"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"strings"
)

var cabinets = map[string]string{"data1.cab": "d132af102240b580e5c378c2b80f76ec167aa97ea7ce65636ecaecf72c0ad925", "data2.cab": "b0c5c1bac5d8a00cd2d786ebca961344f12bd56b0476d133a15990a079923962"}

func exists(p string) bool { i, e := os.Stat(p); return e == nil && i.Mode().IsRegular() }
func usable(p string) bool {
	return p != "" && ((exists(filepath.Join(p, "data1.cab")) && exists(filepath.Join(p, "data2.cab"))) || (exists(filepath.Join(p, "WINO", "Grand Theft Auto.exe")) && exists(filepath.Join(p, "GTADATA", "MISSION.INI"))))
}
func copyData(path string, r io.Reader, expected string) error {
	f, e := os.Create(path)
	if e != nil {
		return e
	}
	h := sha256.New()
	_, e = io.Copy(io.MultiWriter(f, h), r)
	closeErr := f.Close()
	if e != nil {
		return e
	}
	if closeErr != nil {
		return closeErr
	}
	if expected != "" && fmt.Sprintf("%x", h.Sum(nil)) != expected {
		return fmt.Errorf("wrong checksum for %s", filepath.Base(path))
	}
	return nil
}
func unpack(archive, work string) error {
	z, e := zip.OpenReader(archive)
	if e != nil {
		return e
	}
	defer z.Close()
	nested := filepath.Join(work, "installer.bin")
	for _, f := range z.File {
		if strings.EqualFold(filepath.Base(f.Name), "GTAINSTALLER.exe") {
			r, e := f.Open()
			if e != nil {
				return e
			}
			e = copyData(nested, r, "")
			r.Close()
			if e != nil {
				return e
			}
			break
		}
	}
	inner, e := zip.OpenReader(nested)
	if e != nil {
		return fmt.Errorf("opening installer payload: %w", e)
	}
	defer inner.Close()
	for _, f := range inner.File {
		name := strings.ToLower(filepath.Base(f.Name))
		want, ok := cabinets[name]
		if !ok {
			continue
		}
		r, e := f.Open()
		if e != nil {
			return e
		}
		e = copyData(filepath.Join(work, "data", name), r, want)
		r.Close()
		if e != nil {
			return e
		}
	}
	if !usable(filepath.Join(work, "data")) {
		return fmt.Errorf("installer is missing game cabinets")
	}
	return nil
}
func gameData(root string) (string, error) {
	cache, e := os.UserCacheDir()
	if e != nil {
		return "", e
	}
	base := filepath.Join(cache, "OpenGTA-CityMap")
	dst := filepath.Join(base, "data")
	saved, _ := os.ReadFile(filepath.Join(os.Getenv("APPDATA"), "OpenGTA", "data-location"))
	for _, p := range []string{os.Getenv("OPENGTA_DATA"), filepath.Join(root, "game-data"), root, strings.TrimSpace(strings.TrimPrefix(string(saved), "\ufeff")), dst} {
		if usable(p) {
			return p, nil
		}
	}
	archive := filepath.Join(root, "GTAINSTALLER.ZIP")
	if !exists(archive) {
		return "", fmt.Errorf("game data is required. Put your GTAINSTALLER.ZIP beside OpenGTA.exe or place the game data in the game-data folder. See START-HERE.txt")
	}
	if e = os.MkdirAll(base, 0755); e != nil {
		return "", e
	}
	work, e := os.MkdirTemp(base, "setup-")
	if e != nil {
		return "", e
	}
	defer os.RemoveAll(work)
	fmt.Println("Extracting and verifying both game cabinets...")
	data := filepath.Join(work, "data")
	if e = os.Mkdir(data, 0755); e != nil {
		return "", e
	}
	if e = unpack(archive, work); e != nil {
		return "", e
	}
	if e = os.Rename(data, dst); e != nil && !usable(dst) {
		return "", e
	}
	return dst, nil
}
