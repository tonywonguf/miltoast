package main

import (
	"bytes"
	"encoding/binary"
	"hash/crc32"
	"io"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

// Fuzz harness for the three input parsers of the CLI (idea from prometheus util/fuzzing).
// Run one for 20 seconds with:
//   go test -run='^$' -fuzz=FuzzRunSession -fuzztime=20s ./cmd/miltoast
// The seed corpus runs as a normal test in `go test ./...`.

const fuzzMaxInput = 10240

// FuzzRunSession feeds arbitrary bytes to the command line parser (stdin of the REPL).
func FuzzRunSession(f *testing.F) {
	f.Add([]byte("help\n"))
	f.Add([]byte("create docs 2 l2\ninsert docs x 1 0\ninsert docs y -1 0\nget docs x\nsearch docs 3 0 0\ndelete docs x\nexit\n"))
	f.Add([]byte("create a 3 cosine\ninsert a k 1 2 3\nreplace a k 3 2 1\nsearch a 1 1 1 1\n"))
	f.Add([]byte("insert docs z NaN 1\nunknown\n\n\t\r\n"))
	f.Add([]byte("create x 0 l2\ncreate x -1 l2\ncreate x 99999999999999999999 l2\n"))
	f.Fuzz(func(t *testing.T, data []byte) {
		if len(data) > fuzzMaxInput {
			t.Skip()
		}
		var out, errout bytes.Buffer
		// A returned error is fine. A panic is the failure.
		_ = run(bytes.NewReader(data), &out, &errout)
	})
}

// FuzzParseArgs feeds arbitrary command-line words to the flag parser.
func FuzzParseArgs(f *testing.F) {
	f.Add("--db\x00/tmp/x.db")
	f.Add("-db=\x00")
	f.Add("--help")
	f.Add("--db\x00a\x00extra")
	f.Add("")
	f.Add("--nope=1\x00-")
	f.Fuzz(func(t *testing.T, joined string) {
		if len(joined) > fuzzMaxInput {
			t.Skip()
		}
		args := strings.Split(joined, "\x00")
		path, err := parseArgs(args)
		if err == nil && path == "" {
			// No error and no path is valid only when --db is absent.
			for _, a := range args {
				if strings.HasPrefix(a, "-db") || strings.HasPrefix(a, "--db") {
					t.Fatalf("empty database path accepted for %q", args)
				}
			}
		}
	})
}

func journalFrame(command string) []byte {
	var header [8]byte
	binary.BigEndian.PutUint32(header[:4], uint32(len(command)))
	binary.BigEndian.PutUint32(header[4:], crc32.ChecksumIEEE([]byte(command)))
	return append(header[:], command...)
}

// FuzzJournalReplay writes arbitrary bytes as a journal file and opens the database on it.
func FuzzJournalReplay(f *testing.F) {
	valid := []byte(journalMagic)
	valid = append(valid, journalFrame("create docs 2 l2")...)
	valid = append(valid, journalFrame("insert docs x 1 0")...)
	f.Add(valid)
	f.Add(valid[:len(valid)-3])                                 // torn tail
	f.Add([]byte(journalMagic))                                 // header only
	f.Add([]byte("MILWAL02"))                                   // wrong version
	f.Add(append([]byte(journalMagic), 0, 0, 0, 0, 0, 0, 0, 0)) // zero length frame
	f.Add([]byte{})
	dir := f.TempDir()
	f.Fuzz(func(t *testing.T, data []byte) {
		if len(data) > fuzzMaxInput {
			t.Skip()
		}
		path := filepath.Join(dir, "fuzz.journal")
		if err := os.WriteFile(path, data, 0600); err != nil {
			t.Fatal(err)
		}
		defer os.Remove(path)
		// An error for a damaged journal is fine. A panic is the failure.
		_ = runWithDB(strings.NewReader("get docs x\nexit\n"), io.Discard, io.Discard, path)
	})
}
