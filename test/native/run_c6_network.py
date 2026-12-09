#!/usr/bin/env python3
"""Offline C6 MQTT, OTA parsing and real P-256 verification; no network or device."""
import argparse
import hashlib
import os
from pathlib import Path
import socket
import subprocess
import tempfile

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec, utils

ROOT = Path(__file__).resolve().parents[2]


def run(*args):
    subprocess.run(args, cwd=ROOT, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mbedtls_include', type=Path)
    parser.add_argument('--mbedcrypto-link', default='-lmbedcrypto')
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='c6-network-') as folder:
        exe = Path(folder) / 'test'
        cxx = [os.environ.get('CXX', 'g++'), '-std=c++17', '-Wall', '-Wextra', '-Werror',
               '-DFANARGB_LIGHT_C6=1', '-Iinclude', '-Itest/native/mock']
        run(*cxx, '-DFANARGB_TEST_C6_AUTH=1', '-Isrc/Light', f'-I{args.mbedtls_include.resolve()}',
            'test/native/test_light_c6_lan_auth.cpp', 'src/Light/C6LanAuth.cpp', 'test/native/mock/Arduino.cpp',
            args.mbedcrypto_link, '-o', exe)
        run(exe)
        print('PASS: LAN pairing persistence, damaged-record fail-closed and nonce handshake', flush=True)
        waveshare = ('-DFANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED=1',)
        variants = [('generic UART', 0, ()),
                    ('Waveshare UART', 0, (*waveshare, '-DFANARGB_LIGHT_OTA_VERSION=6')),
                    ('Waveshare CDC', 1, (*waveshare, '-DFANARGB_LIGHT_OTA_VERSION=10',
                                          '-DFANARGB_LIGHT_C6_DEFAULT_MAP=1'))]
        for name, cdc, board_flags in variants:
            run(*cxx, f'-DARDUINO_USB_CDC_ON_BOOT={cdc}', *board_flags,
                'test/native/test_light_c6_ota_wire.cpp', '-o', exe)
            run(exe)
            print(f'PASS: {name} OTA routes, lengths, target, board, pin map and version', flush=True)
        run(*cxx, 'test/native/test_light_c6_mqtt.cpp', 'src/ArgbController.cpp',
            'src/Light/C6PinConfig.cpp', 'src/Light/C6Ota.cpp',
            'test/native/mock/Arduino.cpp', '-o', exe)
        run(exe)
        print('PASS: MQTT replay/session fencing, live actuation and readback', flush=True)
        run(*cxx, f'-I{args.mbedtls_include.resolve()}', 'test/native/test_light_c6_ota_signature.cpp',
            args.mbedcrypto_link, '-o', exe)
        key = ec.generate_private_key(ec.SECP256R1())
        other = ec.generate_private_key(ec.SECP256R1())

        def encode_public(private):
            return private.public_key().public_bytes(serialization.Encoding.X962,
                                                      serialization.PublicFormat.UncompressedPoint).hex()

        def signed(message):
            r, s = utils.decode_dss_signature(key.sign(message, ec.ECDSA(hashes.SHA256())))
            return (r.to_bytes(32, 'big') + s.to_bytes(32, 'big')).hex()

        run(exe, encode_public(key), encode_public(other), signed(b'C6 Light signed OTA offline test'))
        print('PASS: real ECDSA verification accepts signed bytes and rejects wrong key, hash and signature', flush=True)
        for rollback in (False, True):
            run(*cxx, '-DARDUINO_USB_CDC_ON_BOOT=1', '-DARDUINO_ARCH_ESP32=1', '-DCONFIG_IDF_TARGET_ESP32C6=1',
                *(['-DCONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=1'] if rollback else []),
                '-Itest/native/c6_ota_mock', '-Itest/native/pc_power_mock',
                f'-I{args.mbedtls_include.resolve()}', 'test/native/test_light_c6_boot_health.cpp',
                'src/Light/C6Ota.cpp', 'test/native/mock/Arduino.cpp',
                args.mbedcrypto_link, '-o', exe)
            run(exe)
        for name, cdc, board_flags in variants:
            with socket.socket() as probe:
                probe.bind(('127.0.0.1', 0))
                port = probe.getsockname()[1]
            nvs_wrap = ('-DFANARGB_LIGHT_C6_PRESERVE_NVS=1', '-Wl,--wrap=nvs_flash_init')
            run(*cxx, f'-DARDUINO_USB_CDC_ON_BOOT={cdc}', *board_flags,
                '-Itest/native/c6_ota_mock', '-Itest/native/pc_power_mock', '-pthread', '-DARDUINO_ARCH_ESP32=1', '-DCONFIG_IDF_TARGET_ESP32C6=1',
                f'-DFANARGB_LIGHT_OTA_PORT={port}',
                f'-I{args.mbedtls_include.resolve()}', 'test/native/test_light_c6_ota_service.cpp',
                'src/Light/C6Ota.cpp', 'src/Light/C6PinConfig.cpp', 'test/native/mock/Arduino.cpp',
                *nvs_wrap, args.mbedcrypto_link, '-o', exe)
            image = bytearray(1024)
            image[0:4] = b'\xe9\x01\x02\x20'
            image[23] = 1
            image[12] = 13
            image[28:32] = (768).to_bytes(4, 'little')
            image[32:36] = bytes.fromhex('3254cdab')
            transport = 'CDC' if cdc else 'UART'
            image[0x120:0x148] = f'FANARGB-OTA-V1:ESP32C6-LIGHT-{transport}'.encode().ljust(40, b'\0')
            image[0x148:0x150] = b'\xff' * 8
            image[0x150:0x154] = (0x01020304).to_bytes(4, 'little')
            if board_flags:
                image[0x154:0x16c] = b'FANARGB-WS-C6-ZERO-V1'.ljust(24, b'\0')
            image = bytes(image)
            subprocess.run((exe, encode_public(key), hashlib.sha256(image).hexdigest(), signed(image)),
                           cwd=ROOT, input=image, check=True, timeout=10)
            print(f'PASS: {name} signed OTA loopback trust, admission, disarm, hash, boot selection and PC GPIO safety', flush=True)
            subprocess.run((exe, encode_public(key), hashlib.sha256(image).hexdigest(), signed(image), 'secure'),
                           cwd=ROOT, input=image, check=True, timeout=10)
            print(f'PASS: {name} authenticated LAN OTA peer/hash, expiry, revoke, corruption and boot selection', flush=True)
            if board_flags and cdc:
                subprocess.run((exe, encode_public(key), hashlib.sha256(image).hexdigest(), signed(image), 'local'),
                               cwd=ROOT, input=image, check=True, timeout=10)
                print('PASS: Waveshare CDC local OTA admission, expiry, disarm, corruption rejection, boot selection and PC GPIO safety', flush=True)


if __name__ == '__main__':
    main()
