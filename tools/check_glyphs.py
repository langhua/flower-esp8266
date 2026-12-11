# -*- coding: utf-8 -*-
r"""校验 sketch 里字符串字面量用到的字形，是否都在指定 U8g2 字库里。

为什么需要：`u8g2_font_wqy12_t_gb2312a` 只是 GB2312 的一个子集，
写界面文案时很容易撞上缺字形 ⇒ 屏上直接空白，编译却一点问题都没有 ✗。
本项目已踩过两次（`chinese1` 缺 28 字、全角括号缺失）。

用法：
    python tools\check_glyphs.py                          # 默认查 modes 例子
    python tools\check_glyphs.py <sketch.ino> [-f <字库名>]
    python tools\check_glyphs.py <sketch.ino> -u <u8g2_fonts.c 路径>

退出码：0 = 全有；1 = 有缺字（会逐个列出 U+ 编码）。
"""
import argparse
import io
import os
import re
import sys

DEF_SKETCH = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                          "examples", "esp8266-rc522-modes", "esp8266-rc522-modes.ino")
DEF_FONT = "u8g2_font_wqy12_t_gb2312a"
DEF_FONTS_C = os.path.expanduser(r"~\Documents\Arduino\libraries\U8g2\src\clib\u8g2_fonts.c")
LINE_LIMIT = 39          # draw4() 一行的最大字节数（固件 frameLine[4][40]，含结尾 NUL）


def font_blob(name, data):
    m = re.search(r'%s\s*\[(\d+)\]\s*U8G2_FONT_SECTION\("%s"\)\s*=\s*(.*?);\s*\n' % (name, name),
                  data, re.S)
    if not m:
        sys.exit("找不到字库 %s（u8g2_fonts.c 路径对吗？）" % name)
    out = bytearray()
    for lit in re.findall(r'"((?:[^"\\]|\\.)*)"', m.group(2)):
        i = 0
        while i < len(lit):
            c = lit[i]
            if c != '\\':
                out.append(ord(c)); i += 1; continue
            i += 1
            n = lit[i]
            if n in '01234567':
                j = i
                while j < len(lit) and j < i + 3 and lit[j] in '01234567':
                    j += 1
                out.append(int(lit[i:j], 8)); i = j
            elif n == 'x':
                j = i + 1
                while j < len(lit) and lit[j] in '0123456789abcdefABCDEF':
                    j += 1
                out.append(int(lit[i + 1:j], 16)); i = j
            else:
                out.append({'n': 10, 't': 9, 'r': 13, '\\': 92, '"': 34, "'": 39}[n]); i += 1
    return bytes(out)


def make_has(b):
    def word(o):
        return (b[o] << 8) | b[o + 1]

    base = 23
    sec = base + word(21)

    def has(code):
        if code <= 255:
            i = base
            while b[i + 1] != 0:
                if b[i] == code:
                    return True
                i += b[i + 1]
            return False
        k, p = 0, sec
        while True:
            p += word(sec + 4 * k)
            enc = word(sec + 4 * k + 2)
            k += 1
            if enc >= code or enc == 0 or k > 2000:
                break
        while p + 1 < len(b):
            e = word(p)
            if e == 0:
                return False
            if e == code:
                return True
            p += b[p + 2]
        return False

    return has


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("sketch", nargs="?", default=DEF_SKETCH)
    ap.add_argument("-f", "--font", default=DEF_FONT)
    ap.add_argument("-u", "--u8g2-fonts-c", default=DEF_FONTS_C)
    a = ap.parse_args()

    # Windows 控制台默认 GBK，打 "✓/✗" 会 UnicodeEncodeError 把检查本身搞成失败退出
    try:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass

    data = io.open(a.u8g2_fonts_c, encoding="latin-1").read()
    has = make_has(font_blob(a.font, data))

    src = io.open(a.sketch, encoding="utf-8").read()
    src = re.sub(r"/\*.*?\*/", "", src, flags=re.S)
    src = re.sub(r"//[^\n]*", "", src)
    chars = sorted({ch for lit in re.findall(r'"((?:[^"\\\n]|\\.)*)"', src) for ch in lit})
    chars = [c for c in chars if not c.isascii()]

    missing = [c for c in chars if not has(ord(c))]
    print("%s ｜ 字库 %s" % (os.path.basename(a.sketch), a.font))
    print("  字面量里的非 ASCII 字符：%d 个" % len(chars))
    if missing:
        print("  ✗ 缺 %d 个字形：%s" % (len(missing), "".join(missing)))
        for c in missing:
            print("     U+%04X %s" % (ord(c), c))
        return 1
    print("  ✓ 全部有字形")

    # ── 顺带检查 draw4() 的文字行会不会超出 frameLine[] 缓冲（会被静默截断）──
    #   踩过：frameLine[4][26] 只有 25 字节，"单击=再读 双击=菜单"（27 B）被切掉了"单"
    limit = LINE_LIMIT
    too_long = []
    for m in re.finditer(r'draw4\(([^;]*?)\)\s*;', src, re.S):
        for lit in re.findall(r'"((?:[^"\\\n]|\\.)*)"', m.group(1)):
            n = len(lit.encode("utf-8"))
            if n > limit:
                too_long.append((n, lit))
    if too_long:
        print("  ✗ 有 %d 行超过 %d 字节（frameLine 会截断）：" % (len(too_long), limit))
        for n, lit in too_long:
            print("     %d B  %s" % (n, lit))
        return 1
    print("  ✓ draw4() 的文字行都没超 %d 字节" % limit)
    return 0


if __name__ == "__main__":
    sys.exit(main())
