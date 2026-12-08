"""Point PYTHONPATH at the Main PC checkout with the C6 LAN identity patch."""
import os
from pathlib import Path
import select
import socket
import subprocess
import tempfile
import threading
import time
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]


@unittest.skipUnless(os.getenv('LIGHT_C6_LAN_TEST') == '1', 'set LIGHT_C6_LAN_TEST=1 and PYTHONPATH to Main PC')
class LightC6LanTest(unittest.TestCase):
    def test_main_client_typed_lan_identity_and_lighting(self):
        from pc_app.lan_control import open_verified_lan  # pyright: ignore[reportMissingImports]
        with tempfile.TemporaryDirectory(prefix='c6-lan-') as folder, socket.socket() as probe:
            probe.bind(('127.0.0.1', 0))
            port_no = probe.getsockname()[1]
            probe.close()
            out = Path(folder) / 'lan'
            subprocess.run([
                os.environ.get('CXX', 'g++'), '-std=c++17', '-Wall', '-Wextra', '-Werror',
                '-DFANARGB_LIGHT_C6=1', '-DARDUINO_USB_CDC_ON_BOOT=1', '-DFANARGB_TEST_C6_LOOPBACK=1',
                f'-DFANARGB_TEST_C6_LAN_PORT={port_no}', '-Iinclude', '-Isrc/Light', '-Itest/native/mock',
                'test/native/light_c6_lan_driver.cpp', 'test/native/mock/Arduino.cpp', 'src/ArgbController.cpp',
                'src/Light/C6Lan.cpp', 'src/Light/C6LanService.cpp', 'src/Light/C6Network.cpp', 'src/Light/C6LanAuth.cpp', 'src/Light/C6PinConfig.cpp',
                'src/Light/C6Ota.cpp', '-o', out,
            ], cwd=ROOT, check=True, timeout=45)
            with subprocess.Popen([out], cwd=folder, stdout=subprocess.PIPE) as process:
                try:
                    assert process.stdout is not None
                    self.assertTrue(select.select([process.stdout], [], [], 2)[0])
                    self.assertEqual(process.stdout.readline(), b'ready\n')
                    original = socket.create_connection
                    with patch('pc_app.lan_control.address', side_effect=lambda value: value), \
                         patch('pc_app.lan_control.socket.create_connection',
                               side_effect=lambda _, timeout: original(('127.0.0.1', port_no), timeout,
                                                                       source_address=('127.0.0.2', 0))):
                        port = open_verified_lan('127.0.0.1', threading.Event(), 'aabbccddeeff',
                                                 'FANARGB-OTA-V1:ESP32C6-LIGHT-CDC')
                    try:
                        port.write(b'LED 1 66 99 123\n')
                        port.write(b'PC ON\n')
                        port.write(b'WIFI SETHEX 01 -\n')
                        port.write(b'OTA ARM\n')
                        port.write(b'PINCFG REBOOT\n')
                        port.write(b'MQTT CONFIG?\n')
                        port.write(b'FX? 1\n')
                        port.write(b'PINCFG FULL?\n')
                        port.write(b'PC STATUS\n')
                        port.write(b'ARGBSTATE?\n')
                        data = bytearray()
                        deadline = time.monotonic() + 2
                        while b'ARGBSTATE_END\r\n' not in data and time.monotonic() < deadline:
                            data.extend(port.read(port.in_waiting))
                            time.sleep(.005)
                        self.assertIn(b'FANMASK=0 ARGBMASK=1 PC_POWER=0 OTA_LAN=0', data)
                        self.assertIn(b'OK\r\n' + b'ERR LAN route\r\n' * 5, data)
                        self.assertIn(b'PC disabled BUSY=0 PWR_LED_LEVEL=NA\r\n', data)
                        self.assertIn(b'FX CH=1 MODE=1', data)
                        self.assertIn(b'PC_EFFECTIVE=-1,-1 PWR_LED_LEVEL=NA\r\n', data)
                        self.assertNotIn(b'SSID_HEX', data)
                        self.assertNotIn(b'PASSWORD_SET', data)
                        self.assertIn(b'RGB=66,99,123\r\n', data)
                        self.assertEqual(data.count(b'ARGBZONE CH='), 8)
                        self.assertTrue(data.endswith(b'ARGBSTATE_END\r\n'))
                    finally:
                        port.close()
                        port._thread.join(2)
                finally:
                    process.terminate()
                    process.wait(timeout=3)
