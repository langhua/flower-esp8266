/*
 * ESP8266 + RC522：把 RC522 变成一个**持续发射 13.56 MHz 载波的场源**（不是读卡器）。
 *
 * 用途：给另一块电路（如 NFC 场强检测板）提供**稳定、可重复**的 13.56 MHz 近场，
 *       做"加不加谐振电容""换不同电容值"这类 A/B 对比。手机 NFC 是脉冲场（读数是包络平均、
 *       不可重复），示波器自带的 AWG 通常到不了 13.56 MHz，tinySA 的 GEN 电平又太弱
 *       —— RC522 是这三者里最合适的一个（约 100 mW，天线就在板上，场分布稳定）。
 *
 * ★ 关键：**只开天线、绝不去读卡**。
 *   MFRC522 的载波由 TxControlReg 的 TX1RFEn/TX2RFEn 决定，`PCD_AntennaOn()` 打开后
 *   载波就一直发；一旦调用 `PICC_IsNewCardPresent()` 之类的命令，载波会被 ASK 调制
 *   （示波器上能看到一串一串的断档）⇒ 对"读平台"的测量很不友好。
 *   所以本样例里 `loop()` 是空的 ✓
 *
 * 接线（沿用本仓 examples/rc522/esp8266-rc522.ino 的接法）：
 *   RC522  SDA(SS) -> ESP8266 D8  (GPIO15)
 *   RC522  SCK     -> ESP8266 D5  (GPIO14)
 *   RC522  MOSI    -> ESP8266 D7  (GPIO13)
 *   RC522  MISO    -> ESP8266 D6  (GPIO12)
 *   RC522  RST     -> ESP8266 D3  (GPIO0)
 *   RC522  3.3V    -> ESP8266 3.3V      ★ 只能用 3.3 V，别接 5 V
 *   RC522  GND     -> ESP8266 GND
 *
 * 库：Arduino 库管理器装 "MFRC522"（miguelbalboa/rfid）。
 *
 * 验证方法：示波器 10× 探头（AC 耦合）夹在**被测线圈**两端，应看到连续的 13.56 MHz 正弦；
 *           若看到一串一串的断档，说明代码别处还在轮询读卡。
 */

#include <SPI.h>
#include <MFRC522.h>

// for ESP8266
#define D0 16
#define D1 5
#define D2 4
#define D3 0
#define D4 2
#define D5 14
#define D6 12
#define D7 13
#define D8 15
#define RX 3 // D9
#define TX 1 // D10

// 与 esp8266-rc522.ino 相同的接线
#define SS_PIN D8
#define RST_PIN D3

MFRC522 rfid(SS_PIN, RST_PIN);

void setup() {
  Serial.begin(9600);
  Serial.println();

  SPI.begin();
  rfid.PCD_Init();          // 里面已经调过 PCD_AntennaOn()
  delay(50);
  rfid.PCD_AntennaOn();     // 再显式开一次，确保 TX1RFEn/TX2RFEn 都是 1
  rfid.PCD_SetAntennaGain(rfid.RxGain_max);   // 只影响接收增益，不影响发射功率

  byte v = rfid.PCD_ReadRegister(MFRC522::VersionReg);
  Serial.print(F("MFRC522 version: 0x"));
  Serial.println(v, HEX);
  Serial.println(F("Field ON (13.56 MHz CW) - do NOT poll, or the carrier drops."));
}

void loop() {
  // ★ 故意留空：任何 PICC_xxx 调用都会调制载波，破坏"持续场"。
}
