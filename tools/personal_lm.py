"""從打過的句子統計個人用詞頻率（personal_lm.txt：讀音<Tab>詞<Tab>次數）。

每個片段用詞庫切詞：在「讀音相符、而且詞庫有這個詞」的切法裡，挑詞庫分數最高的那種，
再把切出來的每個詞計數一次。
"""
import math
import struct
from collections import Counter

def load_dict(path):
    d = open(path, "rb").read()
    _, _, n, kt, vt, kp, sp, _ = struct.unpack_from("<4sIIIIIII", d, 0)
    out = {}
    for i in range(n):
        ko, kl, vc, vs = struct.unpack_from("<IHHI", d, kt + 12 * i)
        key = d[kp + 2 * ko : kp + 2 * (ko + kl)].decode("utf-16-le")
        m = {}
        for j in range(vs, vs + vc):
            so, sl, _, sc = struct.unpack_from("<IHHf", d, vt + 12 * j)
            m[d[sp + 2 * so : sp + 2 * (so + sl)].decode("utf-16-le")] = sc
        out[key] = m
    return out


def count_words(segments, dic, extra=None, max_span=6):
    """segments: [(讀音串, 文字)]；extra: 自訂詞 {讀音: set(詞)}。回傳 Counter((讀音, 詞))。"""
    counts = Counter()
    for key, text in segments:
        syl = key.split("-")
        chars = list(text)
        n = len(syl)
        if len(chars) != n:
            continue
        best = [-math.inf] * (n + 1)
        back = [None] * (n + 1)
        best[0] = 0.0
        for i in range(n):
            if best[i] == -math.inf:
                continue
            for L in range(1, min(max_span, n - i) + 1):
                k = "-".join(syl[i : i + L])
                w = "".join(chars[i : i + L])
                sc = dic.get(k, {}).get(w)
                if sc is None and extra and w in extra.get(k, ()):
                    sc = -3.0
                if sc is None:
                    if L > 1:
                        continue
                    sc = -12.0  # 詞庫沒有這個字的這個讀音
                if best[i] + sc > best[i + L]:
                    best[i + L] = best[i] + sc
                    back[i + L] = (i, k, w)
        p = n
        while p > 0 and back[p]:
            i, k, w = back[p]
            if k in dic or (extra and k in extra):
                counts[(k, w)] += 1
            p = i
    return counts


def write_lm(path, counts, min_count=1):
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("# 若若輸入法個人用詞頻率（由打字紀錄統計）：讀音\t詞\t次數\n")
        for (k, w), c in sorted(counts.items(), key=lambda x: -x[1]):
            if c >= min_count:
                f.write(f"{k}\t{w}\t{c}\n")
