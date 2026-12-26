"""Exercise the real C6 console, effects and direct RGB together on loopback."""
import os
from pathlib import Path
import select
import socket
import struct
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class LightC6EffectsTest(unittest.TestCase):
    def test_fan_geometry_over_real_lan_on_both_transports(self):
        for cdc in (0, 1):
            with self.subTest(cdc=cdc), tempfile.TemporaryDirectory(prefix='light-c6-fan-lan-') as folder:
                with socket.socket() as probe:
                    probe.bind(('127.0.0.1', 0))
                    port = probe.getsockname()[1]
                out = Path(folder) / 'lan'
                subprocess.run([
                    os.environ.get('CXX', 'g++'), '-std=c++17', '-Wall', '-Wextra', '-Werror',
                    '-Wformat', '-Werror=format-security',
                    '-DFANARGB_LIGHT_C6=1', f'-DARDUINO_USB_CDC_ON_BOOT={cdc}',
                    '-DFANARGB_TEST_C6_LOOPBACK=1', f'-DFANARGB_TEST_C6_LAN_PORT={port}',
                    '-Iinclude', '-Isrc/Light', '-Itest/native/mock',
                    'test/native/light_c6_lan_driver.cpp', 'test/native/mock/Arduino.cpp',
                    'src/Light/C6Lan.cpp', 'src/Light/C6LanService.cpp', 'src/Light/C6Network.cpp', 'src/Light/C6LanAuth.cpp',
                    'src/Light/C6PinConfig.cpp', 'src/Light/C6Ota.cpp', 'src/ArgbController.cpp',
                    '-o', out,
                ], cwd=ROOT, check=True, timeout=60)
                with subprocess.Popen([out], cwd=folder, stdout=subprocess.PIPE) as process:
                    try:
                        self.assertTrue(select.select([process.stdout], [], [], 2)[0])
                        self.assertEqual(process.stdout.readline(), b'ready\n')
                        with socket.create_connection(('127.0.0.1', port), timeout=2,
                                                      source_address=('127.0.0.2', 0)) as peer:
                            def exact(size):
                                data = bytearray()
                                while len(data) < size:
                                    chunk = peer.recv(size - len(data))
                                    self.assertTrue(chunk)
                                    data.extend(chunk)
                                return bytes(data)

                            hello = b'FANARGB-LAN-2\n'
                            self.assertEqual(exact(len(hello)), hello)
                            peer.sendall(hello)
                            sequence = 0

                            def command(line):
                                nonlocal sequence
                                sequence += 1
                                payload = (line + '\n').encode('ascii')
                                peer.sendall(struct.pack('>HI', len(payload), sequence) + payload)
                                length, received = struct.unpack('>HI', exact(6))
                                self.assertEqual(received, sequence)
                                return exact(length).decode('ascii')

                            self.assertIn(' FAN_GEOMETRY=1', command('VERSION?'))
                            self.assertIn(' PC_HEARTBEAT=1 PC_TIMEOUT_MS=30000', command('VERSION?'))
                            self.assertRegex(command('PCPRESENCE?'), r'^PCPRESENCE STATE=UNARMED TIMEOUT_MS=30000 REMAIN_MS=0\r\n$')
                            self.assertTrue(command('PCHEARTBEAT extra').startswith('ERR '))
                            self.assertTrue(command('PCPRESENCE? extra').startswith('ERR '))
                            self.assertEqual(command('PCHEARTBEAT'), 'OK PCHEARTBEAT\r\n')
                            self.assertRegex(command('PCPRESENCE?'), r'^PCPRESENCE STATE=ALIVE TIMEOUT_MS=30000 REMAIN_MS=\d+\r\n$')
                            self.assertEqual(command('FANLED? 1'), 'FANLED CH=1 RING=30 HUB=0 LEDS=30\r\n')
                            for invalid in ('FANLED? 2', 'FANLED 2 20 10', 'FANLED 1 20 9',
                                            'FANLED 1 0 0', 'FANLED 1 170 1', 'FANLED? 0',
                                            'FANLED 1 20 10 extra'):
                                self.assertTrue(command(invalid).startswith('ERR '), invalid)
                            self.assertEqual(command('FANLED 1 20 10'), 'OK FANLED\r\n')
                            self.assertEqual(command('FANLED? 1'), 'FANLED CH=1 RING=20 HUB=10 LEDS=30\r\n')
                            self.assertEqual(command('REVERSE 1 1'), 'OK STRIP_SAVED\r\n')
                            self.assertEqual(command('FANLED? 1'), 'FANLED CH=1 RING=20 HUB=10 LEDS=30\r\n')
                            self.assertEqual(command('STRIP 1 31'), 'OK STRIP_SAVED\r\n')
                            self.assertEqual(command('FANLED? 1'), 'FANLED CH=1 RING=31 HUB=0 LEDS=31\r\n')
                            self.assertEqual(command('STRIP 1 30'), 'OK STRIP_SAVED\r\n')
                            self.assertEqual(command('FANLED? 1'), 'FANLED CH=1 RING=30 HUB=0 LEDS=30\r\n')
                            self.assertEqual(command('FANLED 1 0 30'), 'OK FANLED\r\n')
                            self.assertEqual(command('FANLED? 1'), 'FANLED CH=1 RING=0 HUB=30 LEDS=30\r\n')
                            self.assertEqual(command('FANLED 1 30 0'), 'OK FANLED\r\n')
                    finally:
                        process.terminate()
                        process.wait(timeout=3)

    def test_fan_geometry_persistence_and_spatial_output(self):
        with tempfile.TemporaryDirectory(prefix='light-c6-fan-') as folder:
            out = Path(folder) / 'fan-geometry'
            subprocess.run([
                os.environ.get('CXX', 'g++'), '-std=c++17', '-Wall', '-Wextra', '-Werror',
                '-DFANARGB_LIGHT_C6=1', '-DARDUINO_USB_CDC_ON_BOOT=1',
                '-Iinclude', '-Isrc/Light', '-Itest/native/mock',
                'test/native/test_light_c6_fan_geometry.cpp', 'test/native/mock/Arduino.cpp',
                'src/Light/C6PinConfig.cpp', 'src/Light/C6Ota.cpp', 'src/ArgbController.cpp',
                '-o', out,
            ], cwd=ROOT, check=True, timeout=60)
            subprocess.run([out], cwd=folder, check=True, timeout=5)

    def test_pc_presence_timeout_and_preserved_lighting(self):
        with tempfile.TemporaryDirectory(prefix='light-c6-presence-') as folder:
            out = Path(folder) / 'pc-presence'
            subprocess.run([
                os.environ.get('CXX', 'g++'), '-std=c++17', '-Wall', '-Wextra', '-Werror',
                '-DFANARGB_LIGHT_C6=1', '-DARDUINO_USB_CDC_ON_BOOT=1',
                '-Iinclude', '-Isrc/Light', '-Itest/native/mock',
                'test/native/test_light_c6_pc_presence.cpp', 'test/native/mock/Arduino.cpp',
                'src/Light/C6PinConfig.cpp', 'src/Light/C6Ota.cpp', 'src/ArgbController.cpp',
                '-o', out,
            ], cwd=ROOT, check=True, timeout=60)
            subprocess.run([out], cwd=folder, check=True, timeout=5)

    def test_native_restoration_policy_xyz(self):
        with tempfile.TemporaryDirectory(prefix='light-c6-presence-') as folder:
            out = Path(folder) / 'pc-presence'
            subprocess.run([
                os.environ.get('CXX', 'g++'), '-std=c++17', '-Wall', '-Wextra', '-Werror',
                '-DFANARGB_LIGHT_C6=1', '-DARDUINO_USB_CDC_ON_BOOT=1',
                '-Iinclude', '-Isrc/Light', '-Itest/native/mock',
                '-DLIGHT_TEST_PING=1', '-Itest/native/c6_ping_mock', 'src/Light/C6Lan.cpp',
                'test/native/test_light_c6_scene_control.cpp', 'test/native/mock/Arduino.cpp',
                'src/Light/C6PinConfig.cpp', 'src/Light/C6Ota.cpp', 'src/ArgbController.cpp',
                '-o', out,
            ], cwd=ROOT, check=True, timeout=60)
            subprocess.run([out], cwd=folder, check=True, timeout=5)

    def test_effects_and_direct_rgb_on_both_usb_transports(self):
        with tempfile.TemporaryDirectory(prefix='light-c6-effects-') as folder:
            for cdc in (0, 1):
                with self.subTest(cdc=cdc):
                    out = Path(folder) / f'effects-{cdc}'
                    with socket.socket(type=socket.SOCK_DGRAM) as ddp, socket.socket(type=socket.SOCK_DGRAM) as sacn:
                        for probe in (ddp, sacn):
                            probe.bind(('127.0.0.1', 0))
                        subprocess.run([
                            os.environ.get('CXX', 'g++'), '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            '-DFANARGB_LIGHT_C6=1', f'-DARDUINO_USB_CDC_ON_BOOT={cdc}',
                            '-DFANARGB_TEST_C6_RGB_SOCKET=1',
                            f'-DFANARGB_TEST_C6_DDP_PORT={ddp.getsockname()[1]}',
                            f'-DFANARGB_TEST_C6_SACN_PORT={sacn.getsockname()[1]}',
                            '-Iinclude', '-Isrc/Light', '-Itest/native/mock',
                            'test/native/test_light_c6_effects_wire.cpp', 'test/native/mock/Arduino.cpp',
                            'src/Light/main.cpp', 'src/Light/C6Ota.cpp', 'src/Light/C6PinConfig.cpp',
                            'src/Light/C6DirectRgb.cpp', 'src/Light/C6Lan.cpp', 'src/ArgbController.cpp',
                            '-o', out,
                        ], cwd=ROOT, check=True, timeout=60)
                    subprocess.run([out], cwd=folder, check=True, timeout=5)
