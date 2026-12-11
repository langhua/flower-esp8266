# -*- coding: utf-8 -*-
r"""串口日志（本仓推荐用法）—— 2026-12-11 定，踩过一次坑。

坑在哪：**有些终端在读串口时会改动 DTR/RTS**。这块 HW-364B 的 DTR→GPIO0、RTS→EN
（标准 NodeMCU 自动复位电路），一旦 DTR 被拉低，芯片会停在**下载模式**，于是
"板子在跑、屏也正常，但串口一个字节都收不到" —— 很容易误判成 TX 断线／虚焊 ✗。

本脚本的做法：**先**把 dtr/rts 都设为 False，**再** open，全程不动这两根线（除非 -r）。

用法：
    pip install pyserial
    python tools\serial_log.py COM10
    python tools\serial_log.py COM10 -b 9600 -t 30
    python tools\serial_log.py COM10 -r          # 先按 RTS 复位一次再收（能看到启动日志）
"""
import argparse
import sys
import time

try:
    import serial
except ImportError:
    sys.exit("需要 pyserial：pip install pyserial")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("port")
    ap.add_argument("-b", "--baud", type=int, default=115200)
    ap.add_argument("-t", "--seconds", type=float, default=15.0)
    ap.add_argument("-r", "--reset", action="store_true", help="用 RTS 复位一次（NodeMCU 接线）")
    args = ap.parse_args()

    s = serial.Serial()
    s.port = args.port
    s.baudrate = args.baud
    s.timeout = 0.2
    s.dtr = False          # ★ 必须在 open 之前：DTR 低会让 GPIO0 变低 ⇒ 下载模式
    s.rts = False
    s.open()
    time.sleep(0.3)
    s.reset_input_buffer()

    if args.reset:
        # ★ 不要 close 再 reopen：一关一开正好把复位后头几百毫秒的启动日志吞掉
        #   （实测只剩 5 s 后才打的 "menu auto-enter"，banner 全没了）。
        #   复位时 CH340 可能短暂掉线 ⇒ 让下面的读循环去重连。
        s.rts = True
        time.sleep(0.15)
        s.rts = False

    print("# %s @ %d 8N1  收 %.0f 秒（Ctrl+C 结束）" % (args.port, args.baud, args.seconds))
    t0 = time.time()
    got = 0
    try:
        while time.time() - t0 < args.seconds:
            try:
                data = s.read(512)
            except Exception as e:               # 端口被拔/复位时 CH340 可能短暂消失
                if not getattr(s, "is_open", True):
                    print("# 读失败: %s（重连中）" % e)
                try:
                    s.close()
                except Exception:
                    pass
                for _ in range(40):              # 尽快抢回端口：慢一点启动日志就被吞掉了
                    try:
                        s = serial.Serial()
                        s.port = args.port
                        s.baudrate = args.baud
                        s.timeout = 0.2
                        s.dtr = False
                        s.rts = False
                        s.open()
                        break
                    except Exception:
                        time.sleep(0.02)
                continue
            if data:
                got += len(data)
                sys.stdout.write(data.decode("utf-8", "replace"))
                sys.stdout.flush()
    except KeyboardInterrupt:
        pass
    finally:
        s.close()

    print("\n# 共 %d 字节" % got)
    if got == 0:
        print("# 一个字节都没收到：先确认没有别的程序占着串口，")
        print("# 再用 -r 复位看启动日志；若复位也没输出，才去怀疑 TX/RX 硬件。")


if __name__ == "__main__":
    main()
