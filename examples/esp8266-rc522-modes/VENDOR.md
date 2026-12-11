# `RC522Soft` —— 软 SPI 版 MFRC522 驱动（本目录内自带）

| 项 | 内容 |
|---|---|
| 上游 | [miguelbalboa/rfid](https://github.com/miguelbalboa/rfid) 的 Arduino 库 **MFRC522 1.4.12**（`src/MFRC522.h`、`src/MFRC522.cpp`）|
| 许可 | **UNLICENSE（公有领域）** —— 可自由复制、修改、再分发 ✓ |
| 类名 | `MFRC522` → **`RC522Soft`**（避免和 Arduino 库里那份同名造成重复定义 ✗）|

## 为什么要这份改版

这块 **HW-364B** 的板载 0.96" OLED 焊在 **D5/D6（GPIO14/GPIO12）** 上，而 ESP8266 的
**硬件 SPI 引脚是固定的 GPIO12/13/14/15**（不能重映射）⇒ 想用板载屏，RC522 就不能走硬件 SPI。

所以要能"接任意空闲脚"，只能把 SPI 换成位操作（bit-bang）。

## 到底改了什么（只有这四处）

1. `RC522Soft.h`：去掉 `#include <SPI.h>`；类名改成 `RC522Soft`；新增
   5 针构造函数 ＋ `_sckPin/_mosiPin/_misoPin` ＋ `spiBegin()/spiXfer()` 声明。
2. `RC522Soft.cpp`：补上构造函数与 `spiBegin()`/`spiXfer()` 实现
   （MSB first、SPI mode 0：上升沿采样、下降沿移出）。
3. 4 个寄存器读写函数里：删掉 `SPI.beginTransaction()/SPI.endTransaction()`，
   把 11 处 `SPI.transfer(x)` 换成 `spiXfer(x)`。
4. `PCD_Init()` 开头补一句 `spiBegin()`（设置 SCK/MOSI/MISO 方向）。

**其余逻辑一行没动**：`PCD_Transceive`、`PICC_RequestA/Select`、`PCD_Authenticate`、
`MIFARE_Read/Write`、CRC 计算等都是原样 ✓ —— 协议层靠芯片自己做完，只有"怎么把字节送出去"
换成了位操作。

所有改动处都带 `[soft-SPI patch]` 标记，方便对照上游 diff。

## 用法

```cpp
#include "RC522Soft.h"                       // 本目录这份，不要用 <MFRC522.h>
#define SS_PIN   D1   // GPIO5
#define SCK_PIN  D2   // GPIO4
#define MOSI_PIN D4   // GPIO2
#define MISO_PIN D0   // GPIO16
RC522Soft rfid(SS_PIN, RC522Soft::UNUSED_PIN, SCK_PIN, MOSI_PIN, MISO_PIN);
```

`UNUSED_PIN` 表示模块的 RST 直接接 3.3 V（库只做软复位）。

## 性能

位操作约几百 kHz（比 4 MHz 硬件 SPI 慢一个数量级），但 RC522 的帧都很短：
- 读一次版本寄存器 ≈ 十几 µs；
- 一帧 64 字节 ≈ 1 ms；
- 一次读块/写块的交互 ≪ 卡片本身的响应超时（25 ms 量级）⇒ 读卡、刷空卡都不受影响 ✓
- 唯一受影响的是"出厂自检/大规模 dump"，本用途不需要。
