"""產生 data/ts.txt：繁→簡對照（OpenCC TSPhrases + TSCharacters，取第一個候選）。"""
import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "data", "raw", "opencc")
out = {}
for name in ("TSCharacters.txt", "TSPhrases.txt"):
    with open(os.path.join(SRC, name), encoding="utf-8") as f:
        for line in f:
            if line.startswith("#") or "\t" not in line:
                continue
            k, v = line.rstrip("\n").split("\t", 1)
            v = v.split(" ")[0]
            if k and v and k != v:
                out[k] = v
with open(os.path.join(ROOT, "data", "ts.txt"), "w", encoding="utf-8", newline="\n") as f:
    for k in sorted(out):
        f.write(f"{k}\t{out[k]}\n")
print(len(out), "entries")
