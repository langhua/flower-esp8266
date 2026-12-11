[English](README.md)|[中文](docs/zh/README.md)

# flower-esp8266
Use ESP8266 as IoT device to demo business concept.

### Preparations
**Hardwire:**

| Name | Pieces |
| :--- | ---: | 
| ESP8266 Development Board | 1 |
| DHT11 | 1 |
| LCD1602 | 1 |
| Breadboard | 1 |
| RFID-RC522 | 2 |
| SG90 (Micro Servo 9g) | 1 |
| RFID Card or Label (ISO-14443) | 1+ |
   
<br/>

You can find [Arduino RFID Starter Kit](https://www.aliexpress.com/wholesale?catId=0&initiative_id=SB_20200814105627&SearchText=arduino+rfid+starter+kit) and [ESP8266](https://www.aliexpress.com/w/wholesale-ESP8266.html) on AliExpress, the total cost should be less than 40USD.

<br/>

**Software**
* Download and install [Arduino IDE](https://www.arduino.cc/en/Main/Software)

* Optional: download and install [Fritzing](https://fritzing.org/download/)

<br/>

**Arduino Preference**

在Arduino中，选择菜单【文件】->【首选项】->【附加开发板管理器网址】中，输入：

```
http://arduino.esp8266.com/stable/package_esp8266com_index.json
```

搜索并安装ESP8266版本2.7.4。**注意：**目前的代码，无法在3.0以上版本运行。

<br/>

**Services**

* OneNET MQTT

<br/>

### Contents
* [ESP8266测量和显示温度/湿度](docs/zh/esp8266-dht11-lcd1602.md) 
* [ESP8266联WiFi上网](docs/zh/esp8266-wifi-http.md)
* [ESP8266访问Https网页](docs/zh/esp8266-wifi-ssl.md)
* [ESP8266使用证书库验证和访问Https网页](docs/zh/esp8266-bearssl-certstore.md)
* [ESP8266实现Base64编码/解码](docs/zh/esp8266-base64.md)
* [ESP8266 HMac-MD5](docs/zh/esp8266-hmac-md5.md)
* [ESP8266 Hmac-Sha1](docs/zh/esp8266-hmac-sha1.md)
* [ESP8266 Hmac-Sha256](docs/zh/esp8266-hmac-sha256.md)
* [ESP8266实现对Bytes进行Base64编码](docs/zh/esp8266-base64-from-bytes.md)
* [ESP8266实现OneNET URL编码](docs/zh/esp8266-onenet-urlencode.md)
* [注册OneNET MQTTS产品](docs/zh/register-onenet-mqtts.md)
* [ESP8266生成OneNET MQTTS密码(MD5)](docs/zh/esp8266-onenet-mqtts-password-md5.md)
* [ESP8266生成OneNET MQTTS密码(SHA1)](docs/zh/esp8266-onenet-mqtts-password-sha1.md)
* [ESP8266生成OneNET MQTTS密码(SHA256)](docs/zh/esp8266-onenet-mqtts-password-sha256.md)
* [ESP8266连接OneNET MQTTS](docs/zh/esp8266-onenet-mqtts-connect.md)
* [ESP8266发布/订阅OneNET MQTTS](docs/zh/esp8266-onenet-mqtts-pubsub.md)
* [ESP8266接受OneNET MQTTS命令](docs/zh/esp8266-onenet-mqtts-command.md)
* [ESP8266 RC522读卡](docs/zh/esp8266-rc522-onenet-mqtts.md)
* [ESP8266 两个RC522读卡](docs/zh/esp8266-2rc522-onenet-mqtts.md)
* [ESP8266 + RC522 做13.56MHz持续场源](docs/zh/esp8266-rc522-field-on.md)（**只会发场**，无屏无按键，通电即工作）
* [ESP8266 + RC522 脱机多用场源（菜单：信号源 / 读卡 / 写卡 / 硬件自检，屏上中文）](docs/zh/esp8266-rc522-modes.md)（单击换项、双击进入、长按确认写卡，前三个功能各 2 分钟倒计时）

<br/>

## Toolchain

本仓面向**电子玩具 / 自制工具**：链路到「**打印件 + 台架治具**」为止，**不需要开模** ✓
（要量产外壳时才用到 STEP / 模具那一段，见 [blender2step](https://github.com/langhua/blender2step)）。

```mermaid
%%{init: {"flowchart": {"htmlLabels": false, "wrappingWidth": 240}} }%%
flowchart LR
    H["★ Inkscape ★<br/>元件图形"] -.->|SVG| A
    I["fritzing-parts-langhua<br/>元件库"] -.->|SVG| A
    A["★ Fritzing ★<br/>电路设计<br/>原理图 · 面包板图"]
    A -->|Gerber| B["PCB 工厂<br/>打样双面板"]
    A -->|PNP| C["pnp2cpl<br/>格式转换"] -->|CSV| B
    A -->|Gerber| D["FritzingToBlender<br/>导入 Blender"] --> E
    E["★ Blender ★<br/>外壳 · 治具"]
    E -->|STL| P["3D 打印<br/>治具 · 试装件"]
    E -->|blender2step| F["blender2step<br/>导出 STEP<br/>选装"] -->|STEP| G["★ FreeCAD ★<br/>验证 STEP<br/>选装"] -->|STEP| M["模具厂<br/>本仓不用"]
    J["★ OpenCASCADE ★"] -.->|支撑| F
    J -.->|支撑| G
    K["★ arduino-cli ★<br/>编译 · 烧录"] -.->|hex · 串口| N["台架验证<br/>面包板<br/>万用表 · 示波器"]
    B -.-> N
    P -.-> N
    style E fill:#f9a825,stroke:#333,stroke-width:2px,color:#000
    style P fill:#a5d6a7,stroke:#333,stroke-width:2px
```

| 阶段 | 项目 | 说明 |
|---|---|---|
| 电路设计 | [Fritzing](https://fritzing.org/) | 原理图 ＋（本项目里更重要的）面包板图 |
| 元件图形 / 元件库 | [Inkscape](https://inkscape.org/) ／ [fritzing-parts-langhua](https://github.com/langhua/fritzing-parts-langhua) | 缺哪个元件就自己画一个 SVG，进元件库 |
| PCB 制造 | — | Fritzing 导出 Gerber RS-274X → 厂商打样 |
| 格式转换 | [pnp2cpl](https://github.com/langhua/pnp2cpl) | PNP → CSV 装配文件（要 SMT 贴片时用）|
| **外壳 / 治具** | [FritzingToBlender](https://github.com/langhua/FritzingToBlender) → **Blender** | 板子直接导进 Blender ⇒ 外壳、**台架治具**都在这里建模 |
| **打印件出口** | **Blender → STL → 切片** | ★ 本仓的终点：自己打，**不进模具链** |
| 固件 | **arduino-cli** | `tools\flash.cmd COMx` 一条命令编译＋烧录（见下）|
| 台架验证 | 面包板 ＋ 万用表 ＋ 示波器 | 电路对不对，靠这里判定 ✓（本仓不涉及 nanoVNA / tinySA）|
| （选装）量产外壳 | blender2step → FreeCAD → 模具厂 | 本仓用不到 ✗ |

> ★ **打印件的两条出口别混**：量产外壳走 **STEP → 模具**；台架治具/试装件走 **STL → 自己打**。
> 同一个零件别两头各存一份（会版本分叉）。

### 固件：arduino-cli

```bat
arduino-cli board list
tools\flash.cmd COMx        :: 编译 + 烧录 + 提示串口命令
```

* 板型 `esp8266:esp8266:nodemcuv2`（= ESP-12E/F 模块）✓
* 本仓新样例（`examples/esp8266-rc522-field-on`）已在 **esp8266 core 3.1.2** 上编译通过 ✓
* ⚠ 上面「Preparations」里「必须装 2.7.4、3.0 以上跑不了」是**老样例时代**的说明；
  新样例不受此限，但**老样例（onenet / rc522 读卡）没在 3.x 上验证过**，按 2.7.4 装更省事

<br/>

## Scenarios
The following scenarios can be used for proof of concept or entry level training on 'Each object has its own unique identity'.

### Retail
* [RFID-Operated Vendering Marchines](docs/zh/retail/rovem/README.md)

  [![RFID-Operated Vendering Marchines](docs/zh/retail/rovem/images/esp8266_rovem_cabinet_pad_small.jpg)](docs/zh/retail/rovem/README.md)

<br/>

* [RFID-Operated POS](docs/zh/retail/pos/README.md)

  [![RFID-Operated POS](docs/zh/retail/rovem/images/esp8266_rovem_facility_pad_small.jpg)](docs/zh/retail/pos/README.md)

<br/>

### Home
* [RFID-Operated Wardrobe]()

<br/>
