/*
 * ESP8266 + RC522 + 0.96" OLED：**脱机多用场源**（功能菜单 ＋ 一颗 FLASH 键全能操作）
 *
 * 为什么做这一版：
 *   更早的 `esp8266-rc522-field-on` 只会"一直发场"，状态只能在串口看 ⇒ 必须连着电脑 ✗。
 *   换成带 OLED 的板子（HW-364B）后可以**独立工作**：功能/状态都在屏上、不用串口 ✓；
 *   顺手把"读卡""写卡"也做进来，台架上就不用两台设备 ✓。
 *
 * ★★ 为什么 RC522 用**软件 SPI**：
 *      这块 HW-364B 的板载 OLED 焊在 **D5/D6（GPIO14/GPIO12）** 上，而 ESP8266 的硬件
 *      SPI 固定就是 GPIO12/13/14/15（不能重映射）⇒ 想用板载屏，RC522 就不能走硬件 SPI。
 *      做法：把公有领域(UNLICENSE)的 RC522Soft 库复制到本目录，只把那 4 个寄存器读写
 *      函数的 SPI 调用换成位操作（见 RC522Soft.cpp 里的 [soft-SPI patch]）⇒ RC522 可以
 *      接任意空闲脚 ✓，SPI 速率约几百 kHz，读卡/写卡完全够用。
 *
 *      接线（★ 与旧版完全不同，按这张表重接）：
 *        RC522  SDA(SS) → D1 (GPIO5)      板载 OLED → D5/D6（板内已连好，不用管）
 *        RC522  SCK     → D2 (GPIO4)      板载 FLASH 键 → GPIO0（内部上拉，按下为低）
 *        RC522  MOSI    → D4 (GPIO2)      串口 TX → USB（调试日志，115200）
 *        RC522  MISO    → D0 (GPIO16)
 *        RC522  RST     → **3V3**（不占引脚；库用软复位）
 *        RC522  3.3V    → 3V3 ；GND → G
 *
 * 交互（只用板上那颗 FLASH 键）：
 *   上电 / 按 RST        → 功能菜单三选一，高亮 = EEPROM 里上次选的那个；
 *                          上电后 5 s 不动 ⇒ 自动进入上次那个功能（台架不用按键）
 *   单击（<1 s）          → 菜单：高亮下一项（三项循环）
 *                          运行中：停 / 再发射 / 再读卡 / 取消本次写卡（见各功能）
 *   双击（400 ms 内两下） → 菜单：进入高亮项（并写 EEPROM）／运行中：返回菜单
 *   长按（≥1 s）          → 只用于"写卡确认" —— 不可逆的动作**不能**挂在单击上 ✗
 *                          （单击要等 400 ms 判双击，误触代价是刷掉一张卡）
 *
 * 三个功能，都有 **2 分钟倒计时**，超时自动停（载波/轮询都关），按单击再来一轮：
 *   FN_SRC   13.56MHz 信号源：开天线后**绝不轮询** ⇒ 连续 CW，给谐振电容 A/B 用
 *   FN_READ  读卡：屏上显示类型 + UID（第 4 块内容打到串口）
 *   FN_WRITE 写卡：读到 MIFARE Classic → 显示 UID → **长按 1 s** 确认 → 把各扇区
 *            **数据块**写 0（即"空卡"）
 *            ★ 不写厂商块 0、不写扇区尾（trailer）—— 写错扇区尾会把卡永久锁死 ✗
 *            ★ 只认 MIFARE Classic 1K/4K，别的卡（NTAG/Ultralight/Felica）直接跳过 ✓
 *
 * 显示：板载 0.96" **单色** OLED（SSD1306 128×64，1 bit/像素）
 *   没有颜色可用 ⇒ 状态只靠文字 / `n/N` / 分隔线 / 反白框区分 ✓（别设计"绿色=好" ✗）
 *   字库 `u8g2_font_wqy12_t_gb2312a`：中文字形（109 KB flash），实测覆盖本文件全部字形
 *   128 px ÷ 12 px ⇒ **每行最多 10 个汉字**，文案必须短 ✓
 *
 * 硬件自检（脱机用必须能看出来 ✗→✓）：
 *   上电读 VersionReg ＋ 回读 TxControlReg（验证"写"也通）⇒ 不过就整屏报错并每 1 s 重试；
 *   运行中每 2 s 复查一次，掉线立刻关场并跳错误页，绝不让"正在发射"挂着骗人 ✓
 *   ★ 库的坑：RC522Soft::PCD_Init() 结尾自己会 PCD_AntennaOn() ⇒ 该关场的地方都要显式关 ✗→✓
 *
 * 库：RC522Soft（本目录内的软 SPI 改版）＋ U8g2
 */

#include "RC522Soft.h"          // ★ 本目录里的软 SPI 改版（不是 Arduino 库里那份）
#include <U8g2lib.h>
#include <EEPROM.h>
#include <OneButton.h>         // 单击/双击/长按交给它（自己写的状态机双击窗口太紧，按不出来）

// ── 引脚 ───────────────────────────────────────────────────────────────────
#define SS_PIN   D1            // GPIO5   软 SPI 片选
#define SCK_PIN  D2            // GPIO4   软 SPI 时钟
#define MOSI_PIN D4            // GPIO2   软 SPI 出
#define MISO_PIN D0            // GPIO16  软 SPI 入
#define BTN_PIN  0             // 板载 FLASH 键（按下 = LOW）
// RC522 的 RST 接 3V3 ⇒ 不占引脚，库走软复位
#define RST_PIN  RC522Soft::UNUSED_PIN
// 板载 OLED：I²C 在 D6/D5（GPIO12/GPIO14），上电自动试两种线序 ＋ 0x3C/0x3D

// ── 交互参数 ───────────────────────────────────────────────────────────────
#define DEBOUNCE_MS     30     // 机械抖动
#define LONG_MS        900     // 长按 ≥0.9 s（只有写卡确认用它）
#define DOUBLE_MS      600     // 双击窗口：第二下落在这段时间内就算双击（OneButton clickTicks）
#define MENU_AUTO_MS  5000     // 上电后菜单停留多久自动进入上次功能
#define BOOT_GUARD_MS  800     // 上电/复位后这段时间不认按键（否则复位沿会被当成一次单击）
#define RUN_MS      120000UL   // 每个功能 2 分钟倒计时
#define SRC_INIT_MS    700     // "正在初始化"显示时长（这期间天线是关的）

// ── EEPROM ────────────────────────────────────────────────────────────────
#define EE_ADDR   0            // 功能序号（1 字节）
#define EE_MAGIC  0xA5         // 校验字节，防第一次上电读到 0xFF

// ── 功能（序号就是 EEPROM 里存的值）───────────────────────────────────────
enum Fn { FN_SRC = 0, FN_READ, FN_WRITE, FN_SELFTEST, FN_COUNT };
const char *FN_NAME[FN_COUNT] = { "13.56MHz 信号源", "RFID 读卡", "RFID 写卡", "硬件自检" };

// ── 运行阶段 ───────────────────────────────────────────────────────────────
//   PH_INIT    场源专用：显示"正在初始化"，天线还没开
//   PH_RUN     场源发射中 / 读卡中 / 等卡中（倒计时在跑）
//   PH_ASK     写卡：已读到卡，等长按确认
//   PH_WRITING 写卡：正在写（阻塞几秒，屏上先画好提示）
//   PH_DONE    写卡完成（显示 ok/fail 数）
//   PH_STOPPED 倒计时到 / 手动停，等单击再来一轮
enum Ph { PH_INIT, PH_RUN, PH_ASK, PH_WRITING, PH_DONE, PH_REFUSED, PH_STOPPED };

// ── 按键事件（声明放在文件前部：Arduino 会把函数原型插在第一个函数前，类型必须先可见）──
enum Ev { EV_NONE, EV_SINGLE, EV_DOUBLE, EV_LONG };

// ── 屏（板载 SSD1306：D6/D5 = GPIO12/GPIO14，和软 SPI 的 RC522 不再抢脚 ✓）──
//   用 C API 而不是类：线序（谁是 SDA）和地址 0x3C/0x3D 都要运行时探测
//   屏幕换成 1.3" SH1106 时把 OLED_SH1106 改成 1
#define OLED_SH1106 0
#define OLED_PIN_A 12          // GPIO12 = D6
#define OLED_PIN_B 14          // GPIO14 = D5

// ── 帧调度 ────────────────────────────────────────────────────────────────
//   软 I²C 整屏 1024 字节要 ~230 ms，一次发完这段时间按键完全采不到（OneButton 靠 tick
//   采样）⇒ 拆成 8 行图块（每行 128 字节 ≈ 28 ms），每 loop 只发一行，中间回去采按键。
//   注意：**画**仍然画进整屏缓冲（和以前一样的绝对坐标），只有"发送"是分行的，
//   所以不会像 U8g2 分页模式那样跟页裁剪/页地址纠缠。
enum FrameKind { FK_NONE = 0, FK_LINES, FK_MENU };
#define TILE_ROWS 8              // 128x64 屏 = 8 行图块
#define MENU_TOP   12            // 菜单左栏第一行基线
#define MENU_PITCH 15            // 左栏行距（汉字点阵 11 px ⇒ 15 留 4 px 空隙）
#define MENU_BOX_W 100           // 高亮块只盖左栏，右栏留给提示
#define MENU_SIDE_X 101          // 右栏 x
#define MENU_SIDE_Y1 30          // 右栏第一行基线
#define MENU_SIDE_Y2 45          // 右栏第二行基线

RC522Soft rfid(SS_PIN, RST_PIN, SCK_PIN, MOSI_PIN, MISO_PIN);

u8g2_t    u8g2;                // 屏对象
bool      oledOk  = false;     // 探测到屏没有
uint8_t   oledAddr = 0;        // 0x3C / 0x3D
uint8_t   oledSda = OLED_PIN_A; // 探测出来的线序
uint8_t   oledScl = OLED_PIN_B;
char      frameLine[4][40];    // 四行文字（★ 40 字节：一行最多 ~13 个汉字，26 字节会截断
                               //   "单击=再读 双击=菜单" 这种 27 字节的行 —— 实测切掉了"单"）
FrameKind frameKind  = FK_NONE;
bool      frameBusy  = false;  // 一帧还没发完
uint8_t   sendRow    = 0;      // 正在发第几行图块
uint16_t  contentVer = 0;      // 内容版本：draw4/drawMenu 每次 +1
uint16_t  doneVer    = 0;      // 已经完整发过（第一遍）的版本
bool      refreshPending = false; // 这一版还要再补发一遍（防偶发漏收）
uint32_t  tFrameDone = 0;      // 上一帧发完的时刻
uint8_t   i2cNack    = 0;      // 本次传输里有没有字节没被 ACK（见 u8x8_byte_ack_i2c）
uint16_t  nackCount  = 0;      // 累计 NACK 次数（排查用，打在串口和 [boot] 行）

RC522Soft::MIFARE_Key key_default;      // 出厂密钥 FF FF FF FF FF FF

bool     inMenu     = true;           // true = 在功能菜单
bool     bootMenu   = true;           // ★ 只有 setup() 会置 true：右栏显示倒计时 + 到点自动进入
uint8_t  sel        = FN_SRC;         // 菜单高亮项
uint8_t  fn         = FN_SRC;         // 当前功能
Ph       ph         = PH_INIT;
uint32_t tPhase     = 0;              // 当前阶段的起点
uint32_t tMenu      = 0;              // 菜单最近一次交互
uint32_t tDraw      = 0;              // 上次刷屏
uint32_t tPoll      = 0;              // 上次轮询卡片

char     uidStr[40] = {0};            // "A1 B2 C3 D4"
char     stopWhy[40] = {0};           // "2分钟到" / "手动停止"
uint8_t  wrOk = 0, wrFail = 0;        // 写卡结果
uint8_t  wrSkip = 0;                  // 体检判定写不了、直接跳过的块数
uint8_t  wrSec = 0, roSec = 0, unkSec = 0, totSec = 0;   // 卡体检结果（写卡屏上要显示）
uint8_t  secWrMask[5] = {0};          // 每扇区 1 bit：出厂密钥认证过且访问位允许写
char     refuseWhy[40] = {0};         // 拒绝写卡的原因（加密卡/只读卡）
uint8_t  stPage = 0;                  // 硬件自检第几页（0..4）

// 硬件自检：RC522 没接上就**别装作在发场**（脱机用时屏幕上必须能看出来 ✗→✓）
bool     hwError   = false;
uint8_t  rfidVer   = 0;
char     errDetail[40] = {0};
uint32_t tHwRetry  = 0;
uint32_t tHealth   = 0;

#define HW_RETRY_MS  1000              // 出错后每隔多久自动重试
#define HEALTH_MS    2000              // 运行中每隔多久复查一次版本寄存器

// ── EEPROM：只存"上次选的功能"─────────────────────────────────────────────
void loadFn() {
  EEPROM.begin(8);
  uint8_t f = EEPROM.read(EE_ADDR);
  uint8_t k = EEPROM.read(EE_ADDR + 1);
  sel = (k == EE_MAGIC && f < FN_COUNT) ? f : FN_SRC;
  Serial.printf("EEPROM: fn=%u (%s)\n", sel, FN_NAME[sel]);
}

void saveFn(uint8_t f) {
  // ESP8266 的 EEPROM 是 flash 扇区模拟：commit() 会擦一整个 4 KB 扇区。
  // 只在"进入功能"时写一次 ⇒ 一天几十次也远够（寿命 ~10 万次）✓
  EEPROM.write(EE_ADDR, f);
  EEPROM.write(EE_ADDR + 1, EE_MAGIC);
  EEPROM.commit();
  Serial.printf("EEPROM saved: fn=%u\n", f);
}

// ── 屏 ────────────────────────────────────────────────────────────────────
// ★ 屏用 U8g2 的**分页模式**（`..._1_`）＋ 每 loop 只推一页：
//   软 I²C 整屏 1024 字节要 **185 ms**，一次 `SendBuffer()` 发完的话这 185 ms 里
//   按键完全采不到（OneButton 只能靠 tick 采样）⇒ 双击/单击又被吃掉。
//   分 8 页发，每页 ~23 ms，loop 在页与页之间就能回去采按键 ✓
//   `draw4()` / `drawMenu()` 现在只是"把内容记下来并标脏"，真正发送在 frameStep()。
void draw4(const char *l1, const char *l2 = nullptr, const char *l3 = nullptr,
           const char *l4 = nullptr) {
  if (!oledOk) return;                 // 屏没探测到就什么都不画（功能照常跑）
  const char *src[4] = { l1, l2, l3, l4 };
  for (uint8_t i = 0; i < 4; i++) {
    if (!src[i]) { frameLine[i][0] = 0; continue; }
    if (strlen(src[i]) >= sizeof frameLine[i]) {          // 别静默截断：多半是文案太长
      Serial.printf("screen line too long (%u B): %s\n", (unsigned)strlen(src[i]), src[i]);
    }
    strncpy(frameLine[i], src[i], sizeof frameLine[i] - 1);   // 拷一份：调用点的是局部缓冲
    frameLine[i][sizeof frameLine[i] - 1] = 0;
  }
  frameKind  = FK_LINES;
  contentVer++;                        // 内容变了 ⇒ frameStep 会重画重发
}

void drawMenu() {
  if (!oledOk) return;
  frameKind  = FK_MENU;
  contentVer++;
}

// 当前屏要画的内容（整屏绝对坐标；一帧只调用一次，在 frameStep 里）
void drawFrameContent() {
  u8g2_SetFontMode(&u8g2, 1);          // 透明背景
  u8g2_SetDrawColor(&u8g2, 1);
  u8g2_SetFont(&u8g2, u8g2_font_wqy12_t_gb2312a);

  if (frameKind != FK_MENU) {
    for (uint8_t i = 0; i < 4; i++)
      if (frameLine[i][0]) u8g2_DrawUTF8(&u8g2, 2, 12 + i * 14, frameLine[i]);   // 左边留 2 px，别贴屏边
    return;
  }

  // 菜单：**左栏 4 行 ＋ 右栏提示**（用户要求：提示挪到右侧栏，左栏行距就能放宽到 15 px）
  //   左栏基线 12/27/42/51…（MENU_PITCH=15），高亮块只盖左栏 0..99 px；
  //   右栏基线 30/45 两行：上电时是"Ns后 / 进入"，平时是"单击 / 双击"。
  // ★ 汉字点阵 11x11、ASCII 8 px 高（字库自带比例）；行距 12 px 时只剩 1 px 缝，看着像糊在一起。
  char s1[12], s2[12];
  if (bootMenu) {
    uint32_t leftMs = (millis() - tMenu < MENU_AUTO_MS) ? (MENU_AUTO_MS - (millis() - tMenu)) : 0;
    snprintf(s1, sizeof s1, "%us后", (unsigned)((leftMs + 999) / 1000));   // 最多 1 位数字，别撑出屏
    snprintf(s2, sizeof s2, "进入");
  } else {
    snprintf(s1, sizeof s1, "单击");
    snprintf(s2, sizeof s2, "双击");
  }
  for (uint8_t i = 0; i < FN_COUNT; i++) {
    if (i == sel) continue;
    u8g2_DrawUTF8(&u8g2, 2, MENU_TOP + i * MENU_PITCH, FN_NAME[i]);
  }
  u8g2_DrawUTF8(&u8g2, MENU_SIDE_X, MENU_SIDE_Y1, s1);
  u8g2_DrawUTF8(&u8g2, MENU_SIDE_X, MENU_SIDE_Y2, s2);
  // 屏幕右侧画个水平 →，指着板子右侧那颗 FLASH 键（用户：斜箭头指的位置不对）
  //   只在显示"单击/双击"时画：上电那 5 s 的倒计时跟按键无关，别指。
  if (!bootMenu) {
    u8g2_DrawLine(&u8g2, 111, 11, 126, 11);
    u8g2_DrawLine(&u8g2, 126, 11, 120, 8);
    u8g2_DrawLine(&u8g2, 126, 11, 120, 14);
  }

  // ★ 高亮：**填实心块 + 黑字**，不用 XOR。
  //   XOR（setDrawColor(2)）依赖屏上现有像素，一旦某帧没刷新干净就会叠出残影、
  //   每刷一轮更乱（实测：出现两条并排的高亮带、字被切一半）⇒ 改成显式填色 ✓
  u8g2_SetDrawColor(&u8g2, 1);
  u8g2_DrawBox(&u8g2, 0, MENU_TOP + sel * MENU_PITCH - 10, MENU_BOX_W, 11);
  u8g2_SetDrawColor(&u8g2, 0);
  u8g2_DrawUTF8(&u8g2, 2, MENU_TOP + sel * MENU_PITCH, FN_NAME[sel]);
  u8g2_SetDrawColor(&u8g2, 1);
}

// 每 loop 发一行图块；有新内容就先把整屏画进缓冲，再从头一行一行发
// ★ 某一行传输里只要有字节没被 ACK，就重发这一行（不是整帧），最多 3 次
// ★ 每版内容发**两遍**（立刻一遍 + 250 ms 后补一遍，防物理层静默漏收），
//   用 contentVer/doneVer/refreshPending 保证"只补一遍"—— 早先的写法
//   (refreshArmed 无条件置位) 会**每 480 ms 一直重发**，屏永远处于半刷状态，
//   看起来就是"字上有横线/半截字"，而且一半时间采不到按键 ✗
void frameStep() {
  if (!oledOk) return;
  if (!frameBusy) {
    bool newContent = (contentVer != doneVer);
    if (!newContent) {
      if (!(refreshPending && millis() - tFrameDone > 250)) return;   // 补发的那一遍
    }
    refreshPending = false;
    frameBusy  = true;
    sendRow    = 0;
    u8g2_ClearBuffer(&u8g2);
    drawFrameContent();                 // 整屏画进缓冲（绝对坐标，画法和以前一样）
  }

  for (uint8_t attempt = 0; attempt < 3; attempt++) {
    i2cNack = 0;
    u8g2_UpdateDisplayArea(&u8g2, 0, sendRow, 16, 1);   // 只发这一行（128 字节）
    if (!i2cNack) break;                                // 这一行送对了
    nackCount++;
    Serial.printf("OLED i2c nack (total %u) row %u -> retry\n", (unsigned)nackCount, sendRow);
  }

  if (++sendRow >= TILE_ROWS) {
    frameBusy  = false;
    tFrameDone = millis();
    if (doneVer != contentVer) {        // 这版刚发完第一遍 ⇒ 安排补发一遍
      doneVer        = contentVer;
      refreshPending = true;
    }
  }
}

// 马上把一版内容发完（后面要阻塞几秒时用，比如写卡前先把"正在写卡"画出来）
void frameFlush() {
  for (uint8_t i = 0; i < 40; i++) {
    frameStep();
    if (!frameBusy && doneVer == contentVer) break;   // 这一版已经完整发过一遍
  }
}

// mm:ss
void fmtLeft(uint32_t msLeft, char *out, size_t n) {
  int32_t left = (int32_t)msLeft;
  if (left < 0) left = 0;                          // 到点那一瞬间别算出天文数字
  unsigned s = ((unsigned)left + 999) / 1000;
  snprintf(out, n, "%u:%02u", s / 60, s % 60);
}

// ── RC522 自检：版本寄存器 ＋ 天线使能位回读 ───────────────────────────────
// 只读版本号是不够的：SPI 写不进去时读回 0x00/0xFF，而"读得到但写不进"的接法
// （MISO 通、MOSI 断）也会给出非 0 版本号 ⇒ 再回读一次 TxControlReg，
// 两个 TX 使能位都为 1 才说明**写通路**也通 ✓
bool probeRc522() {
  rfid.PCD_Init();
  delay(20);
  rfidVer = rfid.PCD_ReadRegister(RC522Soft::VersionReg);
  if (rfidVer == 0x00 || rfidVer == 0xFF) {
    snprintf(errDetail, sizeof errDetail, "版本号 0x%02X", rfidVer);
    rfid.PCD_AntennaOff();             // PCD_Init() 结尾会自己开天线，失败也要关掉
    return false;
  }
  rfid.PCD_AntennaOn();
  byte tx = rfid.PCD_ReadRegister(RC522Soft::TxControlReg);
  rfid.PCD_AntennaOff();
  if ((tx & 0x03) != 0x03) {           // TX1RFEn / TX2RFEn 没置上 ⇒ MOSI 或 RST 有问题
    snprintf(errDetail, sizeof errDetail, "天线位 0x%02X", tx);
    return false;
  }
  return true;
}
void drawHwError() {
  char l3[40];
  snprintf(l3, sizeof l3, "查 SPI 线与 3V3");
  draw4("RC522 未检测到", errDetail, l3, "重试中 双击=立刻");
}

void enterHwError(const char *why, uint8_t ver) {
  rfidVer = ver;
  snprintf(errDetail, sizeof errDetail, "%s", why);
  rfid.PCD_AntennaOff();               // 出问题先关场，别留个"假装在发"的状态
  hwError = true;
  tHwRetry = millis();
  tDraw = 0;
  Serial.printf("RC522 ERROR: %s (ver 0x%02X)\n", errDetail, rfidVer);
  drawHwError();
}

// 出错屏：每 1 s 自动重试，双击立刻重试；通了就回菜单
void hwLoop(Ev e) {
  bool force = (e == EV_DOUBLE);
  if (force || millis() - tHwRetry >= HW_RETRY_MS) {
    tHwRetry = millis();
    if (probeRc522()) {
      hwError = false;
      rfid.PCD_AntennaOff();
      rfid.PCD_SetAntennaGain(rfid.RxGain_max);
      Serial.printf("RC522 OK: version 0x%02X\n", rfidVer);
      inMenu = true;
      bootMenu = false;                // ★ 恢复后**不倒计时**：5 s 自动进入只属于"刚上电"
      tMenu = millis();
      tDraw = 0;
      drawMenu();
      return;
    }
    drawHwError();
    return;
  }
  if (millis() - tDraw > 500) { tDraw = millis(); drawHwError(); }
}

// ── 进入 / 退出功能 ───────────────────────────────────────────────────────
void enterFn(uint8_t f) {
  fn = f;
  inMenu = false;
  bootMenu = false;
  ph = (f == FN_SRC) ? PH_INIT : PH_RUN;   // 场源要先"初始化"再把载波打开
  tPhase = millis();
  tPoll = millis();
  uidStr[0] = 0;
  stopWhy[0] = 0;
  wrOk = wrFail = 0;
  Serial.printf("== fn %u: %s ==\n", fn, FN_NAME[fn]);

  if (fn == FN_SRC || fn == FN_SELFTEST) {
    rfid.PCD_AntennaOff();               // 场源先别发；自检也不该发场
  } else {
    rfid.PCD_AntennaOn();                // 读卡/写卡要场
  }
  if (fn == FN_SELFTEST) stPage = 0;
}

void backToMenu() {
  rfid.PCD_AntennaOff();                 // 离开功能一律关场（省电、也避免空发）
  inMenu = true;
  bootMenu = false;                      // 从功能返回菜单 ⇒ 不再 5 s 自动进入
  tMenu = millis();
  Serial.printf("-- back to menu (countdown=%s) --\n", bootMenu ? "on" : "off");
  drawMenu();
}

// 场源的"停"：只关载波，不进菜单
void stopSrc(const char *why) {
  rfid.PCD_AntennaOff();
  ph = PH_STOPPED;
  snprintf(stopWhy, sizeof stopWhy, "%s", why);
  Serial.printf("carrier OFF (%s)\n", why);
}

// ── 按键：单击 / 双击 / 长按 ───────────────────────────────────────────────
//   用 OneButton（和 GuanDanMate v8 同一套做法）：它内部按"抖动窗口/双击窗口/长按阈值"
//   三段计时，第二下只要落在 clickTicks 内就算双击。自己手写的那版只给 400 ms 窗口，
//   实测连按经常被判成两次单击（高亮跳两格），这里交给库。
Ev  q[4];                              // 极小的环形队列（一次 loop 最多产 1 个事件）
uint8_t qHead = 0, qTail = 0;

void push(Ev e) {
  uint8_t n = (qTail + 1) % 4;
  if (n != qHead) { q[qTail] = e; qTail = n; }
}

Ev pop() {
  if (qHead == qTail) return EV_NONE;
  Ev e = q[qHead];
  qHead = (qHead + 1) % 4;
  return e;
}

OneButton btn(BTN_PIN, true, true);    // 按下为低、内部上拉
bool btnArmed = false;                 // 上电防误触（见 pollButton）

void onBtnClick()       { if (btnArmed) push(EV_SINGLE); }
void onBtnDoubleClick() { if (btnArmed) push(EV_DOUBLE); }
void onBtnLongStart()   { if (btnArmed) push(EV_LONG); }

void btnInit() {
  btn.setup(BTN_PIN, INPUT_PULLUP, true);
  btn.setDebounceTicks(DEBOUNCE_MS);
  btn.setClickTicks(DOUBLE_MS);        // 第二下在这段时间内 ⇒ 双击
  btn.setPressTicks(LONG_MS);          // 按住超过这么久 ⇒ 长按
  btn.attachClick(onBtnClick);
  btn.attachDoubleClick(onBtnDoubleClick);
  btn.attachLongPressStart(onBtnLongStart);
}

Ev pollButton() {
  uint32_t now = millis();
  btn.tick();

  // ★ 上电/复位后要先"看到按键松开并稳定 300 ms"才开始认事件。
  //   原因：复位瞬间 DTR/RTS 会把 GPIO0 拉低约 1 s，直接一刀切时间点仍会漏到
  //   一次"按下→松开"⇒ 被当成单击，高亮项被挪一格（实测日志每次复位都有 sel -> 1）
  static uint32_t tReleased = 0;
  if (!btnArmed) {
    if (digitalRead(BTN_PIN) == HIGH) {
      if (tReleased == 0) tReleased = now;
      else if (now > BOOT_GUARD_MS && now - tReleased > 300) {
        btnArmed = true;
        btn.reset();                   // 丢掉防误触期间累积的状态
        qHead = qTail;
      }
    } else {
      tReleased = 0;
    }
    return EV_NONE;
  }

  return pop();
}

// ── 菜单 ──────────────────────────────────────────────────────────────────
void menuLoop(Ev e) {
  if (e == EV_SINGLE) {
    sel = (sel + 1) % FN_COUNT;          // 三项循环
    tMenu = millis();                    // 有交互 ⇒ 5 s 自动进入重新计时
    Serial.printf("sel -> %u\n", sel);
    drawMenu();
    return;
  }
  if (e == EV_DOUBLE) {
    saveFn(sel);
    enterFn(sel);
    return;
  }
  if (bootMenu && millis() - tMenu >= MENU_AUTO_MS) {
    Serial.println("menu auto-enter");
    enterFn(sel);
    return;
  }
  if (bootMenu && millis() - tDraw > 250) {   // 上电菜单要显示 5 s 倒计时 ⇒ 定时重画
    tDraw = millis();
    drawMenu();
  }
}

// ── 功能 1：13.56MHz 信号源 ───────────────────────────────────────────────
void drawSrc() {
  char l3[40], l4[40];
  switch (ph) {
    case PH_INIT:
      draw4("13.56MHz 信号源", "正在初始化…", nullptr, nullptr);
      break;
    case PH_RUN:
      fmtLeft(RUN_MS - (millis() - tPhase), l3, sizeof l3);
      snprintf(l4, sizeof l4, "剩余 %s", l3);
      draw4("13.56MHz 信号源", "正在发射信号", l4, "单击=停 双击=菜单");
      break;
    case PH_STOPPED:
      snprintf(l3, sizeof l3, "已停 %s", stopWhy);
      draw4("13.56MHz 信号源", "载波已关闭", l3, "单击=再发射 双击=菜单");
      break;
    default:
      break;
  }
}

void srcLoop(Ev e) {
  if (e == EV_DOUBLE) { backToMenu(); return; }

  if (ph == PH_INIT) {
    if (millis() - tPhase >= SRC_INIT_MS) {
      rfid.PCD_AntennaOn();              // ★ 场从这里开始
      ph = PH_RUN;
      tPhase = millis();
      Serial.println("carrier ON (CW)");
    }
  } else if (ph == PH_RUN) {
    if (e == EV_SINGLE) {
      stopSrc("手动停止");
    } else if (millis() - tPhase >= RUN_MS) {
      stopSrc("2分钟到");                // ★ 到点必关，别让线圈一直烤着
    }
  } else if (ph == PH_STOPPED) {
    if (e == EV_SINGLE) {                // 再来一轮
      ph = PH_INIT;
      tPhase = millis();
      stopWhy[0] = 0;
    }
  }

  if (millis() - tDraw > 200) { tDraw = millis(); drawSrc(); }
}

// ── 功能 2：读卡 ──────────────────────────────────────────────────────────
void drawRead() {
  char l3[40], l4[40];
  switch (ph) {
    case PH_RUN:
      fmtLeft(RUN_MS - (millis() - tPhase), l3, sizeof l3);
      snprintf(l4, sizeof l4, "读卡中 %s", l3);
      draw4("RFID 读卡", l4, uidStr[0] ? uidStr : "等待卡片…", "单击=停 双击=菜单");
      break;
    case PH_STOPPED:
      snprintf(l3, sizeof l3, "已停 %s", stopWhy);
      draw4("RFID 读卡", l3, uidStr[0] ? uidStr : "没读到卡", "单击=再读 双击=菜单");
      break;
    default:
      break;
  }
}

void readLoop(Ev e) {
  if (e == EV_DOUBLE) { backToMenu(); return; }

  if (ph == PH_RUN) {
    if (e == EV_SINGLE) {
      rfid.PCD_AntennaOff();
      ph = PH_STOPPED;
      snprintf(stopWhy, sizeof stopWhy, "手动停止");
    } else if (millis() - tPhase >= RUN_MS) {
      rfid.PCD_AntennaOff();
      ph = PH_STOPPED;
      snprintf(stopWhy, sizeof stopWhy, "2分钟到");
    } else if (millis() - tPoll >= 120) {          // 轮询间隔别把 SPI 打满
      tPoll = millis();
      if (rfid.PICC_IsNewCardPresent() && rfid.PICC_ReadCardSerial()) {
        RC522Soft::PICC_Type t = rfid.PICC_GetType(rfid.uid.sak);
        snprintf(uidStr, sizeof uidStr, "UID:%02X%02X%02X%02X",
                 rfid.uid.uidByte[0], rfid.uid.uidByte[1],
                 rfid.uid.uidByte[2], rfid.uid.uidByte[3]);
        Serial.printf("card %s %s\n", rfid.PICC_GetTypeName(t), uidStr);

        // 顺手把第 4 块前 16 字节打到串口（屏放不下）
        uint8_t buf[18];
        byte len = sizeof(buf);
        if (rfid.PCD_Authenticate(RC522Soft::PICC_CMD_MF_AUTH_KEY_A, 4, &key_default, &rfid.uid)
            == RC522Soft::STATUS_OK &&
            rfid.MIFARE_Read(4, buf, &len) == RC522Soft::STATUS_OK) {
          Serial.print("blk4:");
          for (byte i = 0; i < 16; i++) Serial.printf(" %02X", buf[i]);
          Serial.println();
        }
        auditCard(t);                              // 体检：这卡是不是加密/只读（只打串口）
        rfid.PICC_HaltA();
        rfid.PCD_StopCrypto1();
        tDraw = 0;                                 // 立刻重画
      }
    }
  } else if (ph == PH_STOPPED && e == EV_SINGLE) {
    rfid.PCD_AntennaOn();                          // 再读一轮
    ph = PH_RUN;
    tPhase = millis();
    tPoll = millis();
    stopWhy[0] = 0;
    tDraw = 0;
  }

  if (millis() - tDraw > 200) { tDraw = millis(); drawRead(); }
}

// ── 功能 3：写卡（刷成空卡）───────────────────────────────────────────────
void drawWrite() {
  char l2[40], l3[40], l4[40];
  switch (ph) {
    case PH_RUN:
      fmtLeft(RUN_MS - (millis() - tPhase), l2, sizeof l2);
      snprintf(l4, sizeof l4, "请放卡 %s", l2);
      draw4("RFID 写卡", "正在写卡", l4, "单击=停 双击=菜单");
      break;
    case PH_ASK: {
      // 体检结论：能不能写、为什么不能写
      if (unkSec == totSec)      snprintf(l3, sizeof l3, "加密卡 密钥非出厂");
      else if (unkSec > 0)       snprintf(l3, sizeof l3, "部分加密 未知%u扇区", unkSec);
      else if (wrSec == 0)       snprintf(l3, sizeof l3, "只读卡 访问位受限");
      else                       snprintf(l3, sizeof l3, "可写 %u/%u 扇区", wrSec, totSec);
      // 可写才提示"长按"；写不了的卡让用户换卡，别让他白按
      draw4("RFID 写卡", uidStr, l3,
            (wrSec > 0) ? "长按1秒写空卡" : "换空白卡 双击=菜单");
      break;
    }
    case PH_REFUSED:
      snprintf(l2, sizeof l2, "%s", refuseWhy);
      draw4("RFID 写卡", "未写入", l2, "单击=再读 双击=菜单");
      break;
    case PH_WRITING:
      draw4("RFID 写卡", "正在写卡…", "请勿移开卡片", nullptr);
      break;
    case PH_DONE:
      if (wrSkip > 0) snprintf(l2, sizeof l2, "OK %u FAIL %u 跳%u", wrOk, wrFail, wrSkip);
      else            snprintf(l2, sizeof l2, "OK %u  FAIL %u", wrOk, wrFail);
      draw4("RFID 写卡", "写卡完成", l2, "单击=再写 双击=菜单");
      break;
    case PH_STOPPED:
      snprintf(l2, sizeof l2, "已停 %s", stopWhy);
      draw4("RFID 写卡", l2, "单击=再写 双击=菜单", nullptr);
      break;
    default:
      break;
  }
}

// ── 卡体检：判断"是不是加密卡"──────────────────────────────────────────
// 做法：对**每个扇区的 trailer** 用出厂密钥 FF..FF 认证
//   * 认证不过            ⇒ 该扇区密钥被改过（加密/个人化卡）
//   * 认证过 + 访问位=FF0780 ⇒ 出厂配置，数据块可读写
//   * 认证过 + 访问位被改   ⇒ 只读/受控
// 只读 trailer、绝不写 trailer ⇒ 安全，不会锁卡 ✓
static uint16_t sectorTrailer(RC522Soft::PICC_Type t, uint8_t s) {
  if (s < 32) return (uint16_t)s * 4 + 3;                 // 前 32 扇区：4 块/扇区
  (void)t;
  return (uint16_t)128 + (uint16_t)(s - 32) * 16 + 15;     // 4K 后 8 扇区：16 块/扇区
}

// 块号 → 扇区号（1K：4 块/扇区；4K 后 8 扇区 16 块/扇区）
static uint8_t blockSector(uint16_t b) {
  if (b < 128) return (uint8_t)(b / 4);
  return (uint8_t)(32 + (b - 128) / 16);
}
static bool secWritable(uint8_t s) { return (secWrMask[s >> 3] >> (s & 7)) & 1; }

void auditCard(RC522Soft::PICC_Type t) {
  totSec = (t == RC522Soft::PICC_TYPE_MIFARE_4K) ? 40 : 16;
  wrSec = roSec = unkSec = 0;
  memset(secWrMask, 0, sizeof secWrMask);
  uint8_t buf[18];

  for (uint8_t s = 0; s < totSec; s++) {
    uint16_t trailer = sectorTrailer(t, s);
    RC522Soft::StatusCode st = rfid.PCD_Authenticate(
        RC522Soft::PICC_CMD_MF_AUTH_KEY_A, trailer, &key_default, &rfid.uid);
    bool keyB = false;
    if (st != RC522Soft::STATUS_OK) {
      st = rfid.PCD_Authenticate(RC522Soft::PICC_CMD_MF_AUTH_KEY_B, trailer, &key_default, &rfid.uid);
      keyB = (st == RC522Soft::STATUS_OK);
    }
    if (st != RC522Soft::STATUS_OK) { unkSec++; continue; }   // 密钥不是出厂值
    byte len = sizeof(buf);
    if (rfid.MIFARE_Read(trailer, buf, &len) != RC522Soft::STATUS_OK) { unkSec++; continue; }
    bool factoryAC = (buf[6] == 0xFF && buf[7] == 0x07 && buf[8] == 0x80);
    if (factoryAC && !keyB) {
      wrSec++;
      secWrMask[s >> 3] |= (uint8_t)(1 << (s & 7));    // 这个扇区可以写
    } else {
      roSec++;
    }
  }
  Serial.printf("audit: %u sectors | 可写 %u | 访问位受限 %u | 密钥未知 %u\n",
                totSec, wrSec, roSec, unkSec);
  // 注意：这几行只走串口，不上屏 —— 但字库检查脚本会扫全部字符串，
  // 所以全角括号一律改成 ASCII，否则 check_glyphs 会报缺字形
  Serial.print("audit: 结论 = ");
  if (unkSec == totSec)      Serial.println("加密卡 (所有扇区密钥都不是出厂值)");
  else if (unkSec > 0)       Serial.println("部分加密 (部分扇区密钥被改)");
  else if (wrSec == 0)       Serial.println("只读卡 (密钥对但访问位禁止写)");
  else                       Serial.println("出厂白卡 (可写)");
}

// 把各扇区的**数据块**写 0。★ 不写块 0、不写扇区尾 —— 写错扇区尾会把卡锁死 ✗
// 失败原因分开统计：认证不过(=密钥/权限) vs 写 NACK(=访问位不允许) vs 写超时(=场太弱)
void blankCard() {
  RC522Soft::PICC_Type t = rfid.PICC_GetType(rfid.uid.sak);
  uint8_t zeros[16] = {0};
  uint16_t blocks = (t == RC522Soft::PICC_TYPE_MIFARE_1K) ? 64 : 256;
  uint16_t authA = 0, authB = 0, authFail = 0, wrOk2 = 0, wrNack = 0, wrTimeout = 0, wrOther = 0;
  uint8_t  logged = 0;
  uint16_t skipped = 0;
  wrOk = wrFail = wrSkip = 0;

  for (uint16_t b = 1; b < blocks; b++) {          // 块 0 = 厂商块，跳过
    // 扇区尾（trailer）里有密钥和访问控制位，写错卡就废了 ⇒ 必须跳过
    // 1K：16 个扇区 × 4 块；4K：前 32 扇区 ×4 块 ＋ 后 8 扇区 ×**16** 块
    // ⇒ 不能用 b % 4 一刀切 ✗
    uint16_t trailer = (b < 128) ? ((b / 4) * 4 + 3) : (128 + ((b - 128) / 16) * 16 + 15);
    if (b == trailer) continue;

    // ★ 体检就判定"写不了"的扇区直接跳过：MIFARE 认证失败后卡会静默，
    //   逐个白试只会把 47 个块全刷成 fail，把"其实有 11 个扇区可写"淹掉 ✗
    if (!secWritable(blockSector(b))) { skipped++; continue; }

    // ★ 先用 Key A；不过就试一次 Key B（有些卡只给出厂 Key B 的权限）
    RC522Soft::StatusCode st = rfid.PCD_Authenticate(
        RC522Soft::PICC_CMD_MF_AUTH_KEY_A, b, &key_default, &rfid.uid);
    if (st == RC522Soft::STATUS_OK) authA++;
    else {
      st = rfid.PCD_Authenticate(RC522Soft::PICC_CMD_MF_AUTH_KEY_B, b, &key_default, &rfid.uid);
      if (st == RC522Soft::STATUS_OK) authB++;
      else {
        authFail++;
        wrFail++;
        if (logged < 3) { Serial.printf("blk %u: auth FAIL(0x%02X)\n", b, (unsigned)st); logged++; }
        continue;
      }
    }
    RC522Soft::StatusCode w = rfid.MIFARE_Write(b, zeros, 16);
    if (w == RC522Soft::STATUS_OK) { wrOk++; wrOk2++; }
    else {
      wrFail++;
      if      (w == RC522Soft::STATUS_MIFARE_NACK) wrNack++;
      else if (w == RC522Soft::STATUS_TIMEOUT)     wrTimeout++;
      else                                          wrOther++;
      if (logged < 3) { Serial.printf("blk %u: write FAIL(0x%02X)\n", b, (unsigned)w); logged++; }
    }
  }
  Serial.printf("blank done: %u ok, %u fail, %u skipped (authA %u / authB %u / authFail %u | wrOk %u / nack %u / timeout %u / other %u)\n",
                wrOk, wrFail, skipped, authA, authB, authFail, wrOk2, wrNack, wrTimeout, wrOther);
  wrSkip = (uint8_t)skipped;
  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();
}

void writeLoop(Ev e) {
  if (e == EV_DOUBLE) { backToMenu(); return; }

  switch (ph) {
    case PH_RUN:
      if (e == EV_SINGLE) {
        rfid.PCD_AntennaOff();
        ph = PH_STOPPED;
        snprintf(stopWhy, sizeof stopWhy, "手动停止");
      } else if (millis() - tPhase >= RUN_MS) {
        rfid.PCD_AntennaOff();
        ph = PH_STOPPED;
        snprintf(stopWhy, sizeof stopWhy, "2分钟到");
      } else if (millis() - tPoll >= 200) {
        tPoll = millis();
        if (rfid.PICC_IsNewCardPresent() && rfid.PICC_ReadCardSerial()) {
          RC522Soft::PICC_Type t = rfid.PICC_GetType(rfid.uid.sak);
          if (t != RC522Soft::PICC_TYPE_MIFARE_1K && t != RC522Soft::PICC_TYPE_MIFARE_4K) {
            Serial.printf("skip %s (only MIFARE Classic)\n", rfid.PICC_GetTypeName(t));
            snprintf(uidStr, sizeof uidStr, "非Classic卡");
            rfid.PICC_HaltA();
          } else {
            snprintf(uidStr, sizeof uidStr, "UID:%02X%02X%02X%02X",
                     rfid.uid.uidByte[0], rfid.uid.uidByte[1],
                     rfid.uid.uidByte[2], rfid.uid.uidByte[3]);
            Serial.printf("card %s %s (hold to blank)\n", rfid.PICC_GetTypeName(t), uidStr);
            auditCard(t);                       // 先体检：告诉用户这卡能不能写
            ph = PH_ASK;
          }
          tDraw = 0;
        }
      }
      break;

    case PH_ASK:
      if (e == EV_LONG) {                          // ★ 只有长按才写：不可逆
        if (wrSec == 0) {                          // 加密卡/只读卡：写不了，直接说清楚原因
          snprintf(refuseWhy, sizeof refuseWhy,
                   (unkSec == totSec) ? "加密卡 密钥非出厂" : "只读卡 访问位受限");
          ph = PH_REFUSED;
          Serial.printf("blank refused: %s (writable %u/%u, key unknown %u)\n",
                        refuseWhy, wrSec, totSec, unkSec);
          tDraw = 0;
          while (pop() != EV_NONE) {}
          break;
        }
        ph = PH_WRITING;
        drawWrite();                               // 先把提示画出来，再阻塞几秒
        frameFlush();                              // 分页模式下必须显式刷完，否则屏上还是旧画面
        blankCard();
        ph = PH_DONE;
        tDraw = 0;
        while (pop() != EV_NONE) {}                // 丢掉写卡期间攒下的按键
      } else if (e == EV_SINGLE) {                 // 取消本次，继续等卡
        rfid.PICC_HaltA();
        uidStr[0] = 0;
        ph = PH_RUN;
        tPoll = millis();
        tDraw = 0;
      }
      break;

    case PH_DONE:
    case PH_REFUSED:
    case PH_STOPPED:
      if (e == EV_SINGLE) {                        // 再来一轮
        rfid.PCD_AntennaOn();
        ph = PH_RUN;
        tPhase = millis();
        tPoll = millis();
        uidStr[0] = 0;
        stopWhy[0] = 0;
        refuseWhy[0] = 0;
        tDraw = 0;
      }
      break;

    default:
      break;
  }

  // 2 分钟到点：ASK/DONE 阶段原来没有超时 ⇒ 会一直开着场 ✗ 这里补上
  if (ph != PH_WRITING && ph != PH_STOPPED && millis() - tPhase >= RUN_MS) {
    rfid.PCD_AntennaOff();
    if (ph != PH_DONE) {                 // DONE 阶段保留结果，只关场
      ph = PH_STOPPED;
      snprintf(stopWhy, sizeof stopWhy, "2分钟到");
    }
    tDraw = 0;
  }

  if (millis() - tDraw > 200) { tDraw = millis(); drawWrite(); }
}

// ── 功能 4：硬件自检（虚焊 / 接线排查专用）────────────────────────────────
//   单击 = 换页；双击 = 回菜单。5 页：
//     0  内部回读 D0 ＋ D4<->D0 回环 ＋ RC522 版本
//     1..4 让 SCK / MOSI / SDA / MISO 轮流输出 250 Hz 方波
//          （万用表 DC 档量模块对应针：≈1.6 V 通，0 V 断 —— 不依赖任何软件判断）

// 自检用的位操作（与库里同款，只走"回环/方波"这些不经过 RC522 的场景）
uint8_t softXfer(uint8_t d) {
  uint8_t in = 0;
  for (uint8_t i = 0; i < 8; i++) {
    digitalWrite(MOSI_PIN, (d & 0x80) ? HIGH : LOW); d <<= 1;
    delayMicroseconds(2);
    digitalWrite(SCK_PIN, HIGH);
    delayMicroseconds(2);
    in <<= 1; if (digitalRead(MISO_PIN)) in |= 1;
    digitalWrite(SCK_PIN, LOW);
    delayMicroseconds(2);
  }
  return in;
}

const char *ST_TITLE[5] = { "硬件自检 1/5", "硬件自检 2/5", "硬件自检 3/5",
                            "硬件自检 4/5", "硬件自检 5/5" };
const char *ST_LINE2[5] = { nullptr, "SCK toggling", "MOSI toggling",
                            "SDA toggling", "MISO driving" };
const char *ST_LINE3[5] = { nullptr, "measure SCK pin", "measure MOSI pin",
                            "measure SDA pin", "measure MISO pin" };

void drawSelftest() {
  char l2[40], l3[40], l4[40];
  if (stPage == 0) {
    // T1：D0 自身写读（纯芯片内部，不需要任何外部导线）
    pinMode(MISO_PIN, OUTPUT);
    digitalWrite(MISO_PIN, HIGH); int r1 = digitalRead(MISO_PIN);
    digitalWrite(MISO_PIN, LOW);  int r0 = digitalRead(MISO_PIN);
    pinMode(MISO_PIN, INPUT);
    bool t1 = (r1 == 1 && r0 == 0);

    // T2：D4 -> D0 回环（需要一根短接线；CS 高，RC522 不参与）
    pinMode(MOSI_PIN, OUTPUT);
    pinMode(SCK_PIN, OUTPUT);
    pinMode(SS_PIN, OUTPUT);
    digitalWrite(SS_PIN, HIGH);
    digitalWrite(SCK_PIN, LOW);
    digitalWrite(MOSI_PIN, LOW);
    uint8_t a = softXfer(0x5A), b = softXfer(0xA5), c = softXfer(0x3C);
    bool t2 = (a == 0x5A && b == 0xA5 && c == 0x3C);

    // T3：RC522 版本（走库里的软 SPI）
    uint8_t ver = rfid.PCD_ReadRegister(RC522Soft::VersionReg);

    snprintf(l2, sizeof l2, "T1 D0 io : %s", t1 ? "OK" : "FAIL");
    snprintf(l3, sizeof l3, "T2 loop : %s", t2 ? "OK" : "FAIL");
    snprintf(l4, sizeof l4, "T3 VER  : 0x%02X", ver);
  } else {
    snprintf(l2, sizeof l2, "%s", ST_LINE2[stPage]);
    snprintf(l3, sizeof l3, "%s", ST_LINE3[stPage]);
    snprintf(l4, sizeof l4, "1.6V=ok 0V=bad");
  }
  draw4(ST_TITLE[stPage], l2, l3, l4);
}

void stLoop(Ev e) {
  if (e == EV_DOUBLE) {                 // 自检动过 SPI 脚 ⇒ 回菜单前把芯片复位一次
    if (probeRc522()) backToMenu();
    else enterHwError("自检后失联", rfidVer);
    return;
  }
  if (e == EV_SINGLE) {
    stPage = (stPage + 1) % 5;
    tDraw = 0;
  }

  // 方波页：对应的脚要设成输出
  uint32_t now = millis();
  bool sq = ((now / 2) & 1) != 0;
  if (stPage == 1) { pinMode(SCK_PIN, OUTPUT);  digitalWrite(SCK_PIN, sq); }
  if (stPage == 2) { pinMode(MOSI_PIN, OUTPUT); digitalWrite(MOSI_PIN, sq); }
  if (stPage == 3) { pinMode(SS_PIN, OUTPUT);   digitalWrite(SS_PIN, sq); }
  if (stPage == 4) { pinMode(MISO_PIN, OUTPUT); digitalWrite(MISO_PIN, sq); }

  if (millis() - tDraw > 500) { tDraw = millis(); drawSelftest(); }
}

// ── main ──────────────────────────────────────────────────────────────────
// 板载屏的 I²C 线序（GPIO12/14 谁是 SDA）和地址 0x3C/0x3D 都要试出来
//   ★ 实测这块 HW-364B 是 **SDA=GPIO14(D5) / SCL=GPIO12(D6)**、地址 0x3C ⇒ 先试这组
//   每换一组都要重新 INPUT_PULLUP：第一组扫失败会把两脚留在开漏无上拉的状，第二组就再也报不上来 ✗
// ★★ I²C 总线恢复：ESP 若在**刷屏刷到一半**被复位（改代码/按 RST/串口 DTR 复位都算），
//   从机可能一直拉着 SDA 等时钟 ⇒ 之后地址阶段永远不 ACK，看起来像"屏没插"。
//   按规范先敲最多 9 个 SCL 再补一个 STOP，把总线拉回空闲（标准做法，代价只有几微秒）。
static void i2cBusRecover(uint8_t sda, uint8_t scl) {
  pinMode(sda, INPUT_PULLUP);
  pinMode(scl, OUTPUT);
  digitalWrite(scl, HIGH);
  delayMicroseconds(10);
  if (digitalRead(sda) == LOW) {
    for (uint8_t i = 0; i < 9 && digitalRead(sda) == LOW; i++) {
      digitalWrite(scl, LOW);  delayMicroseconds(5);
      digitalWrite(scl, HIGH); delayMicroseconds(5);
    }
    pinMode(sda, OUTPUT);                 // 手工补一个 STOP：SCL 高电平期间 SDA 由低变高
    digitalWrite(sda, LOW);  delayMicroseconds(5);
    digitalWrite(scl, HIGH); delayMicroseconds(5);
    digitalWrite(sda, HIGH); delayMicroseconds(5);
    pinMode(sda, INPUT_PULLUP);
  }
  digitalWrite(scl, HIGH);
}

// ★ 自己按位的地址探测（不走 Wire）：和 U8g2 的软 I²C 同一套时序 ⇒ 探测通过就等于
//   真的能刷屏。实测这块板用 Wire 探测**时好时坏**（同一版固件这次 0x3C、下次"没屏"，
//   连带整屏不画）⇒ 干脆不要这条依赖（`#include <Wire.h>` 也删了）。
static bool i2cProbeAddr(uint8_t sda, uint8_t scl, uint8_t addr) {
  pinMode(sda, OUTPUT); digitalWrite(sda, HIGH);
  pinMode(scl, OUTPUT); digitalWrite(scl, HIGH);
  delayMicroseconds(5);
  digitalWrite(sda, LOW);  delayMicroseconds(5);     // START：SCL 高电平期间 SDA 下拉
  digitalWrite(scl, LOW);  delayMicroseconds(5);
  uint8_t b = (uint8_t)(addr << 1);
  for (uint8_t i = 0; i < 8; i++) {
    digitalWrite(sda, (b & 0x80) ? HIGH : LOW);
    b <<= 1;
    delayMicroseconds(5);
    digitalWrite(scl, HIGH); delayMicroseconds(5);
    digitalWrite(scl, LOW);  delayMicroseconds(5);
  }
  pinMode(sda, INPUT_PULLUP);                        // 第 9 个时钟读 ACK（低 = 有人应答）
  delayMicroseconds(5);
  digitalWrite(scl, HIGH); delayMicroseconds(5);
  bool ack = (digitalRead(sda) == LOW);
  digitalWrite(scl, LOW); delayMicroseconds(5);
  pinMode(sda, OUTPUT); digitalWrite(sda, LOW);      // STOP：SCL 高电平期间 SDA 上拉
  delayMicroseconds(5);
  digitalWrite(scl, HIGH); delayMicroseconds(5);
  digitalWrite(sda, HIGH); delayMicroseconds(5);
  pinMode(sda, INPUT_PULLUP);
  return ack;
}

// ★★ 自己写的软件 I²C 字节层：和 U8g2 自带的 `u8x8_byte_sw_i2c` 唯一区别是**查 ACK**。
//   自带的那个不看 ACK：屏漏收一个字节，这一页就整页错位，而且**完全看不出来**
//   （实测：菜单里整行文字消失、只剩高亮条最上面 2-3 行像素）✗
//   这里任何一次 NACK 都置 i2cNack，由 frameStep() 把整帧重发一遍。
//   输出用推挽（和 U8g2 自带的 sw I²C 一样，总线上只有一个从机）；只有在读 ACK
//   的那一位才把 SDA 放开成上拉输入。
static inline void i2cHigh(uint8_t p) { digitalWrite(p, HIGH); pinMode(p, OUTPUT); }
static inline void i2cLow(uint8_t p)  { digitalWrite(p, LOW);  pinMode(p, OUTPUT); }

static void i2cStart() {
  i2cHigh(oledSda); i2cHigh(oledScl); delayMicroseconds(4);
  i2cLow(oledSda);  delayMicroseconds(4);
  i2cLow(oledScl);  delayMicroseconds(4);
}

static void i2cStop() {
  i2cLow(oledSda);  delayMicroseconds(4);
  i2cHigh(oledScl); delayMicroseconds(4);
  i2cHigh(oledSda); delayMicroseconds(4);
}

static bool i2cWriteByte(uint8_t b) {
  for (uint8_t i = 0; i < 8; i++) {
    if (b & 0x80) i2cHigh(oledSda); else i2cLow(oledSda);
    b <<= 1;
    delayMicroseconds(3);
    i2cHigh(oledScl); delayMicroseconds(4);
    i2cLow(oledScl);  delayMicroseconds(3);
  }
  pinMode(oledSda, INPUT_PULLUP);      // 放开 SDA，第 9 个时钟读 ACK（低 = 应答）
  delayMicroseconds(4);
  i2cHigh(oledScl); delayMicroseconds(5);
  bool ack = (digitalRead(oledSda) == LOW);
  i2cLow(oledScl);
  return ack;
}

// 交给 U8g2 的字节过程（替换 u8x8_byte_arduino_sw_i2c）
static uint8_t u8x8_byte_ack_i2c(u8x8_t *u8x8, uint8_t msg, uint8_t arg_int, void *arg_ptr) {
  switch (msg) {
    case U8X8_MSG_BYTE_INIT:
      return 1;
    case U8X8_MSG_BYTE_START_TRANSFER:
      i2cStart();
      if (!i2cWriteByte((uint8_t)u8x8_GetI2CAddress(u8x8))) i2cNack = 1;
      return 1;
    case U8X8_MSG_BYTE_SEND: {
      uint8_t *p = (uint8_t *)arg_ptr;
      while (arg_int--) if (!i2cWriteByte(*p++)) i2cNack = 1;
      return 1;
    }
    case U8X8_MSG_BYTE_END_TRANSFER:
      i2cStop();
      return 1;
    default:
      return 0;
  }
}

void oledInit() {
  const uint8_t cand[2][2] = { { OLED_PIN_B, OLED_PIN_A }, { OLED_PIN_A, OLED_PIN_B } };
  // ★ 探测做多轮：这块板有虚焊底子，ACK 偶发不来 ⇒ 只扫一遍会误判成"没屏"，
  //   整屏就不画了。3 轮 × 2 种线序，每轮之间松 60 ms 让总线复位。
  for (uint8_t round = 0; round < 3 && !oledOk; round++) {
    for (uint8_t i = 0; i < 2 && !oledOk; i++) {
      i2cBusRecover(cand[i][0], cand[i][1]);
      pinMode(cand[i][0], INPUT_PULLUP);
      pinMode(cand[i][1], INPUT_PULLUP);
      delay(5);
      for (uint8_t a = 0x3C; a <= 0x3D; a++) {
        if (i2cProbeAddr(cand[i][0], cand[i][1], a)) {
          oledAddr = a;
          oledSda = cand[i][0];
          oledScl = cand[i][1];
          oledOk = true;
          break;
        }
      }
    }
    if (!oledOk) delay(60);
  }
  if (!oledOk) {                        // 屏不通不影响发场/读卡，只在串口提示
    Serial.println("OLED: nothing on GPIO12/14 (0x3C/0x3D) -> screen stays dark");
    return;
  }
  Serial.printf("OLED: 0x%02X  SDA=GPIO%u  SCL=GPIO%u\n", oledAddr, oledSda, oledScl);

  // ★ 用**整屏缓冲** ＋ **自己写的软 I²C（逐字节查 ACK）**：
  //   * 不用 Wire：U8g2 的硬件 I²C 通道每次传输都会用 bus_clock 覆盖 Wire.setClock()，
  //     而且这块板的 Wire 连地址探测都时好时坏（实测同一版固件这次 0x3C、下次"没屏"）✗
  //   * 不用 U8g2 自带的软 I²C：它不看 ACK，漏收字节就静默留在屏上（整行文字消失）✗
  //   * 发送按行图块切（见 frameStep），画法仍是整屏绝对坐标
  pinMode(oledSda, INPUT_PULLUP);
  pinMode(oledScl, INPUT_PULLUP);
#if OLED_SH1106
  u8g2_Setup_sh1106_i2c_128x64_noname_f(&u8g2, U8G2_R0, u8x8_byte_ack_i2c, u8x8_gpio_and_delay_arduino);
#else
  u8g2_Setup_ssd1306_i2c_128x64_noname_f(&u8g2, U8G2_R0, u8x8_byte_ack_i2c, u8x8_gpio_and_delay_arduino);
#endif
  u8g2_SetI2CAddress(&u8g2, (uint8_t)(oledAddr << 1));
  i2cNack = 0;
  u8g2_InitDisplay(&u8g2);
  u8g2_SetPowerSave(&u8g2, 0);
  u8g2_ClearBuffer(&u8g2);
  uint32_t t0 = millis();                // 量一次整屏花多久，供排查参考
  u8g2_SendBuffer(&u8g2);
  Serial.printf("OLED frame: %lu ms (整屏 1024 B), nack=%u\n",
                (unsigned long)(millis() - t0), (unsigned)nackCount);
}

void setup() {
  Serial.begin(115200);
  Serial.println("\nRC522 脱机多用场源 (软 SPI)");
  btnInit();                             // FLASH 键：OneButton 内部上拉，按下为低

  oledInit();

  memset(key_default.keyByte, 0xFF, sizeof(key_default.keyByte));   // 出厂密钥


  loadFn();
  tMenu = millis();
  tDraw = 0;
  inMenu = true;
  bootMenu = true;                       // ★ 全固件只有这里置 true：倒计时自动进入只发生在开机后

  if (!probeRc522()) {                   // ★ 没接上就上屏报错，而不是"假装在发场"
    hwError = true;                      // errDetail 已由 probeRc522 填好
    tHwRetry = millis();
    Serial.printf("RC522Soft ERROR: %s\n", errDetail);
    drawHwError();
  } else {
    rfid.PCD_AntennaOff();               // 先别发场，等用户选
    rfid.PCD_SetAntennaGain(rfid.RxGain_max);
    Serial.printf("RC522Soft version: 0x%02X\n", rfidVer);
    drawMenu();
  }
}

void loop() {
  // ★ 启动摘要补打一次：复位瞬间 CH340 会掉线 ~0.3 s，正好把 setup() 里的 banner 吞掉
  //   （实测：手动复位后串口只剩 5 s 后的 "menu auto-enter"）⇒ 这里再打一遍关键状态
  static bool bootSummaryDone = false;
  if (!bootSummaryDone && millis() > 1200) {
    bootSummaryDone = true;
    Serial.printf("[boot] sel=%u oled=%s", (unsigned)sel, oledOk ? "ok" : "none");
    if (oledOk) Serial.printf(" 0x%02X SDA=%u SCL=%u", oledAddr, oledSda, oledScl);
    Serial.printf(" rc522=0x%02X i2c_nack=%u\n", rfidVer, (unsigned)nackCount);
  }

  frameStep();                         // 屏：每次 loop 推一页（~23 ms），别挡住按键采样

  Ev e = pollButton();

  if (hwError) {                       // 硬件错误屏：自动重试 / 双击立刻重试
    hwLoop(e);
    return;
  }

  // 运行中复查：接线被扯掉时屏上要立刻能看出来，别让"正在发射"一直挂着
  // （自检页把 SPI 脚当方波用 ⇒ 跳过复查，否则两边抢脚）
  if (fn != FN_SELFTEST && millis() - tHealth > HEALTH_MS) {
    tHealth = millis();
    uint8_t v = rfid.PCD_ReadRegister(RC522Soft::VersionReg);
    if (v == 0x00 || v == 0xFF) {
      enterHwError("运行中失联", v);
      return;
    }
  }

  if (inMenu) {
    menuLoop(e);
    return;
  }
  switch (fn) {
    case FN_SRC:      srcLoop(e);   break;
    case FN_READ:     readLoop(e);  break;
    case FN_WRITE:    writeLoop(e); break;
    case FN_SELFTEST: stLoop(e);    break;
    default:          backToMenu(); break;
  }
}
