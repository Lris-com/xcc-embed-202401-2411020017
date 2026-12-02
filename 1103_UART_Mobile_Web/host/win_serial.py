# -*- coding: utf-8 -*-
"""Minimal Windows serial port implemented with ctypes.

The laboratory asks for Python + pyserial, but a machine without internet cannot
install pyserial.  This module provides the same small API that gateway.py uses
(read / write / flush / reset_input_buffer / close), so the gateway runs with a
plain CPython on Windows and no third-party package.

Only Windows is supported; on other systems pyserial is still required.
"""

import ctypes
import sys
from ctypes import wintypes

MAXDWORD = 0xFFFFFFFF
GENERIC_READ = 0x80000000
GENERIC_WRITE = 0x40000000
OPEN_EXISTING = 3
PURGE_TXCLEAR = 0x0004
PURGE_RXCLEAR = 0x0008
INVALID_HANDLE_VALUE = ctypes.c_void_p(-1).value


class SerialException(OSError):
    """Same role as serial.SerialException."""


class DCB(ctypes.Structure):
    """Win32 DCB; the flag bits are filled by BuildCommDCBW()."""

    _fields_ = [
        ("DCBlength", wintypes.DWORD),
        ("BaudRate", wintypes.DWORD),
        ("flags", wintypes.DWORD),
        ("wReserved", wintypes.WORD),
        ("XonLim", wintypes.WORD),
        ("XoffLim", wintypes.WORD),
        ("ByteSize", wintypes.BYTE),
        ("Parity", wintypes.BYTE),
        ("StopBits", wintypes.BYTE),
        ("XonChar", ctypes.c_char),
        ("XoffChar", ctypes.c_char),
        ("ErrorChar", ctypes.c_char),
        ("EofChar", ctypes.c_char),
        ("EvtChar", ctypes.c_char),
        ("wReserved1", wintypes.WORD),
    ]


class COMMTIMEOUTS(ctypes.Structure):
    _fields_ = [
        ("ReadIntervalTimeout", wintypes.DWORD),
        ("ReadTotalTimeoutMultiplier", wintypes.DWORD),
        ("ReadTotalTimeoutConstant", wintypes.DWORD),
        ("WriteTotalTimeoutMultiplier", wintypes.DWORD),
        ("WriteTotalTimeoutConstant", wintypes.DWORD),
    ]


if sys.platform == "win32":
    _k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    _k32.CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD,
                                 ctypes.c_void_p, wintypes.DWORD, wintypes.DWORD,
                                 ctypes.c_void_p]
    _k32.CreateFileW.restype = wintypes.HANDLE
    _k32.BuildCommDCBW.argtypes = [wintypes.LPCWSTR, ctypes.POINTER(DCB)]
    _k32.BuildCommDCBW.restype = wintypes.BOOL
    _k32.SetCommState.argtypes = [wintypes.HANDLE, ctypes.POINTER(DCB)]
    _k32.SetCommState.restype = wintypes.BOOL
    _k32.SetCommTimeouts.argtypes = [wintypes.HANDLE, ctypes.POINTER(COMMTIMEOUTS)]
    _k32.SetCommTimeouts.restype = wintypes.BOOL
    _k32.ReadFile.argtypes = [wintypes.HANDLE, ctypes.c_void_p, wintypes.DWORD,
                              ctypes.POINTER(wintypes.DWORD), ctypes.c_void_p]
    _k32.ReadFile.restype = wintypes.BOOL
    _k32.WriteFile.argtypes = [wintypes.HANDLE, ctypes.c_void_p, wintypes.DWORD,
                               ctypes.POINTER(wintypes.DWORD), ctypes.c_void_p]
    _k32.WriteFile.restype = wintypes.BOOL
    _k32.PurgeComm.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    _k32.PurgeComm.restype = wintypes.BOOL
    _k32.FlushFileBuffers.argtypes = [wintypes.HANDLE]
    _k32.FlushFileBuffers.restype = wintypes.BOOL
    _k32.CloseHandle.argtypes = [wintypes.HANDLE]
    _k32.CloseHandle.restype = wintypes.BOOL


def _err(action):
    code = ctypes.get_last_error()
    return SerialException("%s 失败（Win32 错误 %d）" % (action, code))


class Serial:
    """Just enough of serial.Serial for the gateway."""

    def __init__(self, port, baudrate=115200, timeout=0.05, write_timeout=0.5):
        if sys.platform != "win32":
            raise SerialException("内置串口后端仅支持 Windows，请安装 pyserial")
        self.port = port if port.upper().startswith("\\\\.\\") else "\\\\.\\" + port
        self.baudrate = baudrate
        self.timeout = timeout
        self.write_timeout = write_timeout
        self.is_open = False
        self._h = None
        self._open()

    # -- setup -------------------------------------------------------------
    def _open(self):
        h = _k32.CreateFileW(self.port, GENERIC_READ | GENERIC_WRITE, 0, None,
                             OPEN_EXISTING, 0, None)
        if h == INVALID_HANDLE_VALUE or h is None:
            raise _err("打开 %s" % self.port)
        self._h = h

        dcb = DCB()
        dcb.DCBlength = ctypes.sizeof(DCB)
        spec = "baud=%d parity=N data=8 stop=1" % self.baudrate
        if not _k32.BuildCommDCBW(spec, ctypes.byref(dcb)):
            self.close()
            raise _err("配置波特率")
        if not _k32.SetCommState(self._h, ctypes.byref(dcb)):
            self.close()
            raise _err("SetCommState")

        timeouts = COMMTIMEOUTS()
        timeouts.ReadIntervalTimeout = MAXDWORD
        timeouts.ReadTotalTimeoutMultiplier = 0
        timeouts.ReadTotalTimeoutConstant = max(1, int(self.timeout * 1000))
        timeouts.WriteTotalTimeoutMultiplier = 0
        timeouts.WriteTotalTimeoutConstant = max(1, int(self.write_timeout * 1000))
        if not _k32.SetCommTimeouts(self._h, ctypes.byref(timeouts)):
            self.close()
            raise _err("SetCommTimeouts")

        _k32.PurgeComm(self._h, PURGE_TXCLEAR | PURGE_RXCLEAR)
        self.is_open = True

    # -- data --------------------------------------------------------------
    def read(self, size=1):
        if not self.is_open:
            raise SerialException("串口已关闭")
        buf = ctypes.create_string_buffer(size)
        got = wintypes.DWORD(0)
        if not _k32.ReadFile(self._h, buf, size, ctypes.byref(got), None):
            raise _err("ReadFile")
        return buf.raw[:got.value]

    def write(self, data):
        if not self.is_open:
            raise SerialException("串口已关闭")
        if isinstance(data, (bytes, bytearray)):
            payload = bytes(data)
        else:
            payload = bytes(data, "latin-1")
        offset = 0
        while offset < len(payload):
            chunk = payload[offset:]
            buf = ctypes.create_string_buffer(chunk, len(chunk))
            wrote = wintypes.DWORD(0)
            if not _k32.WriteFile(self._h, buf, len(chunk), ctypes.byref(wrote), None):
                raise _err("WriteFile")
            if wrote.value == 0:
                raise SerialException("写入超时（对端未读取）")
            offset += wrote.value
        return offset

    def flush(self):
        if self.is_open:
            _k32.FlushFileBuffers(self._h)

    def reset_input_buffer(self):
        if self.is_open:
            _k32.PurgeComm(self._h, PURGE_RXCLEAR)

    def close(self):
        if self._h is not None:
            _k32.CloseHandle(self._h)
            self._h = None
        self.is_open = False

    def __del__(self):
        try:
            self.close()
        except Exception:
            pass


def list_ports():
    """Return [(device, description)] from the registry SERIALCOMM map."""
    if sys.platform != "win32":
        return []
    try:
        import winreg
        key = winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE,
                             r"HARDWARE\DEVICEMAP\SERIALCOMM")
    except OSError:
        return []
    out = []
    try:
        idx = 0
        while True:
            try:
                name, value, _ = winreg.EnumValue(key, idx)
            except OSError:
                break
            out.append((str(value), str(name)))
            idx += 1
    finally:
        winreg.CloseKey(key)
    return sorted(out)
