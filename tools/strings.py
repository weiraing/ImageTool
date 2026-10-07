#!/usr/bin/env python3
# -*- coding: utf-8 -*-
r"""resources/strings/ —— 界面文案的唯一清单（一门语言一个 Qt 翻译源文件 .ts）。

    resources/strings/
      README.md              格式规则与改文案流程
      imtool_<语言代号>.ts    XML；<source> 是界面上的中文原文，<translation> 是译文

.ts 就是 Qt 自己的翻译源格式，所以它既是清单、又是译文表、还是 lrelease 的直接输入，
中间没有别的表示（不再有 ini，也不再有「生成 .ts」这一步）。

为什么用它而不是自造格式：**<location filename="…" line="…"/> 指向源码位置**，
Qt Linguist（以及 CLion / IDEA 的 Qt Language Support）双击词条就能跳过去，
改完文案跑一次 sync，位置跟着刷新 —— 这是自造 ini 给不了的。

为什么键还是中文原文：<source> 必须和代码里 tr("…") 的原文逐字相同，Qt 靠它查表。
自造 id 只会多出一层「id ↔ 原文」映射，改文案要两边同步，漏一边就显示旧词。

动作：
    python tools/strings.py sync     扫源码 → 就地更新 .ts（新词条入位、位置刷新、失效删除）
    python tools/strings.py check    门禁：清单与源码是否一致（非 0 退出即不通过）
    python tools/strings.py report   docs/_strings_report.txt（分区统计 + 未译 + 漏网中文）
    python tools/strings.py new-locale <代号>   按当前源码开一门新语言（全部待译）

约定：
  · 只改 <translation> 里的文字，别改 <source> —— 改了就和代码对不上，等于丢一条；
  · 没译的条目是 <translation type="unfinished"></translation>，界面上显示中文原文；
    填了译文就把 type="unfinished" 去掉，否则 Linguist 里它一直算「未译完」；
  · 词条的**先后顺序 sync 不动**（新词条追加在所属上下文末尾），所以手工排的顺序能留住；
  · 界面上加新文字：代码里照常写 tr("中文")，然后跑 sync。
"""
import io
import os
import re
import sys
import xml.etree.ElementTree as ET

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC_DIR = "src"
STR_DIR = "resources/strings"
TS_PREFIX = "imtool_"     # .ts 的文件名前缀 = .qm 的文件名前缀，运行时按它扫 i18n/
TS_MAX_LOC = 6            # 一条最多记几个源码位置：同一句原文常出现七八次，全记只撑肥文件
BASE_LOCALE = "en"        # new-locale 报「还剩多少条待译」时拿它当参照

# 清单里的模块分块顺序与小标题。模块名来自源码路径（module_of），
# 不在表里的模块会被追加到末尾，不会丢词条。
MODULES = [
    ("common", u"公共控件与外壳"),
    ("core", u"核心（图片 IO / 落盘目录）"),
    ("compress", u"批量压缩"),
    ("docclean", u"文档漂白矫正"),
    ("hwsim", u"手写模拟"),
    ("idphoto", u"证件照制作"),
    ("mosaic", u"马赛克拼图"),
]
MODULE_ORDER = {m: i for i, (m, _t) in enumerate(MODULES)}
MODULE_TITLE = dict(MODULES)

CJK = re.compile(u"[\u3400-\u4dbf\u4e00-\u9fff\u3000-\u303f\uff00-\uffef]")

# 可翻译调用：tr() / X::tr() / QCoreApplication::translate("Ctx", 原文) / QT_*_NOOP
RE_TR = re.compile(r'(?<![\w.])(?:(\w+)::)?tr\s*\(\s*')
RE_TRANSLATE = re.compile(r'(?<![\w.])(?:\w+::)*translate\s*\(\s*')
RE_NOOP_TR = re.compile(r'\bQT_TR_NOOP\s*\(\s*')
RE_NOOP_CTX = re.compile(r'\bQT_TRANSLATE_NOOP\s*\(\s*')
RE_IDENT_ARG = re.compile(r'(\w+)\s*,\s*')
RE_MEMBER = re.compile(r'\b([A-Za-z_]\w*)::([A-Za-z_~]\w*)\s*\(')
RE_FREE = re.compile(r'^[A-Za-z_][^\n;{}()]*\b([A-Za-z_]\w*)\s*\(', re.M)
RE_CLASS = re.compile(r'\b(?:class|struct)\s+([A-Za-z_]\w*)')
# 行首这些名字后面跟括号是控制流/宏，不是函数定义
NOT_A_FUNCTION = frozenset("""
    if for while switch case do else return throw sizeof new delete namespace using
    typedef static_assert struct enum class public private protected signals slots
    emit Q_UNUSED Q_DECLARE_FLAGS Q_DECLARE_OPERATORS connect tr translate
""".split())
RE_LIT = re.compile(r'"((?:[^"\\\n]|\\.)*)"')
RE_LIT_HEAD = re.compile(r'(?:u8|U8|u|U|L)?"')


def skip_ws(s, i):
    while i < len(s) and s[i] in " \t\r\n":
        i += 1
    return i


def out(u):
    """Windows 控制台默认 GBK，直接 print 中文会抛 UnicodeEncodeError。"""
    sys.stdout.write(u)
    sys.stdout.flush()


# ---------------------------------------------------------------- 词法：打码 + 字面量

ESC = {"n": "\n", "t": "\t", "r": "\r", "b": "\b", "f": "\f", "v": "\v",
       "0": "\0", "a": "\a", '"': '"', "'": "'", "\\": "\\"}


def unescape(s):
    if "\\" not in s:
        return s
    res, i, n = [], 0, len(s)
    while i < n:
        c = s[i]
        if c != "\\":
            res.append(c)
            i += 1
            continue
        i += 1
        if i >= n:
            break
        d = s[i]
        if d == "x":
            j = i + 1
            while j < n and s[j] in "0123456789abcdefABCDEF":
                j += 1
            res.append(chr(int(s[i + 1:j], 16)) if j > i + 1 else "")
            i = j
            continue
        if d in "01234567":
            j, val = i, 0
            while j < n and j - i < 3 and s[j] in "01234567":
                val = val * 8 + int(s[j], 8)
                j += 1
            res.append(chr(val))
            i = j
            continue
        if d in "uU":
            width = 4 if d == "u" else 8
            code = s[i + 1:i + 1 + width]
            if len(code) == width and all(c in "0123456789abcdefABCDEF" for c in code):
                res.append(chr(int(code, 16)))
                i += 1 + width
                continue
        res.append(ESC.get(d, d))
        i += 1
    return "".join(res)


def lex(text):
    """一遍扫描：注释与字符串体打码（长度不变），同时收下所有字面量。

    打码让结构正则（找 Class::method、找 tr()）不被注释和字符串里的假象干扰；
    引号本身保留，好把 tr("A" "B") 这种相邻字面量接起来。
    """
    masked = list(text)
    lits = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c == "/" and text[i + 1:i + 2] == "/":
            j = text.find("\n", i)
            j = n if j < 0 else j
            blank(masked, text, i, j)
            i = j
            continue
        if c == "/" and text[i + 1:i + 2] == "*":
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            blank(masked, text, i, j)
            i = j
            continue
        if c == "'":
            j = text.find("'", i + 1)
            if 0 <= j < n and "\n" not in text[i:j] and text[i + 1:j] != "\\":
                blank(masked, text, i, j + 1)
                i = j + 1
                continue
        if c == '"':
            m = RE_LIT.match(text, i)
            if not m:
                masked[i] = " "
                i += 1
                continue
            blank(masked, text, i + 1, m.end() - 1)
            lits.append((i, m.end(), unescape(m.group(1))))
            i = m.end()
            continue
        i += 1
    return "".join(masked), lits


def blank(masked, text, i, j):
    for k in range(i, j):
        if text[k] != "\n":          # 保住行号
            masked[k] = " "


def merge_lits(masked, lits):
    """相邻字面量拼接：tr("A" "B") 是一条 "AB"，不是两条。"""
    runs, cur = [], None
    for start, stop, val in sorted(lits):
        if cur is not None and not masked[cur[1]:start].strip():
            cur = (cur[0], stop, cur[2] + val)
        else:
            if cur:
                runs.append(cur)
            cur = (start, stop, val)
    if cur:
        runs.append(cur)
    return runs


# ---------------------------------------------------------------- 结构：函数体范围

def function_spans(masked):
    """函数体范围：[(起点, 终点, Class, method)]，自由函数的 Class 记空串。

    两条线各扫一遍再合并：成员函数定义认 `Class::method(`，算法层那批 `lenUnitName(`
    之类是 namespace 里的自由函数，只有行首的函数名可用。分区规则靠方法名，
    所以两类都得认，否则算法层的下拉条目名会被丢进兜底区。

    `Class::tr(…)` 这类调用长得和函数定义一模一样，但函数名不可能是 tr/translate，
    排掉它们，否则每条词条都会被判成「待在 tr() 体内」而丢掉外围方法信息。
    """
    spans = []
    for m in RE_MEMBER.finditer(masked):
        span = body_span(masked, m.end() - 1)
        if span and m.group(2) not in ("tr", "translate"):
            spans.append((m.start(), span, m.group(1), m.group(2)))
    taken = {stop for _s, stop, _c, _n in spans}
    for m in RE_FREE.finditer(masked):
        if m.group(1) in NOT_A_FUNCTION:
            continue
        span = body_span(masked, m.end() - 1)
        if span and span not in taken:      # 同一个函数已被成员函数线认出来了
            spans.append((m.start(), span, "", m.group(1)))
    return spans


def body_span(masked, paren_open):
    """从参数表左括号走到函数体右花括号；不是定义则返回 None。"""
    end = match_paren(masked, paren_open)
    if end < 0:
        return None
    n = len(masked)
    brace = next((k for k in range(end, min(end + 400, n)) if masked[k] in "{;"), -1)
    if brace < 0 or masked[brace] != "{":
        return None
    return match_brace(masked, brace)


def match_paren(s, i):
    depth = 0
    while i < len(s):
        if s[i] == "(":
            depth += 1
        elif s[i] == ")":
            depth -= 1
            if depth == 0:
                return i
        i += 1
    return -1


def match_brace(s, i):
    depth = 0
    while i < len(s):
        if s[i] == "{":
            depth += 1
        elif s[i] == "}":
            depth -= 1
            if depth == 0:
                return i
        i += 1
    return -1


def module_of(path):
    m = re.match(r"src/features/(\w+)/", path)
    if m:
        return m.group(1)
    return "core" if path.startswith("src/core/") else "common"


def module_rank(module):
    """分块在清单里的先后：表里的按表，表外的排到最后并按名字稳定排序。"""
    return (MODULE_ORDER.get(module, len(MODULES) + 1), module)


# ---------------------------------------------------------------- 扫描

def scan_all():
    entries = []
    for path in source_files():
        entries.extend(scan_file(FileView(path)))
    return entries


def source_files():
    found = []
    for dp, dn, fn in os.walk(os.path.join(ROOT, SRC_DIR)):
        dn[:] = [d for d in dn if d not in ("build", "_bak")]
        for f in fn:
            if f.endswith((".cpp", ".h")):
                found.append(os.path.relpath(os.path.join(dp, f), ROOT).replace("\\", "/"))
    return sorted(found)


def read(path):
    return io.open(os.path.join(ROOT, path), encoding="utf-8", errors="replace").read()


class FileView(object):
    """一份源文件的扫描视图：打码文本 + 字面量 + 函数体范围 + 可翻译调用。"""

    def __init__(self, path):
        self.path = path
        self.text = read(path)
        self.masked, self.lits = lex(self.text)
        self.runs = {r[0]: r for r in merge_lits(self.masked, self.lits)}
        self.spans = function_spans(self.masked)
        self.classes = [(m.start(), m.group(1)) for m in RE_CLASS.finditer(self.masked)]

    def line_of(self, pos):
        return self.text.count("\n", 0, pos) + 1

    def literal(self, pos):
        """→ (值, 首引号下标, 字面量之后) ；该位置不是字面量则值为 None。"""
        j = skip_ws(self.masked, pos)
        m = RE_LIT_HEAD.match(self.masked, j)
        if not m:
            return None, None, None
        run = self.runs.get(m.end() - 1)
        if not run:
            return None, m.end() - 1, None
        return run[2], run[0], run[1]

    def scope(self, pos, explicit):
        """→ (上下文, 外围方法名)。tr() 的 Qt 上下文就是它所在成员函数的类名。

        写成 `Foo::tr(…)` 时上下文已经给定，但方法名还得从所在函数体捞 ——
        分区规则靠方法名，不能因为调用带了类名前缀就丢掉。
        """
        best, cls, method = None, None, ""
        for start, stop, name_cls, name in self.spans:
            if start < pos < stop:
                width = stop - start
                if best is None or width < best:
                    best, cls, method = width, name_cls, name
        if explicit:
            return explicit, method
        if cls:
            return cls, method
        inside = [c for p, c in self.classes if p < pos]
        return (inside[-1] if inside else os.path.basename(self.path).split(".")[0]), method

    def calls(self):
        """→ [(调用下标, 原文首引号下标, 显式上下文或 None, 原文)]

        两种写法：tr("原文") / QT_TR_NOOP("原文") 的上下文靠所在类推断；
        translate("上下文", "原文") / QT_TRANSLATE_NOOP("上下文", "原文") 写在第一个参数里。
        """
        got = []
        for rx, dual in ((RE_TR, False), (RE_NOOP_TR, False),
                         (RE_TRANSLATE, True), (RE_NOOP_CTX, True)):
            for m in rx.finditer(self.masked):
                if not dual:
                    val, start, _ = self.literal(m.end())
                    if val is None:
                        continue
                    got.append((m.start(), start, m.group(1) if rx is RE_TR else None, val))
                    continue
                ctx, _, after = self.literal(m.end())
                if ctx is None:
                    im = RE_IDENT_ARG.match(self.masked, skip_ws(self.masked, m.end()))
                    if not im:
                        continue
                    ctx, after = im.group(1), im.end()      # 标识符写法：逗号已被吃掉
                else:
                    comma = self.masked.find(",", after)
                    if comma < 0:
                        continue
                    after = comma + 1
                val, start, _ = self.literal(after)
                if val is None:
                    continue
                got.append((m.start(), start, ctx, val))
        return sorted(got)


def scan_file(view):
    res = []
    for pos, start, ctx, val in view.calls():
        if not val.strip():
            continue
        ctx, method = view.scope(pos, ctx)
        res.append({"ctx": ctx, "src": val, "file": view.path, "method": method,
                    "line": view.line_of(pos), "module": module_of(view.path)})
    return res


def unique(entries):
    """同一 (上下文, 原文) 只算一条词条，但保留全部出现位置。"""
    got = {}
    for e in entries:
        got.setdefault((e["ctx"], e["src"]), []).append(e)
    return got


# ---------------------------------------------------------------- 清单文件（Qt .ts）

def show(s):
    """把原文打成一行，供命令行输出用（.ts 里是真换行，终端上得看得见边界）。"""
    return s.replace("\\", "\\\\").replace("\n", "\\n").replace("\r", "")


def xml_escape(s):
    return s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


def xml_attr(s):
    return xml_escape(s).replace('"', "&quot;")


def ts_path(locale):
    return u"%s/%s%s.ts" % (STR_DIR, TS_PREFIX, locale)


def locale_codes():
    base = os.path.join(ROOT, STR_DIR)
    if not os.path.isdir(base):
        return []
    got = []
    for f in os.listdir(base):
        if f.startswith(TS_PREFIX) and f.endswith(".ts"):
            code = f[len(TS_PREFIX):-3]
            if code and not code.startswith(("_", ".")):
                got.append(code)
    return sorted(got)


class TsFile(object):
    """一份 .ts 读进来的三样东西，sync 靠它们做到「只动该动的」。

    ctx_order    上下文名的先后（旧文件里什么样，sync 后就还是什么样）
    msg_order    {上下文: [原文…]}，同理
    table        {(上下文, 原文): {"tr": 译文, "un": 是否 unfinished, "note": 译者备注}}

    用 XML 解析而不是按行处理：Linguist 存盘时会把整个文件重排（缩进、属性顺序、
    换行位置都不保证和我们写的一致），按行匹配的文件第二次打开就废了。
    """

    def __init__(self, relpath):
        self.ctx_order = []
        self.msg_order = {}
        self.table = {}
        full = os.path.join(ROOT, relpath)
        if not os.path.exists(full):
            return
        root = ET.parse(full).getroot()
        for cnode in root.findall("context"):
            ctx = (cnode.findtext("name") or "").strip()
            if not ctx or ctx in self.msg_order:
                continue
            self.ctx_order.append(ctx)
            srcs = []
            for mnode in cnode.findall("message"):
                src = mnode.findtext("source")
                if src is None:
                    continue
                tnode = mnode.find("translation")
                self.table[(ctx, src)] = {
                    "tr": (tnode.text or "") if tnode is not None else "",
                    "un": tnode is not None and "unfinished" in (tnode.get("type") or ""),
                    "note": (mnode.findtext("translatorcomment") or "").strip(),
                }
                srcs.append(src)
            self.msg_order[ctx] = srcs

    def filled(self):
        return sum(1 for v in self.table.values() if v["tr"] and not v["un"])


def write_ts(relpath, locale, entries, plan, table, banner):
    """按 plan（[(上下文, [原文…])…]，顺序照旧文件）整份重写 .ts。

    位置每次重扫，所以点了跳转不会跳到八百年前的行号；译文和译者备注从 table 里搬。
    """
    # <location> 相对 .ts 自己存：清单在 STR_DIR 下，源码相对它就是 ../../src/…
    up = "../" * (STR_DIR.count("/") + 1)
    body = [u'<?xml version="1.0" encoding="utf-8"?>',
            u'<!DOCTYPE TS>',
            u'<TS version="2.1" language="%s">' % locale]
    body += [u"<!-- %s -->" % show(banner)]
    for ctx, srcs in plan:
        body.append(u"<context>")
        body.append(u"    <name>%s</name>" % xml_escape(ctx))
        for src in srcs:
            sites = entries[(ctx, src)]
            rec = table.get((ctx, src), {})
            tr = rec.get("tr", "")
            body.append(u"    <message>")
            for s in sites[:TS_MAX_LOC]:
                body.append(u'        <location filename="%s%s" line="%d"/>'
                            % (up, xml_attr(s["file"]), s["line"]))
            if rec.get("note"):
                body.append(u"        <translatorcomment>%s</translatorcomment>"
                            % xml_escape(rec["note"]))
            body.append(u"        <source>%s</source>" % xml_escape(src))
            # 空译文必须带 type="unfinished"：不带的话 lrelease 会真编出一个空串，
            # 界面上就是一块空白，而不是回落到中文原文。
            if tr and not rec.get("un"):
                body.append(u"        <translation>%s</translation>" % xml_escape(tr))
            elif tr:
                body.append(u'        <translation type="unfinished">%s</translation>'
                            % xml_escape(tr))
            else:
                body.append(u'        <translation type="unfinished"></translation>')
            body.append(u"    </message>")
        body.append(u"</context>")
    body.append(u"</TS>")
    dst = os.path.join(ROOT, relpath)
    if not os.path.isdir(os.path.dirname(dst)):
        os.makedirs(os.path.dirname(dst))
    io.open(dst, "w", encoding="utf-8", newline="").write(u"\n".join(body) + u"\n")


def plan_of(entries, old):
    """旧文件里的先后一律不动，新词条追加在所属上下文末尾、新上下文追加在文件末尾。

    译文表是逐条人肉填出来的，重排一次就得从头核对一遍，所以 sync 只保证「不漏不重复」，
    顺序交给文件本身。全新文件没有旧顺序可依，这时按「模块 → 上下文 → 源码位置」排。
    """
    by_ctx = {}
    for (ctx, src), sites in entries.items():
        by_ctx.setdefault(ctx, []).append(src)

    def rank(ctx):
        mod = entries[(ctx, by_ctx[ctx][0])][0]["module"]
        return (module_rank(mod), ctx)

    def src_rank(ctx, src):
        s = entries[(ctx, src)][0]
        return (s["file"], s["line"])

    names = [c for c in old.ctx_order if c in by_ctx]
    names += sorted((c for c in by_ctx if c not in names), key=rank)
    plan = []
    for ctx in names:
        keep = [s for s in old.msg_order.get(ctx, []) if s in by_ctx[ctx]]
        rest = sorted((s for s in by_ctx[ctx] if s not in keep), key=lambda s: src_rank(ctx, s))
        plan.append((ctx, keep + rest))
    return plan


BANNER = (u"界面文案清单：键 = <source> 里的中文原文（别改），译文填在 <translation>。"
          u"增删词条跑 python tools/strings.py sync，规则见 resources/strings/README.md")


def load_locale(locale):
    """→ TsFile（文件不存在时是个空的）"""
    return TsFile(ts_path(locale))
# ---------------------------------------------------------------- sync

def count_filled(entries, table):
    return sum(1 for k in entries if k in table and table[k]["tr"] and not table[k]["un"])


def do_sync(argv):
    entries = unique(scan_all())
    locales = locale_codes() or [BASE_LOCALE]
    for locale in locales:
        old = load_locale(locale)
        have = set(old.table)
        new = sorted(set(entries) - have)
        dead = sorted(have - set(entries))
        write_ts(ts_path(locale), locale, entries, plan_of(entries, old), old.table, BANNER)
        out(u"%s：源码 %d 条（占清单 %d 段）/ 新增 %d / 失效删除 %d / 已译 %d\n"
            % (locale, len(entries), len(set(c for c, _s in entries)),
               len(new), len(dead), count_filled(entries, old.table)))
        for ctx, src in dead[:10]:
            out(u"  已删（源码里找不到了）[%s] %s\n" % (ctx, show(src)[:70]))
    return 0
# ---------------------------------------------------------------- check / report

def hardcoded_cjk(traced):
    """没走 tr()/translate() 的中文字面量 —— 翻译拿不到它们。

    traced 传 scan_all() 的扁平列表。
    """
    covered = set(e["src"] for e in traced)
    gaps = []
    for path in source_files():
        view = FileView(path)
        used = {start for _pos, start, _ctx, _val in view.calls()}
        for start, _stop, val in merge_lits(view.masked, view.lits):
            if not CJK.search(val) or val.strip() in covered or start in used:
                continue
            gaps.append((path, view.line_of(start), val))
    return gaps


def do_check(argv):
    traced = scan_all()
    entries = unique(traced)
    locales = locale_codes()
    if not locales:
        out(u"resources/strings/ 下没有语言清单\n")
        return 1
    bad = 0
    for locale in locales:
        ts = load_locale(locale)
        have = set(ts.table)
        missing = sorted(set(entries) - have)
        dead = sorted(have - set(entries))
        if missing or dead:
            bad = 1
        out(u"%s：源码 %d / 清单 %d / 缺 %d / 失效 %d / 未译 %d\n"
            % (locale, len(entries), len(have), len(missing), len(dead),
               len(entries) - count_filled(entries, ts.table)))
        for ctx, src in missing[:10]:
            out(u"  缺条目 [%s] %s\n" % (ctx, show(src)[:70]))
        for ctx, src in dead[:10]:
            out(u"  已失效 [%s] %s\n" % (ctx, show(src)[:70]))
    gaps = hardcoded_cjk(traced)
    out(u"没走 tr() 的中文字面量 %d 处（明细见 report，不阻塞构建）\n" % len(gaps))
    if bad:
        out(u"不通过：跑 python tools/strings.py sync\n")
    return bad


def do_report(argv):
    traced = scan_all()
    entries = unique(traced)
    lines = [u"源码词条 %d 条\n\n按模块（词条所在源码路径 src/features/<模块>/ 或 src/core/）\n"
             % len(entries)]
    buckets = {}
    for e in entries.values():
        buckets.setdefault(e[0]["module"], []).append(e[0])
    for mod in sorted(buckets, key=module_rank):
        lines.append(u"  %-10s %4d 条\n" % (mod, len(buckets[mod])))
    lines.append(u"\n按 Qt 上下文（= .ts 里一个 <context>，跳转看的就是它）\n")
    ctxs = {}
    for (ctx, _src), sites in entries.items():
        ctxs[(sites[0]["module"], ctx)] = ctxs.get((sites[0]["module"], ctx), 0) + 1
    for (mod, c), n in sorted(ctxs.items(), key=lambda x: (module_rank(x[0][0]), -x[1], x[0][1])):
        lines.append(u"  %-10s %-24s %4d\n" % (mod, c, n))
    gaps = hardcoded_cjk(traced)
    lines.append(u"\n没走 tr() 的中文字面量 %d 处\n" % len(gaps))
    cur = None
    for path, ln, val in gaps:
        if path != cur:
            lines.append(u"== %s\n" % path)
            cur = path
        lines.append(u"  L%-5d %s\n" % (ln, show(val)[:110]))
    for locale in locale_codes():
        ts = load_locale(locale)
        filled = count_filled(entries, ts.table)
        lines.append(u"\n%s：%s，%d 条，已译 %d，未译 %d\n"
                     % (locale, ts_path(locale), len(entries), filled, len(entries) - filled))
        orphan = len(set(ts.table) - set(entries))
        if orphan:
            lines.append(u"  ⚠ 清单里有 %d 条源码已不存在的词条（跑 sync 会删掉）\n" % orphan)
    dst = os.path.join(ROOT, "docs", "_strings_report.txt")
    io.open(dst, "w", encoding="utf-8", newline="").write(u"".join(lines))
    out(u"report -> docs/_strings_report.txt\n")
    return 0


def do_new_locale(argv):
    code = argv[0] if argv else None
    if not code:
        out(u"用法：strings.py new-locale <语言代号>\n")
        return 1
    rel = ts_path(code)
    if os.path.exists(os.path.join(ROOT, rel)):
        out(u"%s 已存在\n" % rel)
        return 1
    # 直接从源码扫出来写：新语言没有「旧顺序」可保，就按模块 → 上下文 → 源码位置排。
    entries = unique(scan_all())
    write_ts(rel, code, entries, plan_of(entries, TsFile(rel)), {}, BANNER)
    out(u"%s：%d 条待译\n" % (rel, len(entries)))
    return 0
def main():
    os.chdir(ROOT)
    try:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass
    argv = sys.argv[1:]
    cmd = argv[0] if argv else "check"
    fn = {"sync": do_sync, "check": do_check, "report": do_report,
          "new-locale": do_new_locale}.get(cmd)
    if not fn:
        out(__doc__)
        return 2
    return fn(argv[1:]) or 0


if __name__ == "__main__":
    sys.exit(main())
