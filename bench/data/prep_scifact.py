"""Make the hybrid benchmark set from BeIR scifact.

The script embeds each document and each test query with a local Ollama
model, and writes the files that bench_combos reads:
  base.fvecs, base.txt     one record per line (ASCII text)
  query.fvecs, query.txt   test queries that have relevance judgments
  qrels.tsv                query index, document index, relevance

Usage: python3 -I prep_scifact.py DATADIR [MODEL]
"""
import json
import re
import struct
import sys
import urllib.request

data = sys.argv[1]
model = sys.argv[2] if len(sys.argv) > 2 else "nomic-embed-text"
NON_ASCII = re.compile(r"[^\x20-\x7e]+")


def clean(s):
    return NON_ASCII.sub(" ", s).strip()[:60000]


def embed(texts):
    body = json.dumps({"model": model, "input": texts, "truncate": True}).encode()
    req = urllib.request.Request("http://127.0.0.1:11434/api/embed", body, {"Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=600) as r:
        return json.load(r)["embeddings"]


def write_set(prefix, texts, embed_prefix):
    with open(f"{data}/{prefix}.fvecs", "wb") as fv, open(f"{data}/{prefix}.txt", "w") as ft:
        for i in range(0, len(texts), 32):
            batch = texts[i : i + 32]
            for t, e in zip(batch, embed([embed_prefix + t for t in batch]), strict=True):
                fv.write(struct.pack("<i", len(e)) + struct.pack(f"<{len(e)}f", *e))
                ft.write(t + "\n")
            print(prefix, i + len(batch), "of", len(texts), file=sys.stderr)


def load(name):
    with open(f"{data}/{name}.jsonl") as f:
        return [json.loads(line) for line in f]


docs = load("corpus")
doc_index = {d["_id"]: i for i, d in enumerate(docs)}
queries = {q["_id"]: q for q in load("queries")}
judged = {}
with open(f"{data}/test.tsv") as f:
    next(f)  # header
    for line in f:
        qid, did, rel = line.rstrip("\n").split("\t")
        if qid in queries and did in doc_index and int(rel) > 0:
            judged.setdefault(qid, []).append((doc_index[did], int(rel)))
qids = sorted(judged, key=int)

write_set("base", [clean(d["title"] + ". " + d["text"]) for d in docs], "search_document: ")
write_set("query", [clean(queries[q]["text"]) for q in qids], "search_query: ")
with open(f"{data}/qrels.tsv", "w") as f:
    f.writelines(f"{qi}\t{di}\t{rel}\n" for qi, q in enumerate(qids) for di, rel in judged[q])
print("documents", len(docs), "queries", len(qids))
