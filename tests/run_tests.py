"""把注音句子轉成標準鍵盤按鍵，餵給 engine_cli，檢查整句選字結果。
用法: python tests/run_tests.py [out/x64]
每個測試: (注音，音節以空白分隔、一聲不標), 期望結果
"""
import os
import subprocess
import sys
import tempfile

KEYS = dict(zip("ㄅㄆㄇㄈㄉㄊㄋㄌㄍㄎㄏㄐㄑㄒㄓㄔㄕㄖㄗㄘㄙㄧㄨㄩㄚㄛㄜㄝㄞㄟㄠㄡㄢㄣㄤㄥㄦˇˋˊ˙",
                "1qaz2wsxedcrfv5tgbyhnujm8ik,9ol.0p;/-3467"))


def to_keys(bpmf):
    out = []
    for syl in bpmf.split():
        if syl in ("，", "。", "？"):
            out.append({"，": "{S,}", "。": "{S.}", "？": "{S/}"}[syl])
            continue
        out.append("".join(KEYS[c] for c in syl))
        if syl[-1] not in "ˇˋˊ˙":
            out.append(" ")
    return "".join(out)


TESTS = [
    ("ㄋㄧˇ ㄏㄠˇ", "你好"),
    ("ㄨㄛˇ ㄕˋ ㄊㄞˊ ㄨㄢ ㄖㄣˊ", "我是台灣人"),
    ("ㄐㄧㄣ ㄊㄧㄢ ㄊㄧㄢ ㄑㄧˋ ㄏㄣˇ ㄏㄠˇ", "今天天氣很好"),
    ("ㄨㄛˇ ㄇㄣ˙ ㄧˋ ㄑㄧˇ ㄑㄩˋ ㄔ ㄈㄢˋ", "我們一起去吃飯"),
    ("ㄓㄜˋ ㄍㄜ˙ ㄕㄨ ㄖㄨˋ ㄈㄚˇ ㄧㄡˇ ㄏㄣˇ ㄉㄨㄛ ㄨㄣˋ ㄊㄧˊ", "這個輸入法有很多問題"),
    ("ㄨㄛˇ ㄐㄩㄝˊ ㄉㄜ˙ ㄊㄚ ㄆㄠˇ ㄉㄜ˙ ㄏㄣˇ ㄎㄨㄞˋ", "我覺得他跑得很快"),
    ("ㄉㄧㄢˋ ㄋㄠˇ ㄒㄧˋ ㄊㄨㄥˇ ㄅㄧㄢˋ ㄇㄢˋ", "電腦系統變慢"),
    ("ㄖㄨㄛˋ ㄖㄨㄛˋ ㄕㄨ ㄖㄨˋ ㄈㄚˇ", "若若輸入法"),
    ("ㄗˋ ㄖㄢˊ ㄕㄨ ㄖㄨˋ ㄈㄚˇ", "自然輸入法"),
    ("ㄏㄨㄢ ㄧㄥˊ ㄍㄨㄤ ㄌㄧㄣˊ ，", "歡迎光臨，"),
    ("ㄊㄚ ㄗㄞˋ ㄐㄧㄚ ㄌㄧˇ ㄎㄢˋ ㄉㄧㄢˋ ㄕˋ", "他在家裡看電視"),
    ("ㄒㄧㄚˋ ㄩˇ ㄌㄜ˙ ， ㄐㄧˋ ㄉㄜˊ ㄉㄞˋ ㄙㄢˇ 。", "下雨了，記得帶傘。"),
]


def main():
    outdir = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..", "out", "x64")
    exe = os.path.join(outdir, "engine_cli.exe")
    userdir = tempfile.mkdtemp(prefix="rr-test-")
    lines = []
    for bpmf, _ in TESTS:
        lines += [to_keys(bpmf), "#reset"]
    r = subprocess.run([exe, os.path.join(outdir, "ruoruo.dict"), userdir], input="\n".join(lines) + "\n",
                       capture_output=True, encoding="utf-8")
    results = r.stdout.splitlines()
    ok = 0
    for (bpmf, want), line in zip(TESTS, results):
        got = line.split("組字[", 1)[1].split("]", 1)[0].replace("|", "")
        mark = "OK " if got == want else "NG "
        ok += got == want
        print(mark, want, "=>", got, line.rsplit(" ", 1)[-1])
    print(f"{ok}/{len(TESTS)} passed")
    return 0 if ok == len(TESTS) else 1


if __name__ == "__main__":
    sys.exit(main())
