"""Budget checks use actual BIN lengths and both SDK-format OTA partitions."""
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
import unittest

from scripts.check_c6_size import MIN_HEADROOM_BYTES, inspect, ota_slots


ROOT = Path(__file__).resolve().parents[2]
ENVIRONMENT = 'esp32c6_light_waveshare_zero_uart'


def partitions(*, app1_size=0x140000):
    rows = [
        (1, 2, 0x9000, 0x5000, 'nvs'),
        (1, 0, 0xe000, 0x2000, 'otadata'),
        (0, 0x10, 0x10000, 0x140000, 'app0'),
        (0, 0x11, 0x150000, app1_size, 'app1'),
        (1, 0x82, 0x290000, 0x160000, 'spiffs'),
    ]
    data = b''.join(struct.pack('<2sBBII16sI', b'\xaa\x50', kind, sub, start, size,
                               name.encode(), 0) for kind, sub, start, size, name in rows)
    data += b'\xeb\xeb' + b'\xff' * 14 + hashlib.md5(data).digest()
    return data.ljust(0xc00, b'\xff')


class C6SizeBudgetTest(unittest.TestCase):
    def setUp(self):
        self.folder = Path(self.enterContext(TemporaryDirectory()))
        (self.folder / 'partitions.bin').write_bytes(partitions())

    def image(self, size):
        data = bytearray(size)
        data[0] = 0xe9
        data[12] = 13
        (self.folder / 'firmware.bin').write_bytes(data)
        return bytes(data)

    def test_exact_spare_boundary_passes_and_one_extra_byte_fails(self):
        limit = 0x140000 - MIN_HEADROOM_BYTES
        image = self.image(limit)
        report = inspect(self.folder, ENVIRONMENT)
        self.assertTrue(report['passed'])
        self.assertEqual(report['headroom_bytes'], MIN_HEADROOM_BYTES)
        self.assertEqual(report['app_sha256'], hashlib.sha256(image).hexdigest())
        self.assertEqual([r['offset'] for r in report['ota_slots']], [0x10000, 0x150000])
        self.image(limit + 1)
        self.assertFalse(inspect(self.folder, ENVIRONMENT)['passed'])

    def test_current_r23_and_r24_sizes_expose_insufficient_spare_space(self):
        for size, spare in ((1290992, 19728), (1300112, 10608)):
            with self.subTest(size=size):
                self.image(size)
                report = inspect(self.folder, ENVIRONMENT)
                self.assertEqual(report['headroom_bytes'], spare)
                self.assertFalse(report['passed'])
                self.assertTrue(inspect(self.folder, ENVIRONMENT, 0)['passed'])

    def test_zero_budget_still_rejects_an_image_larger_than_its_slot(self):
        self.image(0x140001)
        self.assertFalse(inspect(self.folder, ENVIRONMENT, 0)['passed'])

    def test_changed_ota_partition_and_corrupt_table_are_rejected(self):
        with self.assertRaisesRegex(ValueError, 'ABI changed'):
            ota_slots(partitions(app1_size=0x150000))
        corrupt = bytearray(partitions())
        corrupt[35] ^= 1
        with self.assertRaisesRegex(ValueError, 'checksum mismatch'):
            ota_slots(bytes(corrupt))
        with self.assertRaises(ValueError):
            ota_slots(partitions()[:-1])

    def test_wrong_chip_missing_files_and_invalid_budget_fail(self):
        for size in (16, 1023):
            self.image(size)
            with self.assertRaises(ValueError):
                inspect(self.folder, ENVIRONMENT)
        image = bytearray(self.image(2048))
        image[12] = 9  # ESP32-S3
        (self.folder / 'firmware.bin').write_bytes(image)
        with self.assertRaises(ValueError):
            inspect(self.folder, ENVIRONMENT)
        self.image(2048)
        with self.assertRaises(ValueError):
            inspect(self.folder, ENVIRONMENT, -1)
        with self.assertRaises(ValueError):
            inspect(self.folder, 'esp32s3')
        (self.folder / 'partitions.bin').unlink()
        with self.assertRaises(OSError):
            inspect(self.folder, ENVIRONMENT)

    def test_cli_fails_gate_but_keeps_actionable_report_and_summary(self):
        self.image(1300112)
        output, summary = self.folder / 'report.json', self.folder / 'summary.md'
        result = subprocess.run([sys.executable, str(ROOT / 'scripts/check_c6_size.py'),
            str(self.folder), '--environment', ENVIRONMENT, '--output', str(output),
            '--summary', str(summary)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertFalse(json.loads(output.read_text())['passed'])
        self.assertIn('10,608 B', summary.read_text())
        self.assertIn('32,768 B', result.stdout)


if __name__ == '__main__':
    unittest.main()
