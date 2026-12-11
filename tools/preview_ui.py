# -*- coding: utf-8 -*-
r"""把 U8g2 的字库位图渲染成本地 PNG，用来在**不烧板子**的情况下看界面排版。

为什么要它：这次调 OLED 界面全靠"烧进去→用户拍视频→我抽帧"，一轮要十几分钟，
而且看不清是"字高不一致"还是"整页没刷上"。有了预览器，排版/字库变体先在本地定，
烧录只为验证硬件。

做的事：
  * 解析 u8g2_fonts.c 里的字库 blob（U8g2 字库格式：23 字节头 + 变长 RLE 位图）
  * 按 U8g2 的规则还原字形（advance / x / y / 位图）
  * 用和 sketch 一样的坐标画菜单与四行页，输出 128x64（放大 4 倍）的 PNG

用法：
    python tools\preview_ui.py                        # 生成 tools\out\*_menu.png 等
    python tools\preview_ui.py -f u8g2_font_wqy12_t_gb2312b
    python tools\preview_ui.py --pitch 14 --hint-y 63

依赖：Pillow（pip install pillow）
"""
import argparse
import io
import os
import re
import sys

try:
    from PIL import Image
except ImportError:
    sys.exit("需要 Pillow：pip install pillow")

DEF_FONTS_C = os.path.expanduser(r"~\Documents\Arduino\libraries\U8g2\src\clib\u8g2_fonts.c")
DEF_FONT = "u8g2_font_wqy12_t_gb2312a"
OUT_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "out")

W, H = 128, 64


# ── 从 u8g2_fonts.c 里抠出某个字库的字节 ────────────────────────────────────
def font_blob(name, data):
    m = re.search(r'%s\s*\[(\d+)\]\s*U8G2_FONT_SECTION\("%s"\)\s*=\s*(.*?);\s*\n' % (name, name),
                  data, re.S)
    if not m:
        sys.exit("找不到字库 %s" % name)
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


class Font:
    """U8g2 字库格式的只读解析器（字段含义见 u8g2_font.c 顶部注释）"""

    def __init__(self, b):
        self.b = b
        self.glyph_cnt = b[0]
        self.bbx_mode = b[1]
        self.bits = (b[2], b[3], b[4], b[5], b[6], b[7], b[8])   # 0,1,w,h,x,y,dx
        self.max_w = b[9]
        self.max_h = b[10]
        self.ascent_A, self.descent_g = b[13], b[14]
        self.ascent_para, self.descent_para = b[15], b[16]
        self.pos_A = (b[17] << 8) | b[18]
        self.pos_a = (b[19] << 8) | b[20]
        self.pos_uni = (b[21] << 8) | b[22]
        self.base = 23

    # ── 位读取（U8g2 是**字节内 LSB 优先**，不是 MSB！见 u8g2_font_decode_get_unsigned_bits）──
    class _Bits:
        def __init__(self, data, pos):
            self.d, self.bit = data, 0

        def get(self, n):
            v, got = 0, 0
            while got < n:
                byte = self.d[self.bit >> 3]
                avail = 8 - (self.bit & 7)
                take = n - got if n - got < avail else avail
                piece = (byte >> (self.bit & 7)) & ((1 << take) - 1)
                v |= piece << got
                got += take
                self.bit += take
            return v

        def get_signed(self, n):
            v = self.get(n) - (1 << (n - 1))       # 偏移二进制
            return v

    def _walk_ascii(self, start, code):
        i = start
        while self.b[i + 1] != 0:
            if self.b[i] == code:
                return i
            i += self.b[i + 1]
        return None

    def glyph_ptr(self, code):
        """和 u8g2_font_get_glyph_data() 完全相同的查找方式"""
        if code <= 255:
            if code >= ord('a'):
                return self._walk_ascii(self.base + self.pos_a, code)
            if code >= ord('A'):
                return self._walk_ascii(self.base + self.pos_A, code)
            return self._walk_ascii(self.base, code)
        # 非 ASCII：索引表里每条 offset 是**累加量**（见 u8g2_font_get_glyph_data：
        # font += word(entry,0) 一直累加，直到 enc >= code）
        table = self.base + self.pos_uni
        p, k = table, 0
        while k < 4000:
            p += (self.b[table + 4 * k] << 8) | self.b[table + 4 * k + 1]
            e = (self.b[table + 4 * k + 2] << 8) | self.b[table + 4 * k + 3]
            k += 1
            if e >= code or e == 0:
                break
        while p + 1 < len(self.b):
            e = (self.b[p] << 8) | self.b[p + 1]
            if e == 0:
                return None
            if e == code:
                return p
            p += self.b[p + 2]
        return None

    def glyph(self, ch):
        """返回 (w, h, x0, y0, advance, rows)。rows[y][x] = 0/1，按行从字形顶部开始。"""
        p = self.glyph_ptr(ord(ch))
        if p is None:
            return (0, 0, 0, 0, 0, [])
        # ASCII 条目是 [编码][长度][位图…] ⇒ 数据在 p+2；
        # 非 ASCII 是 [编码高][编码低][长度][位图…] ⇒ 数据在 p+3（见 u8g2_font_get_glyph_data）
        br = self._Bits(self.b[p + (2 if ord(ch) <= 255 else 3):], 0)
        w = br.get(self.bits[2])
        h = br.get(self.bits[3])
        x0 = br.get_signed(self.bits[4])
        y0 = br.get_signed(self.bits[5])
        adv = br.get_signed(self.bits[6])
        rows = [[0] * max(w, 1) for _ in range(max(h, 1))]
        if w > 0 and h > 0:
            lx = ly = 0
            total = w * h
            drawn = 0
            guard = 0
            while guard < 100000:
                guard += 1
                a = br.get(self.bits[0])
                bb = br.get(self.bits[1])
                while True:
                    for _ in range(a):                     # a 个 0
                        if drawn < total:
                            lx += 1
                            if lx >= w:
                                lx, ly = 0, ly + 1
                            drawn += 1
                    for _ in range(bb):                    # b 个 1
                        if drawn < total:
                            if ly < h and lx < w:
                                rows[ly][lx] = 1
                            lx += 1
                            if lx >= w:
                                lx, ly = 0, ly + 1
                            drawn += 1
                    if br.get(1) == 0:
                        break
                if ly >= h or drawn >= total:
                    break
        return (w, h, x0, y0, adv, rows)


class Canvas:
    def __init__(self):
        self.px = [[0] * W for _ in range(H)]

    def set(self, x, y, v=1):
        if 0 <= x < W and 0 <= y < H:
            self.px[y][x] = v

    def line(self, x0, y0, x1, y1, v=1):
        """和 u8g2_DrawLine 一样的一像素直线（Bresenham）"""
        dx, dy = abs(x1 - x0), abs(y1 - y0)
        sx = 1 if x0 < x1 else -1
        sy = 1 if y0 < y1 else -1
        err = dx - dy
        while True:
            self.set(x0, y0, v)
            if x0 == x1 and y0 == y1:
                break
            e2 = 2 * err
            if e2 > -dy:
                err -= dy
                x0 += sx
            if e2 < dx:
                err += dx
                y0 += sy

    def box(self, x, y, w, h, v=1):
        for yy in range(y, y + h):
            for xx in range(x, x + w):
                self.set(xx, yy, v)

    def text(self, font, x, baseline, s, color=1, bg=None):
        """和 u8g2_DrawUTF8 一致：pen 从 x 开始，baseline 为基线"""
        pen = x
        for ch in s:
            w, h, x0, y0, adv, rows = font.glyph(ch)
            if bg is not None:
                pass
            tx = pen + x0
            ty = baseline - h - y0
            for yy in range(h):
                for xx in range(w):
                    if rows[yy][xx]:
                        self.set(tx + xx, ty + yy, color)
            pen += adv
        return pen

    def save(self, path, scale=5):
        img = Image.new("L", (W, H), 0)
        p = img.load()
        for y in range(H):
            for x in range(W):
                p[x, y] = 255 if self.px[y][x] else 0
        img = img.resize((W * scale, H * scale), Image.NEAREST)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        img.save(path)
        return path


FN_NAME = ["13.56MHz 信号源", "RFID 读卡", "RFID 写卡", "硬件自检"]

# 菜单排版（固件里的常量，两边必须一致）
MENU_TOP, MENU_PITCH = 12, 15      # 左栏四项：基线 12/27/42/57
BOX_W = 100                        # 高亮块只盖左栏
SIDE_X, SIDE_Y1, SIDE_Y2 = 101, 30, 45   # 右栏提示（两行）
ARROW_TAIL = (111, 11)             # 水平 →：指向屏幕右侧的 FLASH 键
ARROW_TIP = (126, 11)
ARROW_LEG = 6                      # 箭头尖两条边各多长


def draw_arrow(c):
    """字库只有 → ↑ ← ↓；这里自己画，箭头尖的两条边沿轴（左上/左下各 6 px）"""
    x0, y0 = ARROW_TAIL
    x1, y1 = ARROW_TIP
    c.line(x0, y0, x1, y1)
    c.line(x1, y1, x1 - ARROW_LEG, y1 - ARROW_LEG // 2)   # 上边
    c.line(x1, y1, x1 - ARROW_LEG, y1 + ARROW_LEG // 2)   # 下边


def draw_menu(font, sel, side1, side2, pad=0, arrow=True):
    cjk_h, cjk_y = font.glyph("读")[1], font.glyph("读")[3]
    top_off = cjk_h + cjk_y                       # wqy12: 11 + (-1) = 10
    c = Canvas()
    for i, name in enumerate(FN_NAME):
        if i == sel:
            continue
        c.text(font, 2, MENU_TOP + i * MENU_PITCH, name)
    by = MENU_TOP + sel * MENU_PITCH - top_off - pad
    c.box(0, by, BOX_W, cjk_h + 2 * pad, 1)
    c.text(font, 2, MENU_TOP + sel * MENU_PITCH, FN_NAME[sel], color=0)
    if arrow:
        draw_arrow(c)
    c.text(font, SIDE_X, SIDE_Y1, side1)
    c.text(font, SIDE_X, SIDE_Y2, side2)
    return c


def f_text_width(font, s):
    return sum(font.glyph(ch)[4] for ch in s)


def draw_lines(font, lines, top, pitch):
    c = Canvas()
    for i, s in enumerate(lines):
        if s:
            c.text(font, 0, top + i * pitch, s)
    return c


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-f", "--font", default=DEF_FONT)
    ap.add_argument("-u", "--u8g2-fonts-c", default=DEF_FONTS_C)
    ap.add_argument("--pitch", type=int, default=12, help="菜单行距（像素）")
    ap.add_argument("--top", type=int, default=12, help="第一行基线")
    ap.add_argument("--hint-y", type=int, default=62, help="提示行基线")
    ap.add_argument("--pad", type=int, default=1, help="高亮框上下各多留多少像素")
    a = ap.parse_args()

    try:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass

    blob = font_blob(a.font, io.open(a.u8g2_fonts_c, encoding="latin-1").read())
    f = Font(blob)
    print("字库 %s：max_w=%d max_h=%d ascent=%d descent=%d ascent()=%d descent()=%d bbx_mode=%d"
          % (a.font, f.max_w, f.max_h, f.ascent_A, f.descent_g, f.ascent_para, f.descent_para,
             f.bbx_mode))
    for ch in "R读1A":
        w, h, x0, y0, adv, rows = f.glyph(ch)
        print("   %r w=%d h=%d x=%d y=%d adv=%d" % (ch, w, h, x0, y0, adv))

    outs = []
    outs.append(draw_menu(f, 0, "5s后", "进入", a.pad, arrow=False)
                .save(os.path.join(OUT_DIR, "menu_sel0_%s.png" % a.font)))
    outs.append(draw_menu(f, 1, "单击", "双击", a.pad)
                .save(os.path.join(OUT_DIR, "menu_sel1_%s.png" % a.font)))
    outs.append(draw_menu(f, 3, "3s后", "进入", a.pad, arrow=False)
                .save(os.path.join(OUT_DIR, "menu_sel3_%s.png" % a.font)))
    outs.append(draw_lines(f, ["13.56MHz 信号源", "正在发射信号", "剩余 1:47", "单击=停 双击=菜单"],
                           12, 14).save(os.path.join(OUT_DIR, "src_%s.png" % a.font)))
    outs.append(draw_lines(f, ["RC522 未检测到", "读到全是 0xFF", "查 3V3/GND/SPI", "重试中 双击=立刻"],
                           12, 14).save(os.path.join(OUT_DIR, "err_%s.png" % a.font)))
    # 写卡模式的几屏（长度都在临界点，专门用来看有没有被截断/出屏）
    w1 = draw_lines(f, ["RFID 写卡", "UID:9C305B12", "加密卡 密钥非出厂", "换空白卡 双击=菜单"], 12, 14)
    w2 = draw_lines(f, ["RFID 写卡", "未写入", "加密卡 密钥非出厂", "单击=再读 双击=菜单"], 12, 14)
    w3 = draw_lines(f, ["RFID 写卡", "UID:D37AE802", "部分加密 未知5扇区", "长按1秒写空卡"], 12, 14)
    w4 = draw_lines(f, ["RFID 写卡", "写卡完成", "OK 33 FAIL 0 跳14", "单击=再写 双击=菜单"], 12, 14)
    for i, cc in enumerate((w1, w2, w3, w4), 1):
        outs.append(cc.save(os.path.join(OUT_DIR, "write%d_%s.png" % (i, a.font))))
    # 量宽度：超过 128 px 就会被屏幕切掉
    for name, lines in (("ask-加密卡", ["换空白卡 双击=菜单"]),
                        ("refused", ["单击=再读 双击=菜单", "加密卡 密钥非出厂"]),
                        ("done", ["OK 33 FAIL 0 跳14"])):
        for ln in lines:
            wpx = f_text_width(f, ln)
            flag = "✗ 出屏" if wpx > 128 else "✓"
            print("  %-10s %3d px %s  %s" % (name, wpx, flag, ln))
    widest = max(f_text_width(f, n) for n in FN_NAME)
    print("左栏最长项宽 %d px（高亮块 %d px，右栏 x=%d）" % (widest, BOX_W, SIDE_X))
    print("右栏 '单击'/'双击' 宽 %d px，'5s后' 宽 %d px"
          % (f_text_width(f, "单击"), f_text_width(f, "5s后")))
    for p in outs:
        print("->", p)
    return 0


if __name__ == "__main__":
    sys.exit(main())
