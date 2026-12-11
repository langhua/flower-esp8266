# `fritzing/` —— 本仓的 Fritzing 接线图

| 文件 | 画的什么 | 用在 |
|---|---|---|
| `ESP8266-RC522.fzz` | ESP8266（CH340＋0.96" OLED 开发板）＋ RC522。**上＝面包板版**（台架）、**下＝万能板版**（脱机最终形态，飞线连接） | [`docs/zh/esp8266-rc522-field-on.md`](../docs/zh/esp8266-rc522-field-on.md)、[`esp8266-rc522-modes.md`](../docs/zh/esp8266-rc522-modes.md) |
| `ESP8266-DHT11-LCD1602*.fzz` | 早年的温湿度＋LCD1602（含舵机 / RC522 变体） | `docs/zh/esp8266-dht11-lcd1602.md` 等 |

## 看图用截图，不用 Fritzing 导出的 SVG ✗

`Fritzing → 导出 → SVG` 对这张图**会丢掉两个模块的本体图形**（只剩针脚圈和导线）——
用命令行 `Fritzing.exe -svg` 重导也一样，不是操作问题。所以要放进文档的图，一律用
**界面截图**（`docs/images/*.png`）。

## 第三方件（许可说明 ✓）

`.fzz` 会把用到的零件（`.fzp` ＋ 各视图 svg）**打包进文件里**，这是 Fritzing 的保存方式，绕不开。
本图里含两件第三方/外来的零件：

| 零件 | 来源 | 许可 |
|---|---|---|
| `RFID-RC522-v3` | [miguelbalboa/rfid](https://github.com/miguelbalboa/rfid) 的 `doc/fritzing/RFID-RC522-v3.fzpz` | **Unlicense**（公有领域，允许再分发 ✓）|
| `ESP8266 CH340G with SSD1306` | 本人在 fritzing-parts-langhua 里做的件 | 本仓自己的 ✓ |

> 装 RC522 这件不用手动下载：`fritzing-parts-langhua` 那边有清单式部署
> （`tools/deploy_ext_parts.py`，按 URL ＋ SHA-256 ＋ 许可安装到本机「我的元件」）✓
