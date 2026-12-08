package main

import (
	"encoding/binary"
	"fmt"
	"hash/crc32"
	"io"
	"os"
	"path/filepath"
	"syscall"
)

const (
	journalMagic    = "MILWAL01"
	maxJournalFrame = 1 << 20
)

// shortcut: the append-only journal grows without bound; add compaction before production-scale use.
type journal struct {
	file *os.File
}

// @spec CLI-013, CLI-015, CLI-016, CLI-017, CLI-019, CLI-020
func openJournal(path string, replay func(string) error) (*journal, error) {
	f, err := os.OpenFile(path, os.O_CREATE|os.O_EXCL|os.O_RDWR, 0600)
	fresh := err == nil
	if err != nil {
		if !os.IsExist(err) {
			return nil, err
		}
		f, err = os.OpenFile(path, os.O_RDWR, 0)
		if err != nil {
			return nil, err
		}
	}
	failed := func(err error) (*journal, error) {
		_ = syscall.Flock(int(f.Fd()), syscall.LOCK_UN)
		_ = f.Close()
		return nil, err
	}
	if err := syscall.Flock(int(f.Fd()), syscall.LOCK_EX|syscall.LOCK_NB); err != nil {
		return failed(fmt.Errorf("database is locked: %w", err))
	}
	info, err := f.Stat()
	if err != nil {
		return failed(err)
	}
	if !info.Mode().IsRegular() {
		return failed(fmt.Errorf("journal is not a regular file"))
	}
	if info.Mode().Perm() != 0600 {
		if err := f.Chmod(0600); err != nil {
			return failed(err)
		}
		if err := f.Sync(); err != nil {
			return failed(err)
		}
	}
	if fresh {
		if err := writeAll(f, []byte(journalMagic)); err != nil {
			return failed(err)
		}
		if err := f.Sync(); err != nil {
			return failed(err)
		}
		if err := syncDirectory(filepath.Dir(path)); err != nil {
			return failed(err)
		}
	} else if info.Size() == 0 {
		return failed(fmt.Errorf("invalid or unsupported journal header"))
	} else if err := recoverJournal(f, replay); err != nil {
		return failed(err)
	}
	if _, err := f.Seek(0, io.SeekEnd); err != nil {
		return failed(err)
	}
	return &journal{file: f}, nil
}

func recoverJournal(f *os.File, replay func(string) error) error {
	if _, err := f.Seek(0, io.SeekStart); err != nil {
		return err
	}
	magic := make([]byte, len(journalMagic))
	if _, err := io.ReadFull(f, magic); err != nil || string(magic) != journalMagic {
		return fmt.Errorf("invalid or unsupported journal header")
	}
	offset := int64(len(journalMagic))
	for {
		var header [8]byte
		n, err := io.ReadFull(f, header[:])
		if err == io.EOF && n == 0 {
			return nil
		}
		if err == io.ErrUnexpectedEOF {
			return truncateTail(f, offset)
		}
		if err != nil {
			return err
		}
		length := binary.BigEndian.Uint32(header[:4])
		checksum := binary.BigEndian.Uint32(header[4:])
		if length == 0 || length > maxJournalFrame {
			return fmt.Errorf("invalid journal frame length at byte %d", offset)
		}
		command := make([]byte, int(length))
		n, err = io.ReadFull(f, command)
		if err == io.ErrUnexpectedEOF {
			return truncateTail(f, offset)
		}
		if err != nil {
			return err
		}
		if crc32.ChecksumIEEE(command) != checksum {
			return fmt.Errorf("journal checksum mismatch at byte %d", offset)
		}
		if err := replay(string(command)); err != nil {
			return fmt.Errorf("invalid journal command at byte %d: %w", offset, err)
		}
		offset += int64(len(header)) + int64(n)
	}
}

func truncateTail(f *os.File, offset int64) error {
	if err := f.Truncate(offset); err != nil {
		return err
	}
	return f.Sync()
}

// @spec CLI-014, CLI-018
func (j *journal) append(command string) error {
	if len(command) == 0 || len(command) > maxJournalFrame {
		return fmt.Errorf("journal command exceeds frame limit")
	}
	start, err := j.file.Seek(0, io.SeekEnd)
	if err != nil {
		return err
	}
	var header [8]byte
	binary.BigEndian.PutUint32(header[:4], uint32(len(command)))
	binary.BigEndian.PutUint32(header[4:], crc32.ChecksumIEEE([]byte(command)))
	if err := writeAll(j.file, header[:]); err != nil {
		_ = j.file.Truncate(start)
		return fmt.Errorf("durability uncertain: %w", err)
	}
	if err := writeAll(j.file, []byte(command)); err != nil {
		_ = j.file.Truncate(start)
		return fmt.Errorf("durability uncertain: %w", err)
	}
	if err := j.file.Sync(); err != nil {
		return fmt.Errorf("durability uncertain: %w", err)
	}
	return nil
}

func (j *journal) close() error {
	unlockErr := syscall.Flock(int(j.file.Fd()), syscall.LOCK_UN)
	closeErr := j.file.Close()
	if unlockErr != nil {
		return unlockErr
	}
	return closeErr
}

func writeAll(w io.Writer, data []byte) error {
	for len(data) > 0 {
		n, err := w.Write(data)
		if err != nil {
			return err
		}
		if n == 0 {
			return io.ErrShortWrite
		}
		data = data[n:]
	}
	return nil
}

func syncDirectory(path string) error {
	dir, err := os.Open(path)
	if err != nil {
		return err
	}
	defer dir.Close()
	return dir.Sync()
}
