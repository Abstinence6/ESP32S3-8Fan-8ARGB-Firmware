"""Run the production C6 serial entry point with fake GPIO/NVS on both transports."""
import configparser
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class LightC6RuntimePinsTest(unittest.TestCase):
    def test_nvs_initialization_preserves_existing_settings_on_all_c6_builds(self):
        config = configparser.ConfigParser(interpolation=None)
        config.read(ROOT / 'platformio.ini')
        for name in ('esp32c6_light_uart', 'esp32c6_light_native_usb'):
            flags = config['env:' + name]['build_flags']
            self.assertIn('FANARGB_LIGHT_C6_PRESERVE_NVS=1', flags)
            self.assertEqual(flags.count('--wrap=nvs_flash_init'), 1)
        for name, base in (('esp32c6_light_waveshare_zero_uart', 'esp32c6_light_uart'),
                           ('esp32c6_light_waveshare_zero_native_usb', 'esp32c6_light_native_usb')):
            flags = config['env:' + name]['build_flags']
            self.assertIn('${env:' + base + '.build_flags}', flags)
            self.assertNotIn('--wrap=nvs_flash_init', flags)
        with tempfile.TemporaryDirectory(prefix='light-c6-nvs-') as folder:
            for cdc, default_map in ((0, False), (1, False), (1, True)):
                with self.subTest(cdc=cdc, default_map=default_map):
                    out = Path(folder) / f'preserve-{cdc}-{int(default_map)}'
                    subprocess.run([
                        os.environ.get('CXX', 'g++'), '-std=c++17', '-pthread', '-Wall', '-Wextra', '-Werror',
                        '-DARDUINO_ARCH_ESP32=1', '-DCONFIG_IDF_TARGET_ESP32C6=1', '-DFANARGB_LIGHT_C6=1',
                        '-DFANARGB_LIGHT_C6_PRESERVE_NVS=1', '-Wl,--wrap=nvs_flash_init',
                        f'-DARDUINO_USB_CDC_ON_BOOT={cdc}',
                        *(['-DFANARGB_LIGHT_C6_DEFAULT_MAP=1'] if default_map else []),
                        '-Iinclude', '-Isrc/Light', '-Itest/native/mock', '-Itest/native/pc_power_mock',
                        'src/Light/C6PinConfig.cpp', 'test/native/mock/Arduino.cpp',
                        'test/native/test_light_c6_nvs_preservation.cpp', '-o', out,
                    ], cwd=ROOT, check=True, timeout=45)
                    subprocess.run([out], cwd=folder, check=True, timeout=5)

    def test_pc_power_gpio_and_one_shot_timer(self):
        with tempfile.TemporaryDirectory(prefix='light-c6-power-') as folder:
            out = Path(folder) / 'power-wire'
            subprocess.run([
                os.environ.get('CXX', 'g++'), '-std=c++17', '-pthread', '-Wall', '-Wextra', '-Werror',
                '-DARDUINO_ARCH_ESP32=1', '-DCONFIG_IDF_TARGET_ESP32C6=1', '-DFANARGB_LIGHT_C6=1',
                '-Iinclude', '-Itest/native/mock', '-Itest/native/pc_power_mock',
                'src/Light/C6PinConfig.cpp', 'test/native/mock/Arduino.cpp',
                'test/native/test_light_pc_power_wire.cpp', '-o', out,
            ], cwd=ROOT, check=True, timeout=45)
            subprocess.run([out], cwd=folder, check=True, timeout=5)

    def test_waveshare_status_led_patterns_and_eight_strip_outputs(self):
        with tempfile.TemporaryDirectory(prefix='light-c6-status-') as folder:
            for cdc in (0, 1):
                out = Path(folder) / f'status-{cdc}'
                profile_flags = (['-DFANARGB_LIGHT_OTA_VERSION=9', '-DFANARGB_LIGHT_C6_DEFAULT_MAP=1']
                                 if cdc else ['-DFANARGB_LIGHT_OTA_VERSION=6'])
                subprocess.run([
                    os.environ.get('CXX', 'g++'), '-std=c++17', '-Wall', '-Wextra', '-Werror',
                    '-DFANARGB_LIGHT_C6=1', f'-DARDUINO_USB_CDC_ON_BOOT={cdc}',
                    '-DFANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED=1', '-DFANARGB_LIGHT_C6_STRIP_RMT=1', *profile_flags,
                    '-Iinclude', '-Itest/native/mock', '-Itest/native/c6_status_mock', 'src/Light/main.cpp',
                    'test/native/test_light_c6_pincfg.cpp', 'test/native/mock/Arduino.cpp',
                    'src/ArgbController.cpp', 'src/Light/C6Network.cpp', 'src/Light/C6LanAuth.cpp', 'src/Light/C6Ota.cpp',
                    'src/Light/C6PinConfig.cpp', '-o', out,
                ], cwd=ROOT, check=True, timeout=45)
                scenarios = ('gpio14', 'status-gpio', 'status-led', 'status-patterns', 'status-failures', 'status-argb-readback', 'strip-rmt')
                if cdc:
                    scenarios += ('default-map', 'persisted-override', 'disabled', 'version', 'duplicate', 'reserved',
                                  'crc', 'truncated', 'type', 'unavailable', 'lookup-error', 'read-error',
                                  'default-lighting-unavailable', 'roles-crc', 'roles-duplicate', 'roles-reserved')
                for scenario in scenarios:
                    with self.subTest(cdc=cdc, scenario=scenario):
                        subprocess.run([out, scenario], cwd=folder, check=True, timeout=5)

    def test_serial_roundtrip_and_boot_guards(self):
        with tempfile.TemporaryDirectory(prefix='light-c6-pincfg-') as folder:
            for cdc in (0, 1):
                out = Path(folder) / f'pincfg-{cdc}'
                console = out.with_suffix('.o')
                cxx = [
                    os.environ.get('CXX', 'g++'), '-std=c++17', '-Wall', '-Wextra', '-Werror',
                    '-DFANARGB_LIGHT_C6=1', f'-DARDUINO_USB_CDC_ON_BOOT={cdc}',
                    '-Iinclude', '-Itest/native/mock',
                ]
                subprocess.run([
                    *cxx, '-DARDUINO_ARCH_ESP32=1', '-DCONFIG_IDF_TARGET_ESP32C6=1',
                    '-Itest/native/c6_identity_mock', '-c', 'src/Light/main.cpp', '-o', console,
                ], cwd=ROOT, check=True, timeout=45)
                subprocess.run([
                    *cxx, console, 'test/native/test_light_c6_pincfg.cpp',
                    'test/native/mock/Arduino.cpp', 'src/ArgbController.cpp',
                    'src/Light/C6Network.cpp', 'src/Light/C6LanAuth.cpp', 'src/Light/C6Ota.cpp', 'src/Light/C6PinConfig.cpp',
                    '-o', out,
                ], cwd=ROOT, check=True, timeout=45)
                for args in ([], ['console-sync'], ['unavailable'], ['lighting-unavailable'], ['version'],
                             ['duplicate'], ['reserved'], ['crc'], ['truncated'], ['disabled'], ['gpio14'], ['pc-roles']):
                    with self.subTest(cdc=cdc, scenario=args or 'save and reboot'):
                        subprocess.run([out, *args], cwd=folder, check=True, timeout=5)
