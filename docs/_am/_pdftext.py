import re
import zlib
import sys

path = r"C:\Users\rain\Documents\ImageTool\docs\_am\manual.pdf"
data = open(path, "rb").read()

# 收集所有 stream 对象并解压
texts = []
for m in re.finditer(rb"stream\r?\n", data):
    start = m.end()
    end = data.find(b"endstream", start)
    if end < 0:
        continue
    raw = data[start:end]
    for cand in (raw, raw.rstrip(b"\r\n")):
        try:
            dec = zlib.decompress(cand)
            texts.append(dec)
            break
        except Exception:
            continue

print("streams decompressed:", len(texts), file=sys.stderr)


def unescape(s):
    out = bytearray()
    i = 0
    while i < len(s):
        c = s[i]
        if c == 0x5C and i + 1 < len(s):
            n = s[i + 1]
            mp = {0x6E: 10, 0x72: 13, 0x74: 9, 0x62: 8, 0x66: 12,
                  0x28: 40, 0x29: 41, 0x5C: 92}
            if n in mp:
                out.append(mp[n]); i += 2; continue
            if 0x30 <= n <= 0x37:
                j = i + 1
                oct_s = b""
                while j < len(s) and 0x30 <= s[j] <= 0x37 and len(oct_s) < 3:
                    oct_s += bytes([s[j]]); j += 1
                out.append(int(oct_s, 8) & 0xFF); i = j; continue
            out.append(n); i += 2; continue
        out.append(c)
        i += 1
    return bytes(out)


def page_text(dec):
    parts = []
    for tm in re.finditer(rb"\[(.*?)\]\s*TJ|\((.*?)(?<!\\)\)\s*Tj|T\*|TD|Td", dec, re.S):
        if tm.group(1) is not None:
            for sm in re.finditer(rb"\((.*?)(?<!\\)\)", tm.group(1), re.S):
                parts.append(unescape(sm.group(1)))
        elif tm.group(2) is not None:
            parts.append(unescape(tm.group(2)))
        else:
            parts.append(b" ")
    return b"".join(parts)


chunks = []
for dec in texts:
    if b"BT" not in dec:
        continue
    chunks.append(page_text(dec))

all_text = b"\n".join(chunks)
try:
    s = all_text.decode("latin-1")
except Exception:
    s = all_text.decode("utf-8", "ignore")

open(r"C:\Users\rain\Documents\ImageTool\docs\_am\manual.txt", "w", encoding="utf-8").write(s)
print("chars", len(s), file=sys.stderr)
