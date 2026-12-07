"""Check the board identity used when packaging C6 Light builds."""
import unittest

from scripts.package_c6_light import ENVIRONMENTS, WAVESHARE_ZERO_ENVIRONMENTS, signed_ota_metadata


class LightC6ReleaseMetadataTest(unittest.TestCase):
    def test_waveshare_requires_exact_marker_in_first_segment(self):
        marker = b'FANARGB-WS-C6-ZERO-V1'.ljust(24, b'\0')
        for generic, waveshare, transport in zip(ENVIRONMENTS, WAVESHARE_ZERO_ENVIRONMENTS, ('CDC', 'UART')):
            with self.subTest(transport=transport):
                image = bytearray(1024)
                image[:2] = b'\xe9\x01'
                image[12] = 13
                image[28:32] = (0x180).to_bytes(4, 'little')
                image[32:36] = bytes.fromhex('3254cdab')
                image[0x120:0x148] = f'FANARGB-OTA-V1:ESP32C6-LIGHT-{transport}'.encode().ljust(40, b'\0')
                image[0x148:0x150] = b'\xff' * 8
                image[0x150] = 6
                self.assertNotIn('board', signed_ota_metadata(generic, image))
                with self.assertRaises(ValueError):
                    signed_ota_metadata(waveshare, image)
                image[0x154:0x16c] = marker
                self.assertEqual(signed_ota_metadata(waveshare, image)['board'], 'WAVESHARE_ESP32_C6_ZERO')
                with self.assertRaises(ValueError):
                    signed_ota_metadata(generic, image)
                image[28:32] = (0x16b - 32).to_bytes(4, 'little')
                with self.assertRaises(ValueError):
                    signed_ota_metadata(waveshare, image)
                image[28:32] = (0x180).to_bytes(4, 'little')
                image[0x16b] = 1  # Includes the marker's zero padding.
                with self.assertRaises(ValueError):
                    signed_ota_metadata(waveshare, image)
