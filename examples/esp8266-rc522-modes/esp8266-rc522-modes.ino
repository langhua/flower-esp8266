/*
 * ESP8266 + RC522 + 0.96" OLED：**脱机多用场源**（四个模式，一颗 FLASH 键切换）
 *
 * 为什么做这一版：
 *   上一版 `esp8266-rc522-field-on` 只会"一直发场"，状态只能在串口看 ⇒ 必须连着电脑 ✗。
 *   换成带 OLED 的板子（HW-364B）后可以**独立工作**：模式显示在屏上、不用串口 ✓；
 *   顺手把"读卡""刷空卡"也做进来，台架上就不用两台设备 ✓。
 *
 * ★★ 接线必须改一处（否则一按 FLASH 就把 RC522 复位 ✗）：
 *      RC522 RST 原来接 D3 —— **D3 就是 GPIO0 = 板载 FLASH 键** ✗
 *      ⇒ RST 改接 **D0（GPIO16）**，把 GPIO0 让给按键 ✓
 *
 *   接线表（HW-364B / ESP-12E，丝印就是 D0…D8）：
 *      RC522  SDA(SS) → D8 (GPIO15)
 *      RC522  SCK     → D5 (GPIO14)
 *      RC522  MOSI    → D7 (GPIO13)
 *      RC522  MISO    → D6 (GPIO12)
 *      RC522  RST     → D0 (GPIO16)   ★ 从 D3 挪过来
 *      RC522  3.3V    → 3V3 ；GND → G
 *      板载 OLED      → D1 (GPIO5=SCL) / D2 (GPIO4=SDA)，板上已连好 ✓
 *      板载 FLASH 键  → GPIO0（模式键，内部上拉，按下为低）
 *
 * 显示：板载 0.96" **单色** OLED（SSD1306 128×64，1 bit/像素）——
 *   没有颜色可用 ⇒ 状态只靠文字 / `n/N` / 分隔线 / 反白框区分 ✓（别设计"绿色=好、红色=坏" ✗）
 *
 * 交互：
 *   短按 FLASH（<0.6 s）＝ 下一个模式（立刻存进 EEPROM，断电再上电还是它 ✓）
 *   长按 FLASH（≥0.6 s）＝ 执行 / 确认（只有 BLANK 模式需要，防误刷）
 *   RST 键              ＝ 硬复位（回来还是上次那个模式）
 *
 * 四个模式：
 *   0 IDLE   天线关，什么都不发（量背景 / 校零用）
 *   1 FIELD  连续 13.56 MHz 载波（**不轮询** ⇒ 干净 CW，给谐振 A/B 用）
 *   2 READ   轮询读卡，屏上显示类型 + UID（块数据打到串口，屏放不下）
 *   3 BLANK  长按解锁 → 放卡 → 用默认密钥 FF..FF 把各扇区**数据块**写 0
 *            ★ 跳过厂商块 0 和扇区尾（trailer）—— 写错扇区尾会把卡锁死 ✗
 *
 * 库：MFRC522（miguelbalboa/rfid）＋ U8g2
 */

#include <SPI.h>
#include <MFRC522.h>
#include <Wire.h>
#include <U8g2lib.h>
#include <EEPROM.h>

// ── 引脚 ───────────────────────────────────────────────────────────────────
#define SS_PIN   D8            // GPIO15
#define RST_PIN  D0            // GPIO16  ★ 不是 D3（D3 = GPIO0 = FLASH 键）
#define BTN_PIN  0             // 板载 FLASH 键（按下 = LOW）
#define I2C_SDA  D2            // GPIO4
#define I2C_SCL  D1            // GPIO5

// ── 交互参数 ───────────────────────────────────────────────────────────────
#define LONG_MS      600       // 长按判定
#define DEBOUNCE_MS   30
#define EEPROM_ADDR   0        // 存模式号（1 字节）
#define MODE_MAGIC   0xA5      // 跟一个校验字节一起存，防第一次上电读到 0xFF

// ── 模式 ───────────────────────────────────────────────────────────────────
enum Mode { M_IDLE = 0, M_FIELD, M_READ, M_BLANK, M_COUNT };
const char *MODE_NAME[M_COUNT] = { "IDLE", "FIELD", "READ", "BLANK" };
const char *MODE_DESC[M_COUNT] = { "no carrier", "13.56 MHz CW", "poll cards", "write zeros" };

MFRC522 rfid(SS_PIN, RST_PIN);
U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, /* reset=*/U8X8_PIN_NONE);

uint8_t mode = M_FIELD;
bool    blank_armed = false;           // BLANK 模式等长按解锁
MFRC522::MIFARE_Key key_default;

// ── EEPROM ────────────────────────────────────────────────────────────────
void load_mode() {
  EEPROM.begin(8);
  uint8_t m = EEPROM.read(EEPROM_ADDR);
  uint8_t k = EEPROM.read(EEPROM_ADDR + 1);
  mode = (k == MODE_MAGIC && m < M_COUNT) ? m : M_FIELD;
  Serial.printf("mode from EEPROM: %u (%s)\n", mode, MODE_NAME[mode]);
}

void save_mode() {
  EEPROM.write(EEPROM_ADDR, mode);
  EEPROM.write(EEPROM_ADDR + 1, MODE_MAGIC);
  EEPROM.commit();
}

// ── 屏 ────────────────────────────────────────────────────────────────────
void draw(const String &l1 = "", const String &l2 = "") {
  oled.clearBuffer();
  oled.setFont(u8g2_font_7x13B_tr);
  oled.setCursor(0, 12);
  oled.printf("%u/%u %s", mode + 1, (unsigned)M_COUNT, MODE_NAME[mode]);
  oled.setFont(u8g2_font_6x10_tf);
  oled.setCursor(0, 25);
  oled.print(MODE_DESC[mode]);
  oled.drawHLine(0, 29, 128);

  if (mode == M_BLANK) {
    oled.setCursor(0, 41);
    oled.print(blank_armed ? "ARMED - put a card" : "hold FLASH to arm");
  }
  if (l1.length()) {
    oled.setCursor(0, 41);
    oled.print(l1);
  }
  if (l2.length()) {
    oled.setCursor(0, 53);
    oled.print(l2);
  }
  oled.sendBuffer();
}

// ── 模式切换 ───────────────────────────────────────────────────────────────
void enter_mode() {
  blank_armed = false;
  switch (mode) {
    case M_IDLE:
      rfid.PCD_AntennaOff();                     // 彻底不发
      break;
    default:
      rfid.PCD_AntennaOn();                      // FIELD / READ / BLANK 都要场
      break;
  }
  Serial.printf("== mode %u: %s ==\n", mode, MODE_NAME[mode]);
  draw();
}

void do_field() {
  static uint8_t shown = 0;
  if (!shown) {
    draw("carrier ON", "no polling");
    shown = 1;
  }
}

void do_read() {
  static uint32_t last = 0;
  if (millis() - last < 120) return;             // 别把 SPI 打满
  last = millis();
  if (!rfid.PICC_IsNewCardPresent() || !rfid.PICC_ReadCardSerial()) return;

  MFRC522::PICC_Type t = rfid.PICC_GetType(rfid.uid.sak);
  char uid[3 * 10 + 1] = {0};
  for (byte i = 0; i < rfid.uid.size && i < 10; i++) sprintf(uid + i * 3, "%02X ", rfid.uid.uidByte[i]);
  Serial.printf("card %s UID %s\n", rfid.PICC_GetTypeName(t), uid);
  draw(String(rfid.PICC_GetTypeName(t)).substring(0, 16), uid);

  // 顺手把第 4 块前 16 字节 dump 到串口（屏放不下，留给电脑看）
  uint8_t buf[18];
  byte len = sizeof(buf);
  if (rfid.PCD_Authenticate(MFRC522::PICC_CMD_MF_AUTH_KEY_A, 4, &key_default, &rfid.uid)
      == MFRC522::STATUS_OK) {
    if (rfid.MIFARE_Read(4, buf, &len) == MFRC522::STATUS_OK) {
      Serial.print("blk4:");
      for (byte i = 0; i < 16; i++) Serial.printf(" %02X", buf[i]);
      Serial.println();
    }
  }
  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();
}

void do_blank() {
  if (!blank_armed) { draw(); return; }
  static uint32_t last = 0;
  if (millis() - last < 300) return;
  last = millis();
  if (!rfid.PICC_IsNewCardPresent() || !rfid.PICC_ReadCardSerial()) return;

  MFRC522::PICC_Type t = rfid.PICC_GetType(rfid.uid.sak);
  if (t != MFRC522::PICC_TYPE_MIFARE_1K && t != MFRC522::PICC_TYPE_MIFARE_4K) {
    Serial.printf("skip %s (only MIFARE Classic)\n", rfid.PICC_GetTypeName(t));
    draw("not MIFARE Classic", "nothing written");
    rfid.PICC_HaltA();
    return;
  }
  uint8_t zeros[16] = {0};
  uint16_t blocks = (t == MFRC522::PICC_TYPE_MIFARE_1K) ? 64 : 256;
  uint8_t ok = 0, fail = 0;
  for (uint16_t b = 1; b < blocks; b++) {        // ★ 块 0 = 厂商块，不写
    // ★ 扇区尾（trailer）不写：写错会把卡锁死 ✗
    //   1K：16 个扇区 × 4 块；4K：前 32 扇区 × 4 块 ＋ 后 8 扇区 × **16** 块（别用 b%4 一刀切 ✗）
    uint16_t trailer = (b < 128) ? ((b / 4) * 4 + 3)
                                 : (128 + ((b - 128) / 16) * 16 + 15);
    if (b == trailer) continue;
    if (rfid.PCD_Authenticate(MFRC522::PICC_CMD_MF_AUTH_KEY_A, b, &key_default, &rfid.uid)
        != MFRC522::STATUS_OK) { fail++; continue; }
    if (rfid.MIFARE_Write(b, zeros, 16) == MFRC522::STATUS_OK) ok++; else fail++;
  }
  Serial.printf("blank done: %u ok, %u fail\n", ok, fail);
  draw("BLANK done", String(ok) + " ok / " + String(fail) + " fail");
  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();
  blank_armed = false;                           // 一张卡只刷一次，再刷需重新长按 ✓
}

// ── 按键（短按 = 下一个，长按 = 确认）─────────────────────────────────────
void poll_button() {
  static bool pressed = false, long_fired = false;
  static uint32_t t_down = 0, t_change = 0;
  bool raw = (digitalRead(BTN_PIN) == LOW);

  if (raw != pressed && millis() - t_change > DEBOUNCE_MS) {
    t_change = millis();
    pressed = raw;
    if (pressed) {                               // 按下
      t_down = millis();
      long_fired = false;
    } else if (!long_fired) {                    // 松开且没触发长按 ⇒ 短按
      mode = (mode + 1) % M_COUNT;
      save_mode();
      enter_mode();
    }
    return;
  }
  if (pressed && !long_fired && millis() - t_down >= LONG_MS) {
    long_fired = true;
    if (mode == M_BLANK) {                       // 只有 BLANK 用长按
      blank_armed = !blank_armed;
      Serial.printf("blank armed=%d\n", blank_armed);
      draw();
    }
  }
}

// ── main ──────────────────────────────────────────────────────────────────
void setup() {
  Serial.begin(115200);
  Serial.println("\nRC522 multi-mode field source");
  pinMode(BTN_PIN, INPUT_PULLUP);

  Wire.begin(I2C_SDA, I2C_SCL);
  oled.begin();

  memset(key_default.keyByte, 0xFF, sizeof(key_default.keyByte));   // 出厂默认密钥

  SPI.begin();
  rfid.PCD_Init();
  delay(50);
  rfid.PCD_SetAntennaGain(rfid.RxGain_max);
  Serial.printf("MFRC522 version: 0x%02X\n", rfid.PCD_ReadRegister(MFRC522::VersionReg));

  load_mode();
  enter_mode();
}

void loop() {
  poll_button();
  switch (mode) {
    case M_FIELD: do_field(); break;
    case M_READ:  do_read();  break;
    case M_BLANK: do_blank(); break;
    default: break;                              // IDLE：什么都不做
  }
}
