# `fritzing/` —— 本仓的 Fritzing 接线图

| 文件 | 画的什么 | 用在 |
|---|---|---|
| `ESP8266-SSD1306-RC522.fzz` | ESP8266（CH340＋0.96" OLED 开发板）＋ RC522，**软件 SPI 版接线**。**上＝面包板版**（台架）、**下＝万能板版**（脱机最终形态，点到点飞线）| [`esp8266-rc522-modes.md`](../docs/zh/esp8266-rc522-modes.md) |
| `ESP8266-DHT11-LCD1602*.fzz` | 早年的温湿度＋LCD1602（含舵机 / RC522 变体） | `docs/zh/esp8266-dht11-lcd1602.md` 等 |

> ★ 旧的 `ESP8266-RC522.fzz`（**硬件 SPI** 版接线：SS=D8、SCK=D5、MOSI=D7、MISO=D6、RST=D3/D0）
> 已被上面这份取代 —— 那张图对应 [`esp8266-rc522-field-on.md`](../docs/zh/esp8266-rc522-field-on.md)
> 用的接线，而**两版接线完全不同** ✗。field-on 那页的图仍在 `docs/images/esp8266-rc522-field-on.png`。

## SVG 导出问题：已修 ✓（原因不在 Fritzing 运行库）

早先 `Fritzing → 导出 → SVG` 会**丢掉两个模块的本体图形**（只剩针脚圈和导线），
命令行 `Fritzing.exe -svg` 重导也一样。当时判断是运行库问题 —— **不是**：

| 层 | 怎么回事 | 修法 |
|---|---|---|
| 渲染 vs 导出 | Fritzing **屏幕渲染**画整个 svg，**导出**只画 fzp 里 `layers image=` 指定的**具名图层**（`<g id="breadboard">`）| — |
| `ESP8266 CH340G with SSD1306` | 件的 breadboard svg 里只有 30 个焊盘在图层内，另 210 个本体图形在图层外 | `fritzing-parts-langhua` 用 `tools/fix_bb_layer.py` 补图层、重打 `.fzpz` ✓ |
| `RFID-RC522-v3`（第三方）| svg 外层是无 `id` 的 `<g>`，188 个图形全在图层外 | 部署脚本 `tools/deploy_ext_parts.py` 安装时自动归一化图层 ✓ |

对照实验可以自己复现：同一台 Fritzing 导出 `gen_part.py` 生成的件（图形全在图层内）
完全正常 ⇒ 与运行库无关。

现在 **`Fritzing → 导出 → SVG` 直接可用**（实测两件本体的图形全部回来）。
文档里的图仍用 PNG：导出的 SVG 有 800 KB 上下，塞进 docs 太重；需要矢量图时再导。
★ 前提：本机装的是**修过的**那两件（`fritzing-parts-langhua` 重新部署一次即可）。

## 第三方件（许可说明 ✓）

`.fzz` 会把用到的零件（`.fzp` ＋ 各视图 svg）**打包进文件里**，这是 Fritzing 的保存方式，绕不开。
本图里含两件第三方/外来的零件：

| 零件 | 来源 | 许可 |
|---|---|---|
| `RFID-RC522-v3` | [miguelbalboa/rfid](https://github.com/miguelbalboa/rfid) 的 `doc/fritzing/RFID-RC522-v3.fzpz` | **Unlicense**（公有领域，允许再分发 ✓）|
| `ESP8266 CH340G with SSD1306` | 本人在 fritzing-parts-langhua 里做的件 | 本仓自己的 ✓ |

> 装 RC522 这件不用手动下载：`fritzing-parts-langhua` 那边有清单式部署
> （`tools/deploy_ext_parts.py`，按 URL ＋ SHA-256 ＋ 许可安装到本机「我的元件」）✓
