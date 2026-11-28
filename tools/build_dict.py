"""若若輸入法詞庫建置：合併小麥注音 (McBopomofo, MIT) 與新酷音 (libchewing-data, LGPL) 詞庫。

輸出 data/ruoruo.dict（二進位、可直接 memory-map），格式見 src/engine/Dictionary.h。
用法: python tools/build_dict.py
"""
import math
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RAW = os.path.join(ROOT, "data", "raw")
OUT = os.path.join(ROOT, "data", "ruoruo.dict")

FLOOR = -9.0          # 只有讀音、完全沒頻率的罕用字
SINGLE_SRC_PENALTY = 0.3
HETERO_PENALTY = 0.69  # 小麥注音破音字第二讀音打五折


def read_lines(path):
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.rstrip("\n")
            if line and not line.startswith("#"):
                yield line


def is_bpmf_reading(r):
    return all(("ㄅ" <= ch <= "ㄯ") or ch in "ˊˇˋ˙" for ch in r)


def main():
    # ---------- 小麥注音 ----------
    mb = os.path.join(RAW, "mcbpmf")
    occ = {}
    for line in read_lines(os.path.join(mb, "phrase.occ")):
        p = line.split()
        if len(p) >= 2:
            occ[p[0]] = int(p[1])
    n_m = sum(occ.values())

    hetero = [{}, {}, {}]
    for i in range(3):
        for line in read_lines(os.path.join(mb, f"heterophony{i + 1}.list")):
            p = line.split()
            if len(p) >= 2:
                hetero[i][p[0]] = p[1]

    readings = {}  # phrase -> [reading,...]  (reading 以 '-' 串接音節)
    for line in read_lines(os.path.join(mb, "BPMFBase.txt")):
        p = line.split()
        if len(p) >= 2 and is_bpmf_reading(p[1]):
            readings.setdefault(p[0], []).append(p[1])
    for line in read_lines(os.path.join(mb, "BPMFMappings.txt")):
        p = line.split()
        if len(p) >= 2 and all(is_bpmf_reading(x) for x in p[1:]):
            readings.setdefault(p[0], []).append("-".join(p[1:]))

    mscore = {}  # (phrase, reading) -> log10 prob
    for phrase, rs in readings.items():
        c = occ.get(phrase)
        base = math.log10((c + 1) / n_m) if c else None
        for r in dict.fromkeys(rs):
            if base is None:
                continue
            s = base
            if len(phrase) == 1 and len(rs) > 1 and phrase in hetero[0]:
                if hetero[0][phrase] == r:
                    s = base
                elif hetero[1].get(phrase) == r:
                    s = base - HETERO_PENALTY
                elif hetero[2].get(phrase) == r:
                    s = base - 2 * HETERO_PENALTY
                else:
                    s = min(base, -6.8)
            mscore[(phrase, r)] = s

    # ---------- 新酷音 ----------
    ch = os.path.join(RAW, "chewing")
    cfreq = {}
    for name in ("tsi.csv", "word.csv"):
        for line in read_lines(os.path.join(ch, name)):
            p = line.split(",")
            if len(p) < 3:
                continue
            phrase, f, r = p[0], int(p[1]), p[2].split()
            if not r or not all(is_bpmf_reading(x) for x in r) or len(r) != len(phrase):
                continue
            key = (phrase, "-".join(r))
            cfreq[key] = max(cfreq.get(key, 0), f)
    n_c = sum(cfreq.values())

    # ---------- 合併 ----------
    allkeys = set(mscore) | set(cfreq)
    for phrase, rs in readings.items():  # 沒有頻率的罕用字也要能打
        for r in rs:
            allkeys.add((phrase, r))

    merged = {}
    for k in allkeys:
        phrase, r = k
        if len(phrase) != r.count("-") + 1:
            continue
        m = mscore.get(k)
        c = math.log10((cfreq[k] + 1) / n_c) if cfreq.get(k) else None
        if m is not None and c is not None:
            s = (m + c) / 2
        elif m is not None:
            s = m - SINGLE_SRC_PENALTY
        elif c is not None:
            s = c - SINGLE_SRC_PENALTY
        else:
            s = FLOOR
        merged.setdefault(r, []).append((s, phrase))

    write_dict(merged)


def write_dict(merged):
    """Header: magic 'RRIM', version, keyCount, keyTableOff, valTableOff, keyPoolOff, strPoolOff
    KeyRec (12B): u32 keyOff(wchar), u16 keyLen, u16 valCount, u32 valStart
    ValRec (12B): u32 strOff(wchar), u16 strLen, u16 0, f32 score  —— 依分數由高到低
    key 依 UTF-16 code unit 字典序排序，C++ 端用 wcsncmp 二分搜尋。"""
    keys = sorted(merged)  # 注音與聲調都在 BMP，Python 字串序 = UTF-16 code unit 序
    keypool, strpool = [], []
    kpos = spos = 0
    keyrecs, valrecs = [], []
    strindex = {}
    for k in keys:
        ku = k.encode("utf-16-le")
        keypool.append(ku)
        vals = sorted(merged[k], key=lambda x: -x[0])
        keyrecs.append(struct.pack("<IHHI", kpos, len(ku) // 2, len(vals), len(valrecs)))
        kpos += len(ku) // 2
        for s, phrase in vals:
            pu = phrase.encode("utf-16-le")
            if phrase not in strindex:
                strindex[phrase] = spos
                strpool.append(pu)
                spos += len(pu) // 2
            valrecs.append(struct.pack("<IHHf", strindex[phrase], len(pu) // 2, 0, s))
    header_size = 32
    kt = header_size
    vt = kt + 12 * len(keyrecs)
    kp = vt + 12 * len(valrecs)
    sp = kp + 2 * kpos
    with open(OUT, "wb") as f:
        f.write(b"RRIM" + struct.pack("<IIIIIII", 1, len(keyrecs), kt, vt, kp, sp, 0))
        f.write(b"".join(keyrecs))
        f.write(b"".join(valrecs))
        f.write(b"".join(keypool))
        f.write(b"".join(strpool))
    print(f"keys={len(keyrecs)} values={len(valrecs)} size={os.path.getsize(OUT) / 1e6:.1f}MB -> {OUT}")


if __name__ == "__main__":
    sys.exit(main())
