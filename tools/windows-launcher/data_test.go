package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestGameDataRequiresLocalFiles(t *testing.T) {
	root := t.TempDir()
	t.Setenv("OPENGTA_DATA", "")
	t.Setenv("APPDATA", root)
	t.Setenv("LOCALAPPDATA", root)
	t.Setenv("XDG_CACHE_HOME", root)
	if _, err := gameData(root); err == nil || !strings.Contains(err.Error(), "GTAINSTALLER.ZIP") {
		t.Fatalf("expected instructions for supplying local game data, got %v", err)
	}
}

func TestClassicsImport(t *testing.T) {
	archive := os.Getenv("OG_TEST_ARCHIVE")
	if archive == "" {
		t.Skip("set OG_TEST_ARCHIVE to test the original distribution")
	}
	root := t.TempDir()
	if err := os.Mkdir(filepath.Join(root, "data"), 0755); err != nil {
		t.Fatal(err)
	}
	if err := unpack(archive, root); err != nil {
		t.Fatal(err)
	}
}
