"""Fetch BeIR scifact corpus and queries as JSON lines through the Hugging Face datasets-server rows API.

Usage: python3 -I fetch_scifact.py OUTDIR
"""
import json
import sys
import time
import urllib.error
import urllib.request

out = sys.argv[1]
BASE = "https://datasets-server.huggingface.co/rows?dataset=BeIR/scifact&config={c}&split={c}&offset={o}&length=100"


def get(url):
    for attempt in range(12):
        try:
            with urllib.request.urlopen(url, timeout=60) as r:
                return json.load(r)
        except (urllib.error.URLError, OSError, json.JSONDecodeError) as e:
            # Rate limits (HTTP 429) and network errors: wait longer each time.
            print("retry", url[-40:], e, file=sys.stderr)
            time.sleep(min(20 * (attempt + 1), 120))
    raise SystemExit("failed " + url)


def fetch(config):
    rows, offset = [], 0
    while True:
        data = get(BASE.format(c=config, o=offset))
        batch = [x["row"] for x in data["rows"]]
        rows += batch
        offset += len(batch)
        if not batch or offset >= data.get("num_rows_total", 0):
            return rows
        time.sleep(1.0)


for config in ("corpus", "queries"):
    rows = fetch(config)
    with open(f"{out}/{config}.jsonl", "w") as f:
        f.writelines(
            json.dumps({"_id": str(r["_id"]), "title": r.get("title", ""), "text": r["text"]}) + "\n" for r in rows
        )
    print(config, len(rows))
