"""Exercise the real C6 console, effects and direct RGB together on loopback."""
import os
from pathlib import Path
import socket
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class LightC6EffectsTest(unittest.TestCase):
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
