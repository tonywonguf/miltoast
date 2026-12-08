package main

/*
#cgo CFLAGS: -std=c11 -Wall -Wextra -Werror -I../../engine
#cgo LDFLAGS: -lm -lpthread
#include "miltoast.h"
#include <stdlib.h>
*/
import "C"

import (
	"bufio"
	"bytes"
	"errors"
	"flag"
	"fmt"
	"io"
	"math"
	"os"
	"strconv"
	"strings"
	"unsafe"
)

func cstring(s string) *C.char { return C.CString(s) }
func statusError(s C.mt_status) error {
	if s == C.MT_OK {
		return nil
	}
	return errors.New(C.GoString(C.mt_status_name(s)))
}
func numbers(tokens []string) ([]C.float, error) {
	values := make([]C.float, len(tokens))
	if len(values) == 0 {
		return nil, errors.New("missing vector")
	}
	for i, token := range tokens {
		n, err := strconv.ParseFloat(token, 32)
		if err != nil || math.IsInf(n, 0) || math.IsNaN(n) {
			return nil, errors.New("invalid number")
		}
		values[i] = C.float(n)
	}
	return values, nil
}
func pointer(v []C.float) *C.float {
	if len(v) == 0 {
		return nil
	}
	return &v[0]
}

// @spec CLI-001, CLI-002, CLI-003, CLI-004, CLI-005, CLI-006, CLI-007, CLI-008, CLI-009, CLI-010, CLI-011, CLI-012
func run(input io.Reader, output, errorsOut io.Writer) error {
	return runWithDB(input, output, errorsOut, "")
}

// @spec CLI-013, CLI-014, CLI-015, CLI-018
func runWithDB(input io.Reader, output, errorsOut io.Writer, path string) error {
	db := C.mt_new()
	if db == nil {
		return errors.New("OUT_OF_MEMORY")
	}
	defer C.mt_free(db)
	var log *journal
	if path != "" {
		var err error
		log, err = openJournal(path, func(line string) error {
			fields := strings.Fields(line)
			if len(fields) == 0 || !persistentCommand(fields[0]) {
				return errors.New("not a state-changing command")
			}
			var ignored bytes.Buffer
			if err := command(db, fields, &ignored); err != nil {
				return err
			}
			if fields[0] == "delete" && ignored.String() != "true\n" {
				return errors.New("journal contains a no-op delete")
			}
			return nil
		})
		if err != nil {
			return fmt.Errorf("open database: %w", err)
		}
		defer log.close()
		fmt.Fprintln(errorsOut, "persistent: successful mutations are synchronized to disk")
	} else {
		fmt.Fprintln(errorsOut, "volatile: data is lost when this process exits")
	}
	reader := bufio.NewReader(input)
	for {
		var line []byte
		tooLong := false
		var readErr error
		for {
			part, err := reader.ReadSlice('\n')
			if len(line)+len(part) > 1<<20 {
				tooLong = true
			}
			if !tooLong {
				line = append(line, part...)
			}
			if err == bufio.ErrBufferFull {
				continue
			}
			readErr = err
			break
		}
		if readErr != nil && readErr != io.EOF {
			return readErr
		}
		if tooLong {
			fmt.Fprintln(errorsOut, "error: line too long")
		} else if len(line) > 0 {
			invalid := false
			for _, b := range line {
				if b > 126 || b < 32 && b != '\t' && b != '\r' && b != '\n' {
					invalid = true
					break
				}
			}
			if invalid {
				fmt.Fprintln(errorsOut, "error: invalid syntax")
				if readErr == io.EOF {
					return nil
				}
				if readErr != nil {
					return readErr
				}
				continue
			}
			fields := strings.Fields(string(line))
			if len(fields) > 0 {
				if fields[0] == "exit" && len(fields) == 1 {
					return nil
				}
				var logger commandLogger
				if log != nil {
					logger = log
				}
				fatal, err := executeCommand(fields, output, logger, func(fields []string, out io.Writer) error {
					return command(db, fields, out)
				})
				if err != nil {
					if fatal {
						return err
					}
					fmt.Fprintln(errorsOut, "error:", err)
				}
			}
		}
		if readErr == io.EOF {
			return nil
		}
		if readErr != nil {
			return readErr
		}
	}
}

func command(db *C.mt_db, f []string, out io.Writer) error {
	syntax := errors.New("invalid syntax")
	switch f[0] {
	case "help":
		if len(f) != 1 {
			return syntax
		}
		fmt.Fprintln(out, "create NAME DIMENSION l2|cosine|ip\ninsert NAME ID COMPONENT...\nreplace NAME ID COMPONENT...\nget NAME ID\ndelete NAME ID\nsearch NAME K COMPONENT...\nhelp\nexit")
		return nil
	case "create":
		if len(f) != 4 {
			return syntax
		}
		dimension, err := strconv.ParseUint(f[2], 10, 64)
		if err != nil {
			return errors.New("invalid number")
		}
		var metric C.mt_metric
		switch f[3] {
		case "l2":
			metric = C.MT_L2
		case "cosine":
			metric = C.MT_COSINE
		case "ip":
			metric = C.MT_IP
		default:
			return errors.New("invalid metric")
		}
		name := cstring(f[1])
		defer C.free(unsafe.Pointer(name))
		if err := statusError(C.mt_create(db, name, C.size_t(dimension), metric)); err != nil {
			return err
		}
		fmt.Fprintln(out, "ok")
	case "insert", "replace":
		if len(f) < 4 {
			return syntax
		}
		values, err := numbers(f[3:])
		if err != nil {
			return err
		}
		name, id := cstring(f[1]), cstring(f[2])
		defer C.free(unsafe.Pointer(name))
		defer C.free(unsafe.Pointer(id))
		var s C.mt_status
		if f[0] == "insert" {
			s = C.mt_insert(db, name, id, pointer(values), C.size_t(len(values)))
		} else {
			s = C.mt_replace(db, name, id, pointer(values), C.size_t(len(values)))
		}
		if err := statusError(s); err != nil {
			return err
		}
		fmt.Fprintln(out, "ok")
	case "get":
		if len(f) != 3 {
			return syntax
		}
		name, id := cstring(f[1]), cstring(f[2])
		defer C.free(unsafe.Pointer(name))
		defer C.free(unsafe.Pointer(id))
		var values *C.float
		var length C.size_t
		if err := statusError(C.mt_get(db, name, id, &values, &length)); err != nil {
			return err
		}
		defer C.mt_vector_free(values)
		parts := make([]string, int(length))
		for i, v := range unsafe.Slice(values, int(length)) {
			parts[i] = strconv.FormatFloat(float64(v), 'g', -1, 32)
		}
		fmt.Fprintln(out, strings.Join(parts, " "))
	case "delete":
		if len(f) != 3 {
			return syntax
		}
		name, id := cstring(f[1]), cstring(f[2])
		defer C.free(unsafe.Pointer(name))
		defer C.free(unsafe.Pointer(id))
		var deleted C.bool
		if err := statusError(C.mt_delete(db, name, id, &deleted)); err != nil {
			return err
		}
		fmt.Fprintln(out, bool(deleted))
	case "search":
		if len(f) < 4 {
			return syntax
		}
		k, err := strconv.Atoi(f[2])
		if err != nil || k < math.MinInt32 || k > math.MaxInt32 {
			return errors.New("invalid number")
		}
		values, err := numbers(f[3:])
		if err != nil {
			return err
		}
		name := cstring(f[1])
		defer C.free(unsafe.Pointer(name))
		var results C.mt_results
		if err := statusError(C.mt_search(db, name, pointer(values), C.size_t(len(values)), C.int(k), &results)); err != nil {
			return err
		}
		defer C.mt_results_free(&results)
		for _, hit := range unsafe.Slice(results.hits, int(results.count)) {
			fmt.Fprintf(out, "%s %s\n", C.GoString(hit.id), strconv.FormatFloat(float64(hit.distance), 'g', -1, 64))
		}
		fmt.Fprintln(out, "end")
	default:
		return errors.New("unknown command")
	}
	return nil
}

func persistentCommand(name string) bool {
	switch name {
	case "create", "insert", "replace", "delete":
		return true
	default:
		return false
	}
}

type commandLogger interface {
	append(string) error
}

func shouldJournal(fields []string, output string) bool {
	if len(fields) == 0 || !persistentCommand(fields[0]) {
		return false
	}
	return fields[0] != "delete" || output == "true\n"
}

func executeCommand(fields []string, output io.Writer, log commandLogger, execute func([]string, io.Writer) error) (bool, error) {
	var commandOutput bytes.Buffer
	if err := execute(fields, &commandOutput); err != nil {
		return false, err
	}
	if log != nil && shouldJournal(fields, commandOutput.String()) {
		if err := log.append(strings.Join(fields, " ")); err != nil {
			return true, err
		}
	}
	_, err := io.Copy(output, &commandOutput)
	return err != nil, err
}

// @spec CLI-013
func parseArgs(args []string) (string, error) {
	flags := flag.NewFlagSet("miltoast", flag.ContinueOnError)
	flags.SetOutput(io.Discard)
	path := flags.String("db", "", "persist CLI data in PATH")
	if err := flags.Parse(args); err != nil {
		return "", err
	}
	if flags.NArg() != 0 {
		return "", errors.New("unexpected positional arguments")
	}
	specified := false
	flags.Visit(func(f *flag.Flag) {
		if f.Name == "db" {
			specified = true
		}
	})
	if specified && *path == "" {
		return "", errors.New("database path cannot be empty")
	}
	return *path, nil
}

func main() {
	dbPath, err := parseArgs(os.Args[1:])
	if err != nil {
		fmt.Fprintln(os.Stderr, "error:", err)
		fmt.Fprintln(os.Stderr, "usage: miltoast [--db PATH]")
		os.Exit(2)
	}
	if dbPath == "" {
		err = run(os.Stdin, os.Stdout, os.Stderr)
	} else {
		err = runWithDB(os.Stdin, os.Stdout, os.Stderr, dbPath)
	}
	if err != nil {
		fmt.Fprintln(os.Stderr, "error:", err)
		os.Exit(1)
	}
}
