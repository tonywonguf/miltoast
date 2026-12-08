package main

import (
	"bytes"
	"encoding/binary"
	"encoding/json"
	"fmt"
	"hash/crc32"
	"io"
	"os"
	"strconv"
	"strings"
	"testing"
)

// @spec CLI-001, CLI-002, CLI-003, CLI-004, CLI-005, CLI-006, CLI-007, CLI-008, CLI-009, CLI-010
func TestSession(t *testing.T) {
	input := "help\ncreate docs 2 l2\ninsert docs x 1 0\ninsert docs y -1 0\ninsert docs z NaN 1\nget docs x\nsearch docs 3 0 0\ndelete docs x\ndelete docs x\nunknown\nexit\n"
	var out, errout bytes.Buffer
	if err := run(strings.NewReader(input), &out, &errout); err != nil {
		t.Fatal(err)
	}
	for _, want := range []string{"create NAME DIMENSION", "ok\n", "1 0\n", "x 1\ny 1\nend\n", "true\nfalse\n"} {
		if !strings.Contains(out.String(), want) {
			t.Errorf("missing %q in %q", want, out.String())
		}
	}
	for _, want := range []string{"volatile: data is lost", "error: invalid number", "error: unknown command"} {
		if !strings.Contains(errout.String(), want) {
			t.Errorf("missing %q in %q", want, errout.String())
		}
	}
}

// @spec CLI-007, CLI-008, CLI-011, CLI-012
func TestInvalidInputKeepsSession(t *testing.T) {
	input := "create docs 2 l2\n" + strings.Repeat("a", 1<<20+1) + "\ninsert docs evil\x00suffix 1 2\ninsert docs a 1 2\ninsert docs a 3 4\nsearch docs 1 1 2\n"
	var out, errout bytes.Buffer
	if err := run(strings.NewReader(input), &out, &errout); err != nil {
		t.Fatal(err)
	}
	if !strings.Contains(errout.String(), "error: line too long") || !strings.Contains(errout.String(), "error: invalid syntax") || !strings.Contains(errout.String(), "error: RECORD_EXISTS") {
		t.Fatal(errout.String())
	}
	if !strings.Contains(out.String(), "a 0\nend\n") {
		t.Fatal(out.String())
	}
}

// @spec CORE-025, CORE-026, CORE-027, CORE-028, CORE-029, CORE-030, CORE-031, CLI-002, CLI-003, CLI-006, CLI-008
func TestNumericFixtures(t *testing.T) {
	data, err := os.ReadFile("../../tests/fixtures/core-search.json")
	if err != nil {
		t.Fatal(err)
	}
	var fixtures struct {
		Cases []struct {
			Name, Metric string
			Dimension, K int
			Records      []struct {
				ID     string
				Vector []float32
			}
			Query    []float32
			Expected []struct {
				ID       string
				Distance float64
			}
			ExpectedError string `json:"expected_error"`
		}
	}
	if err := json.Unmarshal(data, &fixtures); err != nil {
		t.Fatal(err)
	}
	for _, c := range fixtures.Cases {
		t.Run(c.Name, func(t *testing.T) {
			var input strings.Builder
			fmt.Fprintf(&input, "create test %d %s\n", c.Dimension, map[string]string{"squared_l2": "l2", "cosine": "cosine", "negative_inner_product": "ip"}[c.Metric])
			for _, r := range c.Records {
				fmt.Fprintf(&input, "insert test %s", r.ID)
				for _, v := range r.Vector {
					fmt.Fprintf(&input, " %g", v)
				}
				input.WriteByte('\n')
			}
			fmt.Fprintf(&input, "search test %d", c.K)
			for _, v := range c.Query {
				fmt.Fprintf(&input, " %g", v)
			}
			input.WriteByte('\n')
			var out, stderr bytes.Buffer
			if err := run(strings.NewReader(input.String()), &out, &stderr); err != nil {
				t.Fatal(err)
			}
			if c.ExpectedError != "" {
				if !strings.Contains(stderr.String(), "error: "+c.ExpectedError) {
					t.Fatal(stderr.String())
				}
				return
			}
			lines := strings.Split(strings.TrimSpace(out.String()), "\n")
			// The initial `ok` is collection creation, followed by one per inserted record.
			result := lines[1+len(c.Records):]
			if len(result) != len(c.Expected)+1 || result[len(result)-1] != "end" {
				t.Fatalf("result: %q", result)
			}
			for i, want := range c.Expected {
				fields := strings.Fields(result[i])
				if len(fields) != 2 || fields[0] != want.ID {
					t.Fatalf("result %d: %q", i, result[i])
				}
				got, err := strconv.ParseFloat(fields[1], 64)
				if err != nil || got != want.Distance {
					t.Fatalf("distance: %q != %g", fields[1], want.Distance)
				}
			}
		})
	}
}

// @spec CLI-013
func TestParseArgsRequiresPathWhenDatabaseFlagIsPresent(t *testing.T) {
	if path, err := parseArgs(nil); err != nil || path != "" {
		t.Fatalf("default path=%q err=%v", path, err)
	}
	if _, err := parseArgs([]string{"--db="}); err == nil {
		t.Fatal("expected empty database path to fail")
	}
	if path, err := parseArgs([]string{"--db", "data.wal"}); err != nil || path != "data.wal" {
		t.Fatalf("path=%q err=%v", path, err)
	}
}

// @spec CLI-013, CLI-014, CLI-015, CLI-019
func TestPersistentSessionSurvivesRestart(t *testing.T) {
	path := t.TempDir() + "/vectors.wal"
	var out, stderr bytes.Buffer
	if err := runWithDB(strings.NewReader("create docs 2 l2\ninsert docs a 1 2\nreplace docs a 3 4\ninsert docs b 5 6\ndelete docs b\n"), &out, &stderr, path); err != nil {
		t.Fatal(err)
	}
	info, err := os.Stat(path)
	if err != nil || info.Mode().Perm()&0077 != 0 {
		t.Fatalf("journal permissions: info=%v err=%v", info, err)
	}
	out.Reset()
	stderr.Reset()
	if err := runWithDB(strings.NewReader("get docs a\nsearch docs 1 3 4\n"), &out, &stderr, path); err != nil {
		t.Fatal(err)
	}
	if !strings.Contains(out.String(), "3 4\na 0\nend\n") {
		t.Fatalf("recovered state: %q", out.String())
	}
}

// @spec CLI-014
func TestPersistentSessionDoesNotJournalNoOpDelete(t *testing.T) {
	path := t.TempDir() + "/vectors.wal"
	var out, stderr bytes.Buffer
	if err := runWithDB(strings.NewReader("create docs 1 l2\n"), &out, &stderr, path); err != nil {
		t.Fatal(err)
	}
	before, err := os.Stat(path)
	if err != nil {
		t.Fatal(err)
	}
	if err := runWithDB(strings.NewReader("delete docs missing\n"), &out, &stderr, path); err != nil {
		t.Fatal(err)
	}
	after, err := os.Stat(path)
	if err != nil || before.Size() != after.Size() {
		t.Fatalf("journal grew for no-op delete: before=%d after=%d err=%v", before.Size(), after.Size(), err)
	}
}

// @spec CLI-016
func TestPersistentSessionTruncatesIncompleteTail(t *testing.T) {
	for name, tail := range map[string][]byte{
		"header":  {0, 0, 0},
		"payload": incompleteFrame(),
	} {
		t.Run(name, func(t *testing.T) {
			path := t.TempDir() + "/vectors.wal"
			var out, stderr bytes.Buffer
			if err := runWithDB(strings.NewReader("create docs 1 l2\ninsert docs a 2\n"), &out, &stderr, path); err != nil {
				t.Fatal(err)
			}
			f, err := os.OpenFile(path, os.O_APPEND|os.O_WRONLY, 0)
			if err != nil {
				t.Fatal(err)
			}
			if _, err := f.Write(tail); err != nil {
				t.Fatal(err)
			}
			if err := f.Close(); err != nil {
				t.Fatal(err)
			}
			out.Reset()
			if err := runWithDB(strings.NewReader("get docs a\n"), &out, &stderr, path); err != nil {
				t.Fatal(err)
			}
			if !strings.Contains(out.String(), "2\n") {
				t.Fatalf("recovered record: %q", out.String())
			}
		})
	}
}

func incompleteFrame() []byte {
	command := []byte("insert docs b 3")
	frame := make([]byte, 10)
	binary.BigEndian.PutUint32(frame[:4], uint32(len(command)))
	binary.BigEndian.PutUint32(frame[4:], crc32.ChecksumIEEE(command))
	copy(frame[8:], command[:2])
	return frame
}

// @spec CLI-017
func TestPersistentSessionRejectsEmptyExistingJournal(t *testing.T) {
	path := t.TempDir() + "/vectors.wal"
	if err := os.WriteFile(path, nil, 0600); err != nil {
		t.Fatal(err)
	}
	var out, stderr bytes.Buffer
	if err := runWithDB(strings.NewReader(""), &out, &stderr, path); err == nil {
		t.Fatal("expected invalid header error")
	}
}

// @spec CLI-017
func TestPersistentSessionRejectsCorruptJournal(t *testing.T) {
	path := t.TempDir() + "/vectors.wal"
	var out, stderr bytes.Buffer
	if err := runWithDB(strings.NewReader("create docs 1 l2\n"), &out, &stderr, path); err != nil {
		t.Fatal(err)
	}
	f, err := os.OpenFile(path, os.O_RDWR, 0)
	if err != nil {
		t.Fatal(err)
	}
	info, err := f.Stat()
	if err != nil {
		t.Fatal(err)
	}
	last := []byte{0}
	if _, err := f.ReadAt(last, info.Size()-1); err != nil {
		t.Fatal(err)
	}
	last[0] ^= 0xff
	if _, err := f.WriteAt(last, info.Size()-1); err != nil {
		t.Fatal(err)
	}
	f.Close()
	if err := runWithDB(strings.NewReader(""), &out, &stderr, path); err == nil {
		t.Fatal("expected checksum error")
	}
}

// @spec CLI-014, CLI-018
func TestPersistentSessionDoesNotAcknowledgeUnsyncedMutation(t *testing.T) {
	var out bytes.Buffer
	fatal, err := executeCommand([]string{"insert", "docs", "a", "1"}, &out, failingJournal{}, func(_ []string, writer io.Writer) error {
		_, err := fmt.Fprintln(writer, "ok")
		return err
	})
	if !fatal || err == nil || out.Len() != 0 {
		t.Fatalf("fatal=%t err=%v output=%q", fatal, err, out.String())
	}
}

type failingJournal struct{}

func (failingJournal) append(string) error { return fmt.Errorf("durability uncertain") }

// @spec CLI-019
func TestPersistentJournalRestrictsExistingPermissions(t *testing.T) {
	path := t.TempDir() + "/vectors.wal"
	first, err := openJournal(path, func(string) error { return nil })
	if err != nil {
		t.Fatal(err)
	}
	if err := first.close(); err != nil {
		t.Fatal(err)
	}
	if err := os.Chmod(path, 0644); err != nil {
		t.Fatal(err)
	}
	second, err := openJournal(path, func(string) error { return nil })
	if err != nil {
		t.Fatal(err)
	}
	defer second.close()
	info, err := os.Stat(path)
	if err != nil || info.Mode().Perm()&0077 != 0 {
		t.Fatalf("journal permissions: info=%v err=%v", info, err)
	}
}

// @spec CLI-020
func TestPersistentJournalRequiresExclusiveLock(t *testing.T) {
	path := t.TempDir() + "/vectors.wal"
	first, err := openJournal(path, func(string) error { return nil })
	if err != nil {
		t.Fatal(err)
	}
	defer first.close()
	if _, err := openJournal(path, func(string) error { return nil }); err == nil {
		t.Fatal("expected lock conflict")
	}
}

type failingReader struct{}

func (failingReader) Read([]byte) (int, error) { return 0, fmt.Errorf("read failed") }

// @spec CLI-012
func TestReadFailure(t *testing.T) {
	var out, stderr bytes.Buffer
	err := run(failingReader{}, &out, &stderr)
	if err == nil || err.Error() != "read failed" {
		t.Fatalf("unexpected error: %v", err)
	}
}
