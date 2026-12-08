// Command analyze reads the CSV output of engine/bench_combos.c and writes a
// Markdown report: the mean and 95% confidence interval of each metric for
// each combination, the Pareto front of each workload, and a comparison of
// each exact combination with the reference search.
//
// Usage: go run ./bench/analyze RESULTS.csv... > report.md
package main

import (
	"encoding/csv"
	"fmt"
	"io"
	"math"
	"os"
	"sort"
	"strconv"
	"strings"
)

// metric describes one measured column. Higher is better when up is true.
type metric struct {
	col   string
	label string
	up    bool
	scale float64
	unit  string
}

var metrics = []metric{
	{"recall10", "recall@10", true, 1, ""},
	{"ndcg10", "nDCG@10", true, 1, ""},
	{"qps", "QPS", true, 1, ""},
	{"p50_us", "p50", false, 1, "us"},
	{"p99_us", "p99", false, 1, "us"},
	{"heap_bytes", "memory", false, 1.0 / (1 << 20), "MiB"},
	{"build_s", "build", false, 1, "s"},
}

// Two-sided 95% Student t values for 1 to 10 degrees of freedom.
var tTable = []float64{12.706, 4.303, 3.182, 2.776, 2.571, 2.447, 2.365, 2.306, 2.262, 2.228}

type stat struct{ mean, half float64 }

func summarize(v []float64) stat {
	n := float64(len(v))
	if n == 0 {
		return stat{math.NaN(), math.NaN()}
	}
	var sum float64
	for _, x := range v {
		sum += x
	}
	mean := sum / n
	if len(v) < 2 {
		return stat{mean, math.NaN()}
	}
	var ss float64
	for _, x := range v {
		ss += (x - mean) * (x - mean)
	}
	t := 1.96
	if df := len(v) - 1; df <= len(tTable) {
		t = tTable[df-1]
	}
	return stat{mean, t * math.Sqrt(ss/(n-1)/n)}
}

type combo struct {
	features uint64
	runs     map[string][]float64
	stats    map[string]stat
	failed   int
}

func names(f uint64) string {
	if f == 0 {
		return "reference"
	}
	parts := []string{}
	for i, n := range []string{"HNSW", "INT8", "BLOCKED", "HYBRID", "BATCH4", "SIMD", "PARTITION"} {
		if f&(1<<i) != 0 {
			parts = append(parts, n)
		}
	}
	return strings.Join(parts, "+")
}

func load(path string, sets map[string]map[uint64]*combo, order *[]string) error {
	f, err := os.Open(path)
	if err != nil {
		return err
	}
	defer f.Close()
	r := csv.NewReader(f)
	head, err := r.Read()
	if err != nil {
		return err
	}
	col := map[string]int{}
	for i, h := range head {
		col[h] = i
	}
	for {
		rec, err := r.Read()
		if err == io.EOF {
			return nil
		}
		if err != nil {
			return err
		}
		set := rec[col["set"]]
		if sets[set] == nil {
			sets[set] = map[uint64]*combo{}
			*order = append(*order, set)
		}
		feat, err := strconv.ParseUint(rec[col["features"]], 16, 8)
		if err != nil {
			return err
		}
		c := sets[set][feat]
		if c == nil {
			c = &combo{features: feat, runs: map[string][]float64{}}
			sets[set][feat] = c
		}
		if rec[col["status"]] != "0" {
			c.failed++
			continue
		}
		for _, m := range metrics {
			if v, err := strconv.ParseFloat(rec[col[m.col]], 64); err == nil && !math.IsNaN(v) {
				c.runs[m.col] = append(c.runs[m.col], v*m.scale)
			}
		}
	}
}

// better reports whether a is at least as good as b on m (by mean).
func better(m metric, a, b float64) bool {
	if m.up {
		return a >= b
	}
	return a <= b
}

// dominates reports whether a is at least as good as b on every metric and
// strictly better on one.
func dominates(a, b *combo, ms []metric) bool {
	strict := false
	for _, m := range ms {
		x, y := a.stats[m.col].mean, b.stats[m.col].mean
		if !better(m, x, y) {
			return false
		}
		if x != y {
			strict = true
		}
	}
	return strict
}

func front(cs []*combo, ms []metric) []*combo {
	var out []*combo
	for _, a := range cs {
		dominated := false
		for _, b := range cs {
			if a != b && dominates(b, a, ms) {
				dominated = true
				break
			}
		}
		if !dominated {
			out = append(out, a)
		}
	}
	return out
}

func format(m metric, s stat) string {
	if math.IsNaN(s.mean) {
		return "n/a"
	}
	prec := 1
	if m.col == "recall10" || m.col == "ndcg10" {
		prec = 4
	} else if m.col == "build_s" {
		prec = 3
	}
	if math.IsNaN(s.half) {
		return strconv.FormatFloat(s.mean, 'f', prec, 64)
	}
	return fmt.Sprintf("%.*f ± %.*f", prec, s.mean, prec, s.half)
}

// verdict compares x with the reference r on m: "better" or "worse" when the
// 95% intervals do not overlap, otherwise "same".
func verdict(m metric, x, r stat) string {
	lo, hi := x.mean-x.half, x.mean+x.half
	rlo, rhi := r.mean-r.half, r.mean+r.half
	switch {
	case math.IsNaN(x.half) || math.IsNaN(r.half):
		return "?"
	case lo > rhi:
		if m.up {
			return "better"
		}
		return "worse"
	case hi < rlo:
		if m.up {
			return "worse"
		}
		return "better"
	}
	return "same"
}

func main() {
	sets := map[string]map[uint64]*combo{}
	var order []string
	for _, p := range os.Args[1:] {
		if err := load(p, sets, &order); err != nil {
			fmt.Fprintln(os.Stderr, "analyze:", err)
			os.Exit(1)
		}
	}
	w := os.Stdout
	for _, set := range order {
		var cs []*combo
		var used []metric
		for _, c := range sets[set] {
			c.stats = map[string]stat{}
			for _, m := range metrics {
				c.stats[m.col] = summarize(c.runs[m.col])
			}
			cs = append(cs, c)
		}
		for _, m := range metrics {
			for _, c := range cs {
				if len(c.runs[m.col]) > 0 {
					used = append(used, m)
					break
				}
			}
		}
		sort.Slice(cs, func(i, j int) bool { return cs[i].stats["qps"].mean > cs[j].stats["qps"].mean })
		ref := sets[set][0]
		if ref == nil {
			ref = sets[set][8] // hybrid workloads: HYBRID alone is the reference
		}
		pf := front(cs, used)
		onFront := map[uint64]bool{}
		for _, c := range pf {
			onFront[c.features] = true
		}
		rq := []metric{used[0], {"qps", "QPS", true, 1, ""}}
		onRQ := map[uint64]bool{}
		for _, c := range front(cs, rq) {
			onRQ[c.features] = true
		}
		fmt.Fprintf(w, "## Workload %s\n\n", set)
		fmt.Fprintf(w, "%d combinations, %d runs each. Values are the mean ± the half-width of the 95%% confidence interval (Student t). ", len(cs), len(ref.runs["qps"]))
		fmt.Fprintf(w, "Column F: P = on the Pareto front of all metrics, R = on the front of %s and QPS. The table is sorted by QPS.\n\n", used[0].label)
		fmt.Fprint(w, "| mask | switches | F |")
		for _, m := range used {
			u := m.label
			if m.unit != "" {
				u += " (" + m.unit + ")"
			}
			fmt.Fprintf(w, " %s |", u)
		}
		fmt.Fprint(w, " failed runs |\n|---|---|---|")
		for range used {
			fmt.Fprint(w, "---|")
		}
		fmt.Fprint(w, "---|\n")
		for _, c := range cs {
			flag := ""
			if onFront[c.features] {
				flag += "P"
			}
			if onRQ[c.features] {
				flag += "R"
			}
			fmt.Fprintf(w, "| %02x | %s | %s |", c.features, names(c.features), flag)
			for _, m := range used {
				fmt.Fprintf(w, " %s |", format(m, c.stats[m.col]))
			}
			fmt.Fprintf(w, " %d |\n", c.failed)
		}
		fmt.Fprintf(w, "\nComparison of the exact combinations on the Pareto front with the reference (%s), by non-overlap of the 95%% intervals:\n\n", names(ref.features))
		fmt.Fprint(w, "| mask | switches |")
		for _, m := range used {
			fmt.Fprintf(w, " %s |", m.label)
		}
		fmt.Fprint(w, "\n|---|---|")
		for range used {
			fmt.Fprint(w, "---|")
		}
		fmt.Fprint(w, "\n")
		for _, c := range pf {
			if c.features&1 != 0 {
				continue
			}
			fmt.Fprintf(w, "| %02x | %s |", c.features, names(c.features))
			for _, m := range used {
				fmt.Fprintf(w, " %s |", verdict(m, c.stats[m.col], ref.stats[m.col]))
			}
			fmt.Fprint(w, "\n")
		}
		fmt.Fprint(w, "\n")
	}
}
