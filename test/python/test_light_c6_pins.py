"""Compile-time provisioning checks for the ESP32-C6 Light target."""
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2]
EMPTY = '-1,-1,-1,-1,-1,-1,-1,-1'


class LightC6PinsTest(unittest.TestCase):
    def compile(self, pins=None, sensor=None, checks=''):
        flags = ['-DFANARGB_LIGHT_C6=1']
        if pins is not None:
            flags.append(f'-DLIGHT_ARGB_GPIOS={pins}')
        if sensor is not None:
            flags.append(f'-DLIGHT_DS18_GPIO={sensor}')
        return subprocess.run(['g++', '-std=c++11', '-fsyntax-only', '-Iinclude',
                               *flags, '-x', 'c++', '-'],
                              cwd=ROOT, input='#include "LightPins.h"\n' + checks,
                              capture_output=True, text=True, timeout=10)

    def test_no_default_argb_or_sensor_pins(self):
        result = self.compile(checks='''
constexpr bool allDisabled(unsigned n) {
    return n == 0 || (lightpins::kArgbPins[n - 1] == -1 && allDisabled(n - 1));
}
static_assert(allDisabled(lightpins::kArgbPinCount), "GPIO assigned to ARGB by default");
''')
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_explicit_c6_header_candidates_are_accepted(self):
        for pins in ('0,1,2,3,18,19,20,23', '21,22,-1,-1,-1,-1,-1,-1'):
            with self.subTest(pins=pins):
                result = self.compile(pins)
                self.assertEqual(result.returncode, 0, result.stderr)

    def test_usb_uart_straps_external_jtag_flash_and_out_of_range_are_reserved(self):
        for pin in (*range(4, 18), *range(24, 31), -2, 31):
            with self.subTest(pin=pin):
                self.assertIn('Invalid, reserved, or duplicate Light ARGB GPIO',
                              self.compile(f'{pin},-1,-1,-1,-1,-1,-1,-1').stderr)

    def test_rejects_incomplete_or_duplicate_maps(self):
        self.assertIn('requires exactly eight', self.compile('2,3').stderr)
        self.assertIn('Invalid, reserved, or duplicate Light ARGB GPIO',
                      self.compile('2,2,-1,-1,-1,-1,-1,-1').stderr)

    def test_sensor_provisioning_is_not_supported(self):
        self.assertIn('ESP32-C6 Light does not support OneWire', self.compile(EMPTY, 22).stderr)


if __name__ == '__main__':
    unittest.main()
