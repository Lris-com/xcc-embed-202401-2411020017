#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Spark DHT11 Web gateway — serial to HTTP bridge for the STM32F407 experiment.

The development board keeps doing its local job (LCD clock, DHT11, TIM6/TIM7,
PE0..PE2).  USART1 carries one ASCII line per event; this program is the
"computer" part of the experiment:

    STM32 --USART1/USB--> this gateway --HTTP 8765--> phone / PC browser

Responsibilities
    1. read and fully parse the business protocol (BOOT / ENV / ERR / ACK / TIME),
    2. keep the latest valid sample and the wall-clock time it was received,
    3. serve the cached data to the web page, which polls once per second
       (the serial port is never reopened per request),
    4. send the seven downlink bytes after a 0xFF resynchronisation probe and
       report the device's TIME,OK / TIME,ERR confirmation,
    5. mark data as expired after 7 s without a valid sample and survive a
       disconnect by reconnecting to the same port.

Usage
    python gateway.py --list                 # list serial ports
    python gateway.py --port COM5            # normal run
    python gateway.py --simulate             # no hardware: built-in simulator
    python gateway.py --simulate --http-port 8765 --open

Requires pyserial only for real hardware; the simulator needs nothing.
"""

from __future__ import annotations

import argparse
import json
import math
import os
import socket
import sys
import threading
import time
from collections import deque
from datetime import datetime, timedelta
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from typing import Any, Dict, List, Optional
from urllib.parse import urlparse

HERE = os.path.dirname(os.path.abspath(__file__))
WEB_DIR = os.path.join(HERE, "web")

VERSION = "1.0"
EXPIRY_S = 7.0          # no valid sample for longer than this -> expired
HISTORY_MAX = 180       # requirement: at most 180 samples, RAM only
LINK_ALIVE_S = 7.0      # no line at all for longer -> link considered dead

ISO_FMT = "%Y-%m-%d %H:%M:%S"


def now_iso() -> str:
    return datetime.now().strftime(ISO_FMT)


# ---------------------------------------------------------------------------
# Protocol parsing (kept independent from the transport and from HTTP)
# ---------------------------------------------------------------------------

class ParseError(ValueError):
    """A line that claims to be a protocol message but is not one."""


def _int(text: str, name: str) -> int:
    try:
        return int(text, 10)
    except (TypeError, ValueError):
        raise ParseError("field %s is not an integer: %r" % (name, text))


def _days_in_month(year: int, month: int) -> int:
    if month == 2:
        leap = (year % 4 == 0 and year % 100 != 0) or (year % 400 == 0)
        return 29 if leap else 28
    return (31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31)[month - 1]


def _check_datetime(date_s: str, time_s: str) -> Dict[str, Any]:
    try:
        y_s, m_s, d_s = date_s.split("-")
        hh_s, mm_s, ss_s = time_s.split(":")
        year, month, day = int(y_s), int(m_s), int(d_s)
        hour, minute, second = int(hh_s), int(mm_s), int(ss_s)
    except ValueError:
        raise ParseError("bad date/time: %r %r" % (date_s, time_s))
    if not (2000 <= year <= 2099):
        raise ParseError("year out of range")
    if not (1 <= month <= 12):
        raise ParseError("month out of range")
    if not (1 <= day <= _days_in_month(year, month)):
        raise ParseError("day out of range")
    if not (0 <= hour <= 23 and 0 <= minute <= 59 and 0 <= second <= 59):
        raise ParseError("time out of range")
    return {
        "year": year, "month": month, "day": day,
        "hour": hour, "minute": minute, "second": second,
        "datetime": "%04d-%02d-%02d %02d:%02d:%02d" % (year, month, day, hour, minute, second),
    }


def parse_line(line: str) -> Dict[str, Any]:
    """Parse one uplink line. Raises ParseError for a malformed message."""
    parts = line.strip().split(",")
    kind = parts[0] if parts else ""

    if kind == "BOOT" and len(parts) == 3:
        return {"type": "BOOT", "ver": parts[1], "up_s": _int(parts[2], "up_s")}

    if kind == "ENV" and len(parts) == 9:
        seq = _int(parts[1], "seq")
        up_s = _int(parts[2], "up_s")
        dt = _check_datetime(parts[3], parts[4])
        week = _int(parts[5], "week")
        temp_x10 = _int(parts[6], "temp")
        humi_x10 = _int(parts[7], "humi")
        st = _int(parts[8], "st")
        if not (1 <= week <= 7):
            raise ParseError("week out of range")
        if not (-400 <= temp_x10 <= 800):
            raise ParseError("temperature out of range")
        if not (0 <= humi_x10 <= 1000):
            raise ParseError("humidity out of range")
        if st not in (0, 1):
            raise ParseError("st out of range")
        return {
            "type": "ENV", "seq": seq, "up_s": up_s, "week": week,
            "temp_x10": temp_x10, "temp_c": round(temp_x10 / 10.0, 1),
            "humi_x10": humi_x10, "humi_rh": round(humi_x10 / 10.0, 1),
            "st": st, "dev_time": dt["datetime"],
            "dev_date": parts[3], "dev_clock": parts[4],
        }

    if kind == "ERR" and len(parts) == 4:
        code = _int(parts[1], "code")
        return {"type": "ERR", "code": code, "up_s": _int(parts[2], "up_s"),
                "seq": _int(parts[3], "seq")}

    if kind == "ACK" and len(parts) == 2:
        value = _int(parts[1], "byte")
        if not (0 <= value <= 255):
            raise ParseError("ack out of range")
        return {"type": "ACK", "byte": value}

    if kind == "TIME" and len(parts) >= 2:
        if parts[1] == "OK" and len(parts) == 5:
            dt = _check_datetime(parts[2], parts[3])
            week = _int(parts[4], "week")
            return {"type": "TIME_OK", "week": week, "device_time": dt["datetime"]}
        if parts[1] == "ERR" and len(parts) == 3:
            return {"type": "TIME_ERR", "code": _int(parts[2], "code")}
        raise ParseError("bad TIME message")

    raise ParseError("unknown message type: %r" % kind)


ERR_TEXT = {
    1: "无应答/脉冲不足",
    2: "脉宽越界",
    3: "校验和错误",
}
TIME_ERR_TEXT = {
    1: "月份越界",
    2: "日期越界",
    3: "星期越界",
    4: "小时越界",
    5: "分钟越界",
    6: "秒越界",
}


# ---------------------------------------------------------------------------
# Shared state: latest sample, history, link statistics, sync result
# ---------------------------------------------------------------------------

class Store:
    def __init__(self) -> None:
        self.lock = threading.Lock()
        self.started = time.time()
        self.started_mono = time.monotonic()
        self.latest: Optional[Dict[str, Any]] = None   # last valid sample
        self.latest_held: Optional[Dict[str, Any]] = None  # last ST=1 sample
        self.last_recv_mono: Optional[float] = None    # when the last ENV arrived
        self.last_line_mono: Optional[float] = None
        self.history: deque = deque(maxlen=HISTORY_MAX)
        self.stats = {
            "lines": 0, "env": 0, "env_held": 0, "err": 0, "ack": 0,
            "time_ok": 0, "time_err": 0, "parse_errors": 0, "unknown": 0,
        }
        self.device = {"fw": None, "boot_time": None, "up_s": 0}
        self.sensor_ok = True
        self.sensor_code = 0
        self.sensor_since: Optional[str] = None
        self.sync = {
            "state": "idle", "pc_time": None, "device_time": None,
            "code": None, "msg": "尚未校时", "sent_at": None, "confirmed_at": None,
            "probe_acks": 0,
        }
        self.mode = "sim"
        self.port_name = "SIM"
        self.link_open = False
        self.reconnects = 0
        self.http_port = 8765
        self.lan_ip = "127.0.0.1"

    # -- link ---------------------------------------------------------------
    def set_link(self, open_: bool, mode: str, port: Optional[str]) -> None:
        with self.lock:
            if self.link_open and not open_ and mode == self.mode:
                self.reconnects += 1
            self.link_open = open_
            self.mode = mode
            if port:
                self.port_name = port

    def on_line(self, raw: str) -> None:
        raw = raw.strip()
        if not raw:
            return
        mono = time.monotonic()
        wall = now_iso()
        try:
            msg = parse_line(raw)
        except ParseError:
            with self.lock:
                self.stats["lines"] += 1
                self.stats["parse_errors"] += 1
            return
        with self.lock:
            self.stats["lines"] += 1
            self.last_line_mono = mono
            kind = msg["type"]
            if kind == "ENV":
                self._apply_env(msg, mono, wall)
            elif kind == "ERR":
                self.stats["err"] += 1
                self.sensor_ok = False
                self.sensor_code = msg["code"]
                self.sensor_since = wall
            elif kind == "ACK":
                self.stats["ack"] += 1
                if msg["byte"] == 0xFF:
                    self.sync["probe_acks"] += 1
            elif kind == "BOOT":
                self.device["fw"] = msg["ver"]
                self.device["boot_time"] = wall
                self.sync["state"] = "idle"
                self.sync["msg"] = "设备已复位，等待校时"
            elif kind == "TIME_OK":
                self.stats["time_ok"] += 1
                self.sync.update({
                    "state": "ok", "device_time": msg["device_time"], "code": None,
                    "msg": "设备已确认校时", "confirmed_at": wall,
                })
            elif kind == "TIME_ERR":
                self.stats["time_err"] += 1
                reason = TIME_ERR_TEXT.get(msg["code"], "未知错误 %s" % msg["code"])
                self.sync.update({
                    "state": "rejected", "device_time": None, "code": msg["code"],
                    "msg": "设备拒绝整包：%s" % reason, "confirmed_at": wall,
                })
            else:  # pragma: no cover - parse_line covers every type
                self.stats["unknown"] += 1

    def _apply_env(self, msg: Dict[str, Any], mono: float, wall: str) -> None:
        self.device["up_s"] = msg["up_s"]
        sample = {
            "seq": msg["seq"], "up_s": msg["up_s"], "dev_time": msg["dev_time"],
            "week": msg["week"], "temp_c": msg["temp_c"], "temp_x10": msg["temp_x10"],
            "humi_rh": msg["humi_rh"], "humi_x10": msg["humi_x10"],
            "st": msg["st"], "recv_time": wall,
        }
        if msg["st"] == 0:
            self.stats["env"] += 1
            self.sensor_ok = True
            self.sensor_code = 0
            self.latest = sample
            self.last_recv_mono = mono
            self.history.append({
                "t": wall, "seq": msg["seq"], "dev_time": msg["dev_time"],
                "temp_c": msg["temp_c"], "humi_rh": msg["humi_rh"],
            })
        else:
            # Sensor failed: keep the last valid values, flag them as held.
            self.stats["env_held"] += 1
            self.sensor_ok = False
            sample["held"] = True
            self.latest_held = sample

    # -- views --------------------------------------------------------------
    def state(self) -> Dict[str, Any]:
        mono = time.monotonic()
        with self.lock:
            sample = None
            if self.latest is not None:
                age = mono - (self.last_recv_mono or mono)
                expired = age > EXPIRY_S
                sample = dict(self.latest)
                sample.update({
                    "age_s": round(age, 2),
                    "expired": expired,
                    "fresh": (not expired) and self.sensor_ok,
                    "recv_time": self.latest["recv_time"],
                })
            link_age = None
            if self.last_line_mono is not None:
                link_age = round(mono - self.last_line_mono, 2)
            alive = self.link_open and link_age is not None and link_age <= LINK_ALIVE_S
            if not self.link_open:
                link_state = "closed"
            elif alive:
                link_state = "up"
            else:
                link_state = "silent"
            return {
                "server": {
                    "version": VERSION, "now": now_iso(), "http_port": self.http_port,
                    "uptime_s": round(mono - self.started_mono, 1),
                    "lan_ip": self.lan_ip,
                    "mode": self.mode,
                },
                "link": {
                    "mode": self.mode, "port": self.port_name, "open": self.link_open,
                    "state": link_state, "age_s": link_age,
                    "reconnects": self.reconnects,
                    "stats": dict(self.stats),
                },
                "device": {
                    "fw": self.device["fw"], "boot_time": self.device["boot_time"],
                    "up_s": self.device["up_s"],
                },
                "sample": sample,
                "history_count": len(self.history),
                "sensor": {
                    "ok": self.sensor_ok, "code": self.sensor_code,
                    "text": "正常" if self.sensor_ok else ERR_TEXT.get(self.sensor_code, "异常"),
                    "since": self.sensor_since,
                },
                "sync": dict(self.sync),
                "expiry_s": EXPIRY_S,
            }

    def history_json(self) -> Dict[str, Any]:
        with self.lock:
            return {
                "count": len(self.history),
                "max": HISTORY_MAX,
                "items": list(self.history),
            }

    # -- sync -------------------------------------------------------------
    def mark_sync_failed(self, msg: str) -> None:
        with self.lock:
            self.sync.update({"state": "failed", "msg": msg, "code": None})

    def mark_sync_sent(self, pc_time: str) -> None:
        with self.lock:
            self.sync.update({
                "state": "sent", "pc_time": pc_time, "device_time": None,
                "code": None, "sent_at": now_iso(), "confirmed_at": None,
                "msg": "已发送 7 字节（HTTP 202 仅表示已排队，等待 TIME 确认）",
            })


# ---------------------------------------------------------------------------
# Transports
# ---------------------------------------------------------------------------

class SimulatedDevice:
    """Fake STM32: same line protocol, same validation, deterministic drift.

    Used when --simulate is given, i.e. no board is attached.  Everything the
    web page sees is produced by the real parser, so the software path can be
    demonstrated without hardware; the report labels such runs as simulated.
    """

    def __init__(self, store: Store, fail_every: int = 0, stop_after: int = 0) -> None:
        self.store = store
        self.fail_every = fail_every
        self.stop_after = stop_after
        self.stop_flag = threading.Event()
        self.rx = bytearray()
        self.boot = datetime.now()
        self.seq = 0
        self.attempt = 0
        self.last_emit = 0.0
        self.tick = 0.0
        self.lock = threading.Lock()
        self.time_ok = 0
        self.time_err = 0

    def start(self) -> None:
        threading.Thread(target=self._loop, name="sim-device", daemon=True).start()

    def stop(self) -> None:
        self.stop_flag.set()

    def write(self, data: bytes) -> None:
        with self.lock:
            self.rx.extend(data)
            while len(self.rx) >= 1 and self.rx[0] == 0xFF:
                del self.rx[0]
                self._send("ACK,255")
            while len(self.rx) >= 7:
                pkt = bytes(self.rx[:7])
                del self.rx[:7]
                self._handle_time(pkt)

    def _send(self, line: str) -> None:
        self.store.on_line(line)

    def _handle_time(self, pkt: bytes) -> None:
        for value in pkt:
            self._send("ACK,%d" % value)
        year, month, day, week, hour, minute, second = pkt
        ok = True
        code = 0
        if not 1 <= month <= 12:
            ok, code = False, 1
        elif not 1 <= day <= _days_in_month(2000 + year, month):
            ok, code = False, 2
        elif not 1 <= week <= 7:
            ok, code = False, 3
        elif hour > 23:
            ok, code = False, 4
        elif minute > 59:
            ok, code = False, 5
        elif second > 59:
            ok, code = False, 6
        if ok:
            self.time_ok += 1
            self.boot = datetime.now() - timedelta(seconds=self.seq * 2)
            self._send("TIME,OK,%04d-%02d-%02d,%02d:%02d:%02d,%d" % (
                2000 + year, month, day, hour, minute, second, week))
        else:
            self.time_err += 1
            self._send("TIME,ERR,%d" % code)

    def _loop(self) -> None:
        self._send("BOOT,1.0,0")
        while not self.stop_flag.is_set():
            now = time.monotonic()
            if now - self.last_emit >= 2.1:
                self.last_emit = now
                if self.stop_after and self.attempt >= self.stop_after:
                    continue          # test aid: device "goes quiet"
                self.attempt += 1
                self.tick += 2.1
                self._emit_sample()
            time.sleep(0.05)

    def _emit_sample(self) -> None:
        up_s = int(self.tick)
        clock = datetime.now()
        fail = self.fail_every > 0 and (self.attempt % self.fail_every == 0)
        if fail:
            self._send("ERR,%d,%d,%d" % (2, up_s, self.seq))
            self._send(self._env_line(up_s, clock, 1))
            return
        self.seq += 1
        self._send(self._env_line(up_s, clock, 0))

    def _env_line(self, up_s: int, clock: datetime, st: int) -> str:
        self.tick_phase = getattr(self, "tick_phase", 0.0) + 0.37
        temp = 24.4 + 1.3 * math.sin(self.tick_phase)
        humi = 46.0 + 3.2 * math.sin(self.tick_phase / 1.7 + 0.8)
        temp_x10 = int(round(temp * 10))
        humi_x10 = int(round(humi * 10))
        week = clock.isoweekday()
        return "ENV,%d,%d,%s,%s,%d,%d,%d,%d" % (
            self.seq, up_s, clock.strftime("%Y-%m-%d"), clock.strftime("%H:%M:%S"),
            week, temp_x10, humi_x10, st)


class SerialLink(threading.Thread):
    """Reads USART1 through the on-board USB bridge and writes the downlink."""

    def __init__(self, store: Store, port: str, baud: int) -> None:
        super().__init__(name="serial-link", daemon=True)
        self.store = store
        self.port = port
        self.baud = baud
        self.stop_flag = threading.Event()
        self.cmd: deque = deque()
        self.cmd_lock = threading.Lock()
        self.ser = None

    def stop(self) -> None:
        self.stop_flag.set()
        try:
            if self.ser is not None:
                self.ser.close()
        except Exception:
            pass

    def send(self, data: bytes) -> bool:
        """Queue bytes for the writer thread; False when the port is closed."""
        if self.ser is None:
            return False
        with self.cmd_lock:
            self.cmd.append(bytes(data))
        return True

    def run(self) -> None:
        Serial, SerialError = load_serial_backend()
        if Serial is None:
            self.store.set_link(False, "serial", self.port)
            return

        backoff = 1.0
        while not self.stop_flag.is_set():
            try:
                self.ser = Serial(self.port, self.baud, timeout=0.05, write_timeout=0.5)
                self.ser.reset_input_buffer()
            except Exception as exc:
                self.ser = None
                self.store.set_link(False, "serial", self.port)
                print("[gateway] 打开 %s 失败：%s（%.1fs 后重试）" % (self.port, exc, backoff))
                self.stop_flag.wait(backoff)
                backoff = min(backoff * 1.7, 5.0)
                continue

            self.store.set_link(True, "serial", self.port)
            backoff = 1.0
            print("[gateway] %s 已打开，115200 8N1" % self.port)
            buf = bytearray()
            try:
                while not self.stop_flag.is_set():
                    data = self.ser.read(256)
                    if data:
                        buf.extend(data)
                        while b"\n" in buf:
                            line, _, rest = bytes(buf).partition(b"\n")
                            buf = bytearray(rest)
                            self.store.on_line(line.decode("ascii", "replace").rstrip("\r"))
                        if len(buf) > 512:
                            buf.clear()      # runaway garbage
                    with self.cmd_lock:
                        pending = list(self.cmd)
                        self.cmd.clear()
                    for chunk in pending:
                        self.ser.write(chunk)
                        self.ser.flush()
            except Exception as exc:
                print("[gateway] 串口中断：%s" % exc)
            finally:
                self.store.set_link(False, "serial", self.port)
                try:
                    self.ser.close()
                except Exception:
                    pass
                self.ser = None

    def wait_port(self, timeout: float = 3.0) -> bool:
        deadline = time.time() + timeout
        while time.time() < deadline:
            if self.ser is not None:
                return True
            time.sleep(0.05)
        return False


def load_serial_backend():
    """Return (SerialClass, ExceptionClass).

    Prefers pyserial when installed; otherwise falls back to the bundled
    ctypes backend on Windows, so a machine without internet (and therefore
    without pyserial) can still run the gateway.
    """
    try:
        import serial  # pyserial
        return serial.Serial, serial.SerialException
    except ImportError:
        pass
    if os.name == "nt":
        try:
            from win_serial import Serial, SerialException
            print("[gateway] 未安装 pyserial，已启用内置 Windows 串口后端（ctypes）")
            return Serial, SerialException
        except Exception as exc:  # noqa: BLE001
            print("[gateway] 内置串口后端不可用：%s" % exc)
    else:
        print("[gateway] 缺少 pyserial：python -m pip install pyserial")
    return None, OSError


# ---------------------------------------------------------------------------
# Downlink: 0xFF probe + seven bytes
# ---------------------------------------------------------------------------

def build_time_packet(moment: Optional[datetime] = None) -> bytes:
    """Pack the PC local time into the seven bytes used by the device."""
    moment = moment or datetime.now()
    year = moment.year
    if not 2000 <= year <= 2099:
        raise ValueError("年份超出 2000..2099")
    return bytes([
        year - 2000,
        moment.month,
        moment.day,
        moment.isoweekday(),   # 1 = Monday .. 7 = Sunday, same as the firmware
        moment.hour,
        moment.minute,
        moment.second,
    ])


# ---------------------------------------------------------------------------
# HTTP layer
# ---------------------------------------------------------------------------

class Gateway:
    def __init__(self, store: Store, link: Any) -> None:
        self.store = store
        self.link = link

    def sync_now(self) -> Dict[str, Any]:
        """Send 0xFF, then the seven bytes; return the immediate (queued) result."""
        pc = datetime.now()
        if not self.store.link_open:
            return {"ok": False, "http": 503,
                    "error": "设备未连接，无法校时"}
        packet = build_time_packet(pc)
        probe = b"\xff"
        # Publish "sent" before writing, otherwise an immediate TIME,OK could be
        # overwritten by the bookkeeping of this very request.
        self.store.mark_sync_sent(pc.strftime(ISO_FMT))
        if not self.link.send(probe):
            self.store.mark_sync_failed("串口已关闭")
            return {"ok": False, "http": 503, "error": "串口已关闭"}
        # A short pause lets the device finish the probe ACK before the packet
        # arrives; the device itself discards any partial packet on 0xFF, so a
        # late ACK can never corrupt the alignment.
        time.sleep(0.05)
        if not self.link.send(packet):
            self.store.mark_sync_failed("串口已关闭")
            return {"ok": False, "http": 503, "error": "串口已关闭"}
        return {
            "ok": True, "http": 202,
            "pc_time": pc.strftime(ISO_FMT),
            "packet_hex": packet.hex(" ").upper(),
            "note": "已发送 0xFF 探测 + 7 字节；202 只表示已排队，请等待 TIME,OK 确认",
        }


class Handler(BaseHTTPRequestHandler):
    server_version = "SparkGateway/" + VERSION
    gateway: Gateway = None  # type: ignore

    # -- helpers -----------------------------------------------------------
    def _json(self, code: int, payload: Dict[str, Any]) -> None:
        body = json.dumps(payload, ensure_ascii=False).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def _file(self, path: str) -> None:
        if not os.path.isfile(path):
            self._json(404, {"error": "not found"})
            return
        ext = os.path.splitext(path)[1].lower()
        ctype = {
            ".html": "text/html; charset=utf-8",
            ".css": "text/css; charset=utf-8",
            ".js": "application/javascript; charset=utf-8",
            ".png": "image/png", ".svg": "image/svg+xml",
            ".ico": "image/x-icon",
        }.get(ext, "application/octet-stream")
        with open(path, "rb") as f:
            body = f.read()
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-cache")
        self.end_headers()
        self.wfile.write(body)

    # -- routes ------------------------------------------------------------
    def do_GET(self) -> None:
        path = urlparse(self.path).path
        if path in ("/", "/index.html"):
            self._file(os.path.join(WEB_DIR, "index.html"))
        elif path == "/api/state":
            self._json(200, self.gateway.store.state())
        elif path == "/api/history":
            self._json(200, self.gateway.store.history_json())
        elif path == "/api/health":
            self._json(200, {"ok": True, "now": now_iso()})
        elif path.startswith("/static/"):
            name = os.path.basename(path)
            self._file(os.path.join(WEB_DIR, name))
        else:
            self._json(404, {"error": "not found", "path": path})

    def do_POST(self) -> None:
        path = urlparse(self.path).path
        length = int(self.headers.get("Content-Length") or 0)
        if length:
            self.rfile.read(length)
        if path == "/api/time":
            try:
                result = self.gateway.sync_now()
            except Exception as exc:      # noqa: BLE001 - report to the page
                self._json(500, {"ok": False, "error": str(exc)})
                return
            code = result.pop("http", 200)
            self._json(code, result)
            return
        self._json(404, {"error": "not found", "path": path})

    def log_message(self, fmt: str, *args: Any) -> None:
        if getattr(self.server, "verbose", False):
            sys.stderr.write("[http] " + fmt % args + "\n")


# ---------------------------------------------------------------------------
# Startup helpers
# ---------------------------------------------------------------------------

def lan_ip() -> str:
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(("8.8.8.8", 80))
        ip = s.getsockname()[0]
        s.close()
        return ip
    except Exception:
        return "127.0.0.1"


def serial_ports():
    """[(device, description)] from pyserial if present, else the registry."""
    try:
        from serial.tools import list_ports as lp
        return [(p.device, p.description) for p in lp.comports()]
    except ImportError:
        import win_serial
        return win_serial.list_ports()


def auto_detect_port():
    """Pick the board's on-board USB serial bridge, skipping Bluetooth modems."""
    ports = serial_ports()
    prefer = ("usbser", "ch340", "cp210", "silicon", "stmicro", "ftdi", "prolific", "usb serial")
    scored = []
    for device, desc in ports:
        low = (desc or "").lower()
        if "bthmodem" in low or "bluetooth" in low:
            continue
        score = 1 if any(k in low for k in prefer) else 0
        scored.append((score, device, desc))
    if not scored:
        print("[gateway] 没有发现串口：请确认数据线插在开发板 USB1，并已装好驱动")
        return None
    scored.sort(key=lambda item: (-item[0], item[1]))
    score, device, desc = scored[0]
    print("[gateway] 自动选择串口 %s（%s）" % (device, desc))
    return device


def list_ports() -> int:
    try:
        from serial.tools import list_ports as lp
        ports = [(p.device, p.description) for p in lp.comports()]
        backend = "pyserial"
    except ImportError:
        try:
            import win_serial
            ports = win_serial.list_ports()
            backend = "内置 Windows 后端"
        except Exception:
            print("无法枚举串口：请安装 pyserial")
            return 1
    if not ports:
        print("没有发现串口（%s）。请确认数据线插在 USB1 并已装好驱动。" % backend)
        return 1
    for device, desc in ports:
        print("%-8s %s" % (device, desc))
    return 0


def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="STM32 DHT11 web gateway")
    ap.add_argument("--port", help="串口，例如 COM5")
    ap.add_argument("--auto-port", action="store_true",
                    help="自动选择板载 USB 串口（跳过蓝牙虚拟串口）")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--http-port", type=int, default=8765)
    ap.add_argument("--bind", default="0.0.0.0", help="监听地址，默认所有网卡")
    ap.add_argument("--simulate", action="store_true", help="无硬件：内置模拟设备")
    ap.add_argument("--sim-stop-after", type=int, default=0,
                    help="模拟器发出 N 个样本后停止上报（测试过期/断流，0 = 不停）")
    ap.add_argument("--sim-fail-every", type=int, default=0,
                    help="模拟器每 N 次采样注入一次传感器错误（0 = 不注入）")
    ap.add_argument("--list", action="store_true", help="列出串口")
    ap.add_argument("--open", action="store_true", help="启动后自动打开浏览器")
    ap.add_argument("--verbose", action="store_true")
    args = ap.parse_args(argv)

    if args.list:
        return list_ports()
    if args.auto_port and not args.simulate:
        args.port = auto_detect_port()
        if not args.port:
            return 1
    if not args.simulate and not args.port:
        ap.error("请给出 --port COMx（或用 --auto-port 自动选择），或使用 --simulate")

    store = Store()
    store.http_port = args.http_port

    if args.simulate:
        sim = SimulatedDevice(store, fail_every=args.sim_fail_every,
                              stop_after=args.sim_stop_after)

        class SimLink:
            def send(self, data: bytes) -> bool:
                sim.write(data)
                return True

        link = SimLink()
        sim.start()
        store.set_link(True, "sim", "SIM")
        print("[gateway] 模拟模式：软硬件接口按真实协议运行，结果仅供软件验证")
    else:
        link = SerialLink(store, args.port, args.baud)
        link.start()
        link.wait_port(3.0)

    Handler.gateway = Gateway(store, link)
    httpd = ThreadingHTTPServer((args.bind, args.http_port), Handler)
    httpd.verbose = args.verbose  # type: ignore[attr-defined]
    ip = lan_ip()
    store.lan_ip = ip

    print("=" * 66)
    print(" Spark DHT11 Web gateway  %s" % VERSION)
    print(" 本机访问 : http://127.0.0.1:%d/" % args.http_port)
    print(" 手机访问 : http://%s:%d/   (同一 Wi-Fi / 热点)" % (ip, args.http_port))
    print(" 串口     : %s" % ("模拟器 (--simulate)" if args.simulate else args.port))
    print(" 缓存策略 : 最新有效样本 + 接收时间，网页每秒轮询；超过 %.0f 秒标记过期"
          % EXPIRY_S)
    print(" 停止服务 : Ctrl+C")
    print("=" * 66)

    if args.open:
        import webbrowser
        webbrowser.open("http://127.0.0.1:%d/" % args.http_port)

    try:
        httpd.serve_forever(poll_interval=0.2)
    except KeyboardInterrupt:
        print("\n[gateway] 收到 Ctrl+C，正在停止 …")
    finally:
        httpd.shutdown()
        if hasattr(link, "stop"):
            link.stop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
