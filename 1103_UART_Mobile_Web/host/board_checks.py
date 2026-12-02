# -*- coding: utf-8 -*-
"""Real-board protocol checks: T6 (illegal date) and 0xFF resynchronisation.

Usage: python board_checks.py COM7
"""
import sys
import time

sys.path.insert(0, r"C:\Users\Lenovo\Documents\deepseek-harness\default-workspace\stm32-lab\Spark_DHT11_Web\host")
from win_serial import Serial  # noqa: E402


def read_lines(ser, seconds):
    buf = b""
    end = time.time() + seconds
    while time.time() < end:
        buf += ser.read(256)
    return [l for l in buf.decode("ascii", "replace").replace("\r", "").split("\n") if l.strip()]


def main(port):
    ser = Serial(port, 115200, timeout=0.2)
    print("已打开", port)

    # ---- T6: month = 0x0D = 13 (illegal) -------------------------------
    print("\n[T6] 发送非法整包 1A 0D 01 02 0F 15 19（月=13）")
    ser.write(b"\xff")
    ser.write(bytes([0x1A, 0x0D, 0x01, 0x02, 0x0F, 0x15, 0x19]))
    ser.flush()
    lines = read_lines(ser, 1.5)
    print("  返回：", " | ".join(lines))
    print("  判定：", "通过（应出现 TIME,ERR,1）" if any(l == "TIME,ERR,1" for l in lines)
          else "!! 未看到 TIME,ERR,1")

    # ---- 错位重同步：先发 3 字节，再 0xFF 探测，再发合法整包 --------------
    now = time.localtime()
    pkt = bytes([now.tm_year - 2000, now.tm_mon, now.tm_mday,
                 (now.tm_wday + 1), now.tm_hour, now.tm_min, now.tm_sec])
    print("\n[RESYNC] 先发半包 1A 0C 01，再发 FF，再发合法包", pkt.hex(" ").upper())
    ser.write(bytes([0x1A, 0x0C, 0x01]))
    ser.flush()
    time.sleep(0.1)
    ser.write(b"\xff")
    ser.flush()
    time.sleep(0.1)
    ser.write(pkt)
    ser.flush()
    lines = read_lines(ser, 1.5)
    print("  返回：", " | ".join(lines))
    ok = any(l.startswith("TIME,OK") for l in lines)
    probe = any(l == "ACK,255" for l in lines)
    print("  判定：", "通过（ACK,255 后重新组包成功）" if (ok and probe)
          else "!! 探针=%s 校时=%s" % (probe, ok))

    # ---- 收尾：再校一次正确时间，保证板子是准的 --------------------------
    ser.close()
    print("\n完成")


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "COM7")
