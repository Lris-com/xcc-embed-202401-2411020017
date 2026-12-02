# -*- coding: utf-8 -*-
"""Host-side unit tests for the gateway protocol layer.

Run:  python -m unittest discover -s host/tests -v
No serial port and no hardware are needed.
"""
import os
import sys
import unittest
from datetime import datetime

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))

import gateway  # noqa: E402


class ProtocolParseTest(unittest.TestCase):
    def test_env_valid(self):
        msg = gateway.parse_line("ENV,12,25,2026-12-01,14:33:15,2,236,451,0")
        self.assertEqual(msg["type"], "ENV")
        self.assertEqual(msg["seq"], 12)
        self.assertEqual(msg["temp_c"], 23.6)
        self.assertEqual(msg["humi_rh"], 45.1)
        self.assertEqual(msg["dev_time"], "2026-12-01 14:33:15")
        self.assertEqual(msg["st"], 0)

    def test_env_negative_temperature(self):
        msg = gateway.parse_line("ENV,1,3,2026-01-02,00:00:00,5,-35,300,0")
        self.assertEqual(msg["temp_c"], -3.5)

    def test_env_bad_month(self):
        with self.assertRaises(gateway.ParseError):
            gateway.parse_line("ENV,1,3,2026-13-01,00:00:00,5,200,300,0")

    def test_env_bad_day_for_month(self):
        # 2026-02-30 does not exist; 2026 is not a leap year so 02-29 must fail too.
        with self.assertRaises(gateway.ParseError):
            gateway.parse_line("ENV,1,3,2026-02-30,00:00:00,5,200,300,0")
        with self.assertRaises(gateway.ParseError):
            gateway.parse_line("ENV,1,3,2026-02-29,00:00:00,5,200,300,0")
        gateway.parse_line("ENV,1,3,2024-02-29,00:00:00,5,200,300,0")  # leap year ok

    def test_env_ranges(self):
        with self.assertRaises(gateway.ParseError):
            gateway.parse_line("ENV,1,3,2026-01-01,24:00:00,5,200,300,0")
        with self.assertRaises(gateway.ParseError):
            gateway.parse_line("ENV,1,3,2026-01-01,00:00:00,8,200,300,0")
        with self.assertRaises(gateway.ParseError):
            gateway.parse_line("ENV,1,3,2026-01-01,00:00:00,5,2000,300,0")
        with self.assertRaises(gateway.ParseError):
            gateway.parse_line("ENV,1,3,2026-01-01,00:00:00,5,200,300,2")

    def test_time_ok(self):
        msg = gateway.parse_line("TIME,OK,2026-12-01,14:33:15,2")
        self.assertEqual(msg["type"], "TIME_OK")
        self.assertEqual(msg["device_time"], "2026-12-01 14:33:15")

    def test_time_err(self):
        msg = gateway.parse_line("TIME,ERR,2")
        self.assertEqual(msg["type"], "TIME_ERR")
        self.assertEqual(msg["code"], 2)

    def test_ack_and_boot(self):
        self.assertEqual(gateway.parse_line("ACK,255")["byte"], 255)
        boot = gateway.parse_line("BOOT,1.0,0")
        self.assertEqual(boot["type"], "BOOT")
        self.assertEqual(boot["ver"], "1.0")

    def test_unknown_and_malformed(self):
        with self.assertRaises(gateway.ParseError):
            gateway.parse_line("HELLO,1,2")
        with self.assertRaises(gateway.ParseError):
            gateway.parse_line("ENV,1,2,3")
        with self.assertRaises(gateway.ParseError):
            gateway.parse_line("ACK,abc")

    def test_crlf_is_stripped_by_on_line(self):
        store = gateway.Store()
        store.on_line("ENV,1,3,2026-12-01,10:00:00,2,250,500,0\r")
        self.assertIsNotNone(store.latest)
        self.assertEqual(store.stats["parse_errors"], 0)


class PacketBuildTest(unittest.TestCase):
    def test_packet_matches_manual_example(self):
        # Manual example: 2026-11-28 Saturday 09:41:33 -> 1A 0B 1C 06 09 29 21
        pkt = gateway.build_time_packet(datetime(2026, 11, 28, 9, 41, 33))
        self.assertEqual(pkt.hex(" ").upper(), "1A 0B 1C 06 09 29 21")

    def test_weekday_is_iso(self):
        # 2026-12-01 is a Tuesday -> 2
        self.assertEqual(gateway.build_time_packet(datetime(2026, 12, 1, 0, 0, 0))[3], 2)
        # 2026-12-06 is a Sunday -> 7
        self.assertEqual(gateway.build_time_packet(datetime(2026, 12, 6, 0, 0, 0))[3], 7)


class StoreTest(unittest.TestCase):
    def test_latest_and_history(self):
        store = gateway.Store()
        for i in range(3):
            store.on_line("ENV,%d,%d,2026-12-01,10:00:0%d,2,230,450,0" % (i, i, i))
        self.assertEqual(store.state()["sample"]["seq"], 2)
        self.assertEqual(store.history_json()["count"], 3)

    def test_history_capped_at_180(self):
        store = gateway.Store()
        for i in range(200):
            store.on_line("ENV,%d,%d,2026-12-01,10:00:00,2,230,450,0" % (i, i))
        self.assertEqual(store.history_json()["count"], 180)
        self.assertEqual(store.history_json()["items"][-1]["seq"], 199)

    def test_expiry_after_seven_seconds(self):
        store = gateway.Store()
        store.on_line("ENV,1,3,2026-12-01,10:00:00,2,230,450,0")
        self.assertFalse(store.state()["sample"]["expired"])
        store.last_recv_mono -= 7.5      # pretend 7.5 s passed
        st = store.state()["sample"]
        self.assertTrue(st["expired"])
        self.assertFalse(st["fresh"])

    def test_sensor_error_keeps_last_values(self):
        store = gateway.Store()
        store.on_line("ENV,1,3,2026-12-01,10:00:00,2,230,450,0")
        store.on_line("ERR,2,4,1")
        store.on_line("ENV,1,4,2026-12-01,10:00:02,2,230,450,1")
        st = store.state()
        self.assertEqual(st["sample"]["temp_c"], 23.0)   # held value kept
        self.assertFalse(st["sensor"]["ok"])
        self.assertEqual(st["sensor"]["code"], 2)
        self.assertEqual(st["history_count"], 1)          # no fake point added

    def test_time_ok_sets_sync(self):
        store = gateway.Store()
        store.mark_sync_sent("2026-12-01 10:00:00")
        self.assertEqual(store.state()["sync"]["state"], "sent")
        store.on_line("TIME,OK,2026-12-01,10:00:01,2")
        sync = store.state()["sync"]
        self.assertEqual(sync["state"], "ok")
        self.assertEqual(sync["device_time"], "2026-12-01 10:00:01")

    def test_time_err_rejected(self):
        store = gateway.Store()
        store.mark_sync_sent("2026-12-01 10:00:00")
        store.on_line("TIME,ERR,3")
        sync = store.state()["sync"]
        self.assertEqual(sync["state"], "rejected")
        self.assertEqual(sync["code"], 3)

    def test_bad_line_counted_not_fatal(self):
        store = gateway.Store()
        store.on_line("garbage")
        store.on_line("ENV,1,2")
        st = store.state()
        self.assertEqual(st["link"]["stats"]["parse_errors"], 2)
        self.assertIsNone(st["sample"])


if __name__ == "__main__":
    unittest.main(verbosity=2)
