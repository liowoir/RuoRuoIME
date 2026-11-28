"""把自然輸入法 V13 的使用者資料匯入若若輸入法。

讀取 %APPDATA%\\Going13 裡的 SQLite 資料庫（先複製一份，不動原檔）：
  profile.db             個人詞庫        → user_phrases.txt
  phrase.db / uddTable   文字範本        → templates.txt
  phrase.db / LongPhrase 長句            → longphrases.txt
  symbol.db              符號表          → symbols.txt、recent_symbols.txt
  SearchTypingDataZH.db  打過的句子      → history.txt（記憶快打）
                                         → personal_lm.txt（個人用詞頻率，選字時參考）
寫入前會把 %APPDATA%\\RuoRuoIME 現有檔案備份到 backup-日期時間 資料夾。

用法: python tools/import_going.py [--user-dir 目錄]
"""
import argparse
import datetime
import os
import shutil
import sqlite3
import struct
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GOING = os.path.join(os.environ["APPDATA"], "Going13")
DICT = os.path.join(ROOT, "data", "ruoruo.dict")
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import personal_lm  # noqa: E402

# 標準（大千）排列：按鍵 → 注音
KEYMAP = dict(zip("1qaz2wsxedcrfv5tgbyhnujm8ik,9ol.0p;/-", "ㄅㄆㄇㄈㄉㄊㄋㄌㄍㄎㄏㄐㄑㄒㄓㄔㄕㄖㄗㄘㄙㄧㄨㄩㄚㄛㄜㄝㄞㄟㄠㄡㄢㄣㄤㄥㄦ"))
TONES = {"3": "ˇ", "4": "ˋ", "6": "ˊ", "7": "˙"}


def single_syllables():
    """詞庫裡所有單音節讀音，用來判斷按鍵串是不是合法注音。"""
    d = open(DICT, "rb").read()
    _, _, n, kt, _, kp, _, _ = struct.unpack_from("<4sIIIIIII", d, 0)
    out = set()
    for i in range(n):
        ko, kl, _, _ = struct.unpack_from("<IHHI", d, kt + 12 * i)
        k = d[kp + 2 * ko : kp + 2 * (ko + kl)].decode("utf-16-le")
        if "-" not in k:
            out.add(k)
    return out


def decode(tok, valid):
    if not tok:
        return None
    tone = ""
    body = tok
    if tok[-1] in TONES:
        tone, body = TONES[tok[-1]], tok[:-1]
    if not body or any(c not in KEYMAP for c in body):
        return None
    r = "".join(KEYMAP[c] for c in body) + tone
    return r if r in valid else None


def is_han(ch):
    o = ord(ch)
    return 0x3400 <= o <= 0x9FFF or 0xF900 <= o <= 0xFAFF or 0x20000 <= o <= 0x3134F


def segments(sentence, keystroke, valid):
    """把句子與按鍵對齊，回傳連續中文片段 [(讀音串, 文字)]；對不齊就回傳 None。"""
    chars = list(sentence)
    i = 0
    marks = []  # (字的位置, 讀音)
    for tok in keystroke.split(" "):
        if not tok:
            continue
        r = decode(tok, valid)
        if r and i < len(chars) and is_han(chars[i]):
            marks.append((i, r))
            i += 1
        elif "".join(chars[i : i + len(tok)]).lower() == tok.lower():
            i += len(tok)
        else:
            i += 1
    if i != len(chars):
        return None
    out, cur = [], []
    for pos, r in marks:
        if cur and pos != cur[-1][0] + 1:
            out.append(cur)
            cur = []
        cur.append((pos, r))
    if cur:
        out.append(cur)
    return [("-".join(r for _, r in seg), "".join(chars[p] for p, _ in seg)) for seg in out if len(seg) >= 2]


def write(path, text, bom=False):
    with open(path, "w", encoding="utf-8-sig" if bom else "utf-8", newline="\n") as f:
        f.write(text)


def read_lines(path):
    if not os.path.exists(path):
        return []
    with open(path, encoding="utf-8-sig") as f:
        return f.read().splitlines()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--user-dir", default=os.path.join(os.environ["APPDATA"], "RuoRuoIME"))
    args = ap.parse_args()
    dst = args.user_dir
    os.makedirs(dst, exist_ok=True)

    work = tempfile.mkdtemp(prefix="rr-going-")
    for name in ("profile.db", "phrase.db", "symbol.db", "SearchTypingDataZH.db"):
        shutil.copy2(os.path.join(GOING, name), work)
    db = lambda name: sqlite3.connect("file:" + os.path.join(work, name) + "?mode=ro", uri=True)

    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    backup = os.path.join(dst, "backup-" + stamp)
    os.makedirs(backup)
    for f in os.listdir(dst):
        p = os.path.join(dst, f)
        if os.path.isfile(p):
            shutil.copy2(p, backup)
    print("已備份原有資料到", backup)

    # ---- 個人詞庫
    path = os.path.join(dst, "user_phrases.txt")
    lines = read_lines(path) or ["# 若若輸入法自訂詞：每行「詞 注音 注音 …」，一聲不用標，存檔後立即生效"]
    have = set(l.strip() for l in lines)
    rows = db("profile.db").execute("select pattern, keystrokes, hits, isCustom from profile order by timestamp").fetchall()
    added = 0
    new = [f"# ---- 從自然輸入法匯入（{stamp}）"]
    for text, keys, hits, custom in rows:
        if not text or not keys or (not custom and (hits or 0) < 2):
            continue
        if keys.count("-") + 1 != len(text):
            continue
        line = text + " " + keys.replace("-", " ")
        if line not in have:
            new.append(line)
            have.add(line)
            added += 1
    write(path, "\n".join(lines + new) + "\n", bom=True)
    print(f"個人詞庫：匯入 {added} 個詞")

    # ---- 文字範本
    path = os.path.join(dst, "templates.txt")
    lines = read_lines(path)
    codes = set(l.split("\t")[0] for l in lines if l and not l.startswith("#"))
    esc = lambda s: s.replace("\\", "\\\\").replace("\r\n", "\\n").replace("\r", "\\n").replace("\n", "\\n").replace("\t", " ")
    added = 0
    for code, title, text in db("phrase.db").execute("select uddkey, uddKeyTitle, uddtext from uddTable order by uddkey"):
        if code in codes:
            continue
        lines.append(f"{code}\t{esc(title)}\t{esc(text)}")
        codes.add(code)
        added += 1
    write(path, "\n".join(lines) + "\n", bom=True)
    print(f"文字範本：匯入 {added} 組")

    # ---- 長句
    path = os.path.join(dst, "longphrases.txt")
    lines = read_lines(path)
    added = 0
    for text, freq in db("phrase.db").execute("select phrase, freq from LongPhrase order by timestamp"):
        if text:
            lines.append(f"{text}\t{max(1, freq or 1)}")
            added += 1
    write(path, "\n".join(lines) + "\n")
    print(f"長句聯想：匯入 {added} 句")

    # ---- 符號表
    sym = db("symbol.db")
    cats = sym.execute("select symbolKey, symbolName from symbolCategory order by categoryOrder").fetchall()
    out = ["# 若若輸入法符號表（從自然輸入法匯入）：每行「分類<Tab>符號<Tab>符號…」"]
    recent = []
    for key, name in cats:
        syms = [s for (s,) in sym.execute("select symbol from symbolData where symbolKey=? order by symbolOrder", (key,)) if s and "\t" not in s]
        if name == "最近使用":
            recent = syms
            continue
        if syms:
            out.append(name.rstrip("*") + "\t" + "\t".join(syms))
    write(os.path.join(dst, "symbols.txt"), "\n".join(out) + "\n", bom=True)
    if recent:
        write(os.path.join(dst, "recent_symbols.txt"), "\t".join(recent))
    print(f"符號表：匯入 {len(out) - 1} 類")

    # ---- 打過的句子
    valid = single_syllables()
    rows = db("SearchTypingDataZH.db").execute(
        "select sentence, keystroke from CachedSentences order by timestamp").fetchall()
    segs = []
    for sentence, keystroke in rows:
        s = segments(sentence or "", keystroke or "", valid)
        if s:
            segs.extend(s)
    hist = [x for x in segs if x[0].count("-") >= 2][-300:]
    write(os.path.join(dst, "history.txt"), "".join(f"{k}\t{t}\n" for k, t in hist))
    print(f"打字紀錄：{len(rows)} 句，可對齊的中文片段 {len(segs)} 段，記憶快打取最新 {len(hist)} 段")

    # 個人用詞頻率：用詞庫＋剛匯入的個人詞庫切詞後計數
    extra = {}
    for line in read_lines(os.path.join(dst, "user_phrases.txt")):
        parts = line.split()
        if len(parts) >= 2 and not line.startswith("#"):
            extra.setdefault("-".join(parts[1:]), set()).add(parts[0])
    counts = personal_lm.count_words(segs, personal_lm.load_dict(DICT), extra)
    personal_lm.write_lm(os.path.join(dst, "personal_lm.txt"), counts)
    print(f"個人用詞頻率：{len(counts)} 個詞，共 {sum(counts.values())} 次")
    shutil.rmtree(work, ignore_errors=True)
    print("完成。")


if __name__ == "__main__":
    sys.exit(main())
