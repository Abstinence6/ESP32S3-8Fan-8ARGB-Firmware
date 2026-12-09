"""Production C++ LANSEC over loopback, with independent Python crypto/client."""
import base64
import hashlib
import os
from pathlib import Path
import select
import socket
import struct
import subprocess
import sys
import tempfile
from threading import Event
import time
import unittest
from unittest.mock import patch
import zlib

try:
    from cryptography.hazmat.primitives import hashes
    from cryptography.hazmat.primitives.ciphers.aead import AESGCM
    from cryptography.hazmat.primitives.kdf.hkdf import HKDF
    HAS_CRYPTO = True
except ImportError:
    HAS_CRYPTO = False

ROOT = Path(__file__).resolve().parents[2]
KEY = bytes.fromhex('11' * 32)
DEVICE_ID = '02a1b203dcfe'
LABEL = 'FANARGB-LAN-SEC-1'
HELLO = b'FANARGB-LAN-2\n'


class Peer:
    def __init__(self, port):
        self.socket = socket.create_connection(('127.0.0.1', port), 2,
                                                source_address=('127.0.0.2', 0))
        self.tx = self.rx = self.counter = 0
        if self.read(len(HELLO)) != HELLO:
            raise OSError('Unexpected LAN greeting')
        self.socket.sendall(HELLO)

    def read(self, count):
        data = bytearray()
        while len(data) < count:
            part = self.socket.recv(count - len(data))
            if not part:
                raise EOFError('LAN closed')
            data.extend(part)
        return bytes(data)

    def exchange(self, payload):
        self.tx += 1
        self.socket.sendall(struct.pack('>HI', len(payload), self.tx) + payload)
        count, sequence = struct.unpack('>HI', self.read(6))
        if sequence != self.rx + 1 or not 1 <= count <= 2048:
            raise OSError('Invalid response frame')
        self.rx = sequence
        return self.read(count)

    def public(self, command):
        return self.exchange((command + '\n').encode()).decode()

    def start(self, key=KEY, *, confirm=True):
        self.client = os.urandom(16)
        ready = self.public('LANSEC BEGIN ' + self.client.hex())
        fields = dict(token.split('=', 1) for token in ready.split() if '=' in token)
        if fields['V'] != '1' or fields['DEVICE_ID'] != DEVICE_ID or fields['CLIENT'] != self.client.hex():
            raise OSError('Invalid server challenge')
        if key == KEY and fields['KEY_ID'] != hashlib.sha256(KEY).hexdigest()[:16]:
            raise OSError('Unexpected pairing fingerprint')
        self.device = bytes.fromhex(fields['DEVICE'])
        self.keys = {direction: HKDF(algorithm=hashes.SHA256(), length=32,
                    salt=self.client + self.device, info=f'{LABEL}|{DEVICE_ID}|{direction}'.encode()).derive(key)
                     for direction in ('C2D', 'D2C')}
        return self.command('LANSEC CONFIRM') if confirm else ready

    def aad(self, direction, counter):
        return f'{LABEL}|{DEVICE_ID}|{self.client.hex()}|{self.device.hex()}|{direction}|{counter}'.encode()

    def encode(self, command):
        self.counter += 1
        data = command.encode() if isinstance(command, str) else command
        cipher = AESGCM(self.keys['C2D']).encrypt(self.device[:8] + struct.pack('>I', self.counter),
                                                data, self.aad('C2D', self.counter))
        return b'LANSEC ' + str(self.counter).encode() + b' ' + base64.b64encode(cipher) + b'\n'

    def decode(self, response):
        prefix, count, encoded = response.rstrip(b'\r\n').split(b' ')
        counter = int(count)
        if prefix != b'LANSEC' or counter != self.counter:
            raise OSError('Invalid secure response counter')
        return AESGCM(self.keys['D2C']).decrypt(self.device[:8] + struct.pack('>I', counter),
                base64.b64decode(encoded, validate=True), self.aad('D2C', counter)).decode()

    def command(self, command):
        return self.decode(self.exchange(self.encode(command)))

    def close(self):
        self.socket.close()


@unittest.skipUnless(HAS_CRYPTO and os.getenv('LIGHT_MBEDTLS_INCLUDE'),
                     'install cryptography and set LIGHT_MBEDTLS_INCLUDE to real mbedTLS 3.x headers')
class SecureLanTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.directory = tempfile.TemporaryDirectory(prefix='c6-lan-secure-')
        cls.addClassCleanup(cls.directory.cleanup)
        ports = []
        for kind in (socket.SOCK_STREAM, socket.SOCK_DGRAM, socket.SOCK_DGRAM):
            with socket.socket(type=kind) as probe:
                probe.bind(('127.0.0.1', 0)); ports.append(probe.getsockname()[1])
        cls.port, cls.ddp, cls.sacn = ports
        cls.executable = Path(cls.directory.name) / 'secure'
        subprocess.run([
            os.getenv('CXX', 'g++'), '-std=c++17', '-Wall', '-Wextra', '-Werror',
            '-DFANARGB_LIGHT_C6=1', '-DARDUINO_USB_CDC_ON_BOOT=1', '-DFANARGB_TEST_C6_AUTH=1',
            '-DFANARGB_TEST_C6_IDENTITY=1', '-Itest/native/c6_identity_mock',
            '-DFANARGB_TEST_C6_LOOPBACK=1', '-DFANARGB_TEST_C6_RGB_SOCKET=1',
            f'-DFANARGB_TEST_C6_LAN_PORT={cls.port}', f'-DFANARGB_TEST_C6_DDP_PORT={cls.ddp}',
            f'-DFANARGB_TEST_C6_SACN_PORT={cls.sacn}', '-Iinclude', '-Isrc/Light', '-Itest/native/mock',
            f"-I{os.environ['LIGHT_MBEDTLS_INCLUDE']}",
            'test/native/light_c6_secure_driver.cpp', 'test/native/mock/Arduino.cpp', 'src/ArgbController.cpp',
            'src/Light/C6Lan.cpp', 'src/Light/C6LanAuth.cpp', 'src/Light/C6LanService.cpp',
            'src/Light/C6DirectRgb.cpp', 'src/Light/C6Network.cpp', 'src/Light/C6PinConfig.cpp',
            'src/Light/C6Ota.cpp', os.getenv('LIGHT_MBEDCRYPTO_LINK', '-l:libmbedcrypto.so.16'),
            '-o', cls.executable], cwd=ROOT, check=True, timeout=60)

    def setUp(self):
        self.process = subprocess.Popen([self.executable], cwd=self.directory.name,
                                         stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.addCleanup(self.stop)
        self.assertTrue(select.select([self.process.stdout], [], [], 3)[0])
        self.assertEqual(self.process.stdout.readline(), b'ready\n')
        self.peer = Peer(self.port)
        self.addCleanup(lambda: self.peer.close())

    def stop(self):
        self.process.terminate(); self.process.wait(3)
        self.process.stdin.close(); self.process.stdout.close()

    def usb(self, line):
        self.process.stdin.write((line + '\n').encode()); self.process.stdin.flush()
        self.assertTrue(select.select([self.process.stdout], [], [], 2)[0])
        self.assertEqual(self.process.stdout.readline(), b'done\n')

    def reconnect(self):
        self.peer.close(); time.sleep(.03)
        self.peer = Peer(self.port)

    def pixels(self, source='127.0.0.2'):
        with socket.socket(type=socket.SOCK_DGRAM) as udp:
            udp.bind((source, 0))
            udp.sendto(bytes([0x41, 1, 1, 1, 0, 0, 0, 0, 0, 6, 50, 60, 70, 80, 90, 100]),
                       ('127.0.0.1', self.ddp))
        time.sleep(.03)

    def test_pairing_confidential_roundtrip_and_typed_management(self):
        public = self.peer.public('VERSION?')
        self.assertIn('LAN_AUTH=1 LAN_PAIRED=1 LAN_MAX=2048', public)
        self.assertIn('ERR LAN authentication required', self.peer.public('LED 1 1 2 3'))
        self.assertEqual(self.peer.start(), 'OK LANSEC\r\n')
        self.assertEqual(self.peer.command('PING'), 'PONG 5\r\n')
        version = self.peer.command('VERSION?')
        self.assertIn('TARGET=ESP32C6_LIGHT USB=CDC', version)
        self.assertIn('USB_MAC=' + DEVICE_ID, version)
        self.assertIn('PC_POWER=1 OTA_LAN=1', version)
        self.assertEqual(self.peer.command('WIFI SETHEX 64656d6f 70617373776f7264'), 'OK WIFI_SET\r\n')
        wifi = self.peer.command('WIFI CONFIG?')
        self.assertIn('SSID_HEX=64656D6F', wifi)
        self.assertIn('PASSWORD_SET=1', wifi)
        self.assertNotIn('70617373776', wifi.lower())
        self.assertEqual(self.peer.command('MQTT BROKER broker.local 1884'), 'OK MQTT_SAVED\r\n')
        self.assertIn('PORT=1884', self.peer.command('MQTT CONFIG?'))
        self.assertEqual(self.peer.command('LANAUTH CLEAR'), 'ERR LAN route\r\n')
        self.assertEqual(self.peer.command('OTA ARMLOCAL 7f000002 1024 ' + '00' * 32), 'ERR OTA USB only\r\n')
        self.assertEqual(self.peer.command('PC ON'), 'ERR PC unavailable\r\n')
        self.assertEqual(self.peer.command('PCPOLICY SET 1 12000 0 1 1'), 'OK PCPOLICY_SAVED\r\n')
        self.assertIn('TIMEOUT_MS=12000', self.peer.command('PCPOLICY?'))
        self.assertEqual(self.peer.command('PCHOST AWAKE'), 'OK PCHOST\r\n')
        self.assertIn('STATE=AWAKE', self.peer.command('PCHOST?'))
        self.assertEqual(len(self.peer.command('SPATIAL3D?').splitlines()), 10)

    def test_replay_and_bad_tag_close_without_executing(self):
        self.peer.start()
        packet = self.peer.encode('LED 1 10 20 30')
        self.assertEqual(self.peer.decode(self.peer.exchange(packet)), 'OK\r\n')
        with self.assertRaises((EOFError, ConnectionResetError, BrokenPipeError)):
            self.peer.exchange(packet)
        self.reconnect()
        self.assertIn('RGB=10,20,30', self.peer.public('ARGBSTATE?'))
        self.peer.start()
        packet = self.peer.encode('LED 1 99 88 77')
        prefix, count, encoded = packet.split(b' ')
        data = bytearray(base64.b64decode(encoded)); data[-1] ^= 1
        forged = prefix + b' ' + count + b' ' + base64.b64encode(data) + b'\n'
        with self.assertRaises((EOFError, ConnectionResetError, BrokenPipeError)):
            self.peer.exchange(forged)
        self.reconnect()
        self.assertIn('RGB=10,20,30', self.peer.public('ARGBSTATE?'))

    def test_wrong_key_old_session_plaintext_and_unconfirmed_commands_rejected(self):
        with self.assertRaises((EOFError, ConnectionResetError, BrokenPipeError)):
            self.peer.start(bytes.fromhex('22' * 32))
        self.reconnect(); self.peer.start()
        old = self.peer.encode('LED 1 99 88 77')
        self.reconnect(); self.peer.start()
        with self.assertRaises((EOFError, ConnectionResetError, BrokenPipeError)):
            self.peer.exchange(old)
        self.reconnect(); self.peer.start()
        with self.assertRaises((EOFError, ConnectionResetError, BrokenPipeError)):
            self.peer.public('PING')

    def test_confirmation_and_printable_bounded_inner_frames(self):
        self.peer.start(confirm=False)
        with self.assertRaises((EOFError, ConnectionResetError, BrokenPipeError)):
            self.peer.command('LED 1 99 88 77')
        for command in (b'PING\0', b'PING\n', b'x' * 769):
            with self.subTest(command=command[:8]):
                self.reconnect(); self.peer.start()
                with self.assertRaises((EOFError, ConnectionResetError, BrokenPipeError)):
                    self.peer.command(command)
        self.reconnect(); self.peer.start()
        self.assertEqual(self.peer.command('x' * 768), 'ERR LAN route\r\n')

    def spatial_apply(self, revision, *, box=(600, 500, 400), padded=False):
        number = (lambda value: f'{value:05d}') if padded else str
        rows = [
            ('FAN', (200, 300, 400, 1000, 0, 0, 0, 1000, 0, 120)),
            ('STRIP', (1000, 1000, 1000, -1000, 0, 0, 0, -1000, 0, 1000)),
            *[('NONE', (0,) * 10)] * 6,
        ]
        return ' '.join(['SPATIAL3D', 'APPLY', str(revision), *map(str, box),
                         *[value for kind, values in rows for value in (kind, *map(number, values))]])

    def test_atomic_spatial_long_frame_full_readback_and_stale_revision(self):
        self.peer.start()
        self.assertIn('SPATIAL3D_TX=1', self.peer.command('VERSION?'))
        original = self.peer.command('SPATIAL3D SNAPSHOT')
        header = dict(field.split('=', 1) for field in original.splitlines()[0].split()[1:])
        self.assertEqual(header['VERSION'], '2')
        revision = int(header['REV'])
        request = self.spatial_apply(revision, padded=True)
        self.assertGreater(len(request), 512)
        self.assertLessEqual(len(request), 768)
        # Rejection late in the complete encrypted payload cannot save the box
        # or the first channels. The reply is authenticated and keeps the session.
        for invalid in (request.rsplit(' ', 1)[0], request + ' extra', request[:-1] + '1'):
            with self.subTest(invalid=invalid[-20:]):
                self.assertEqual(self.peer.command(invalid), 'ERR arguments\r\n')
                self.assertEqual(self.peer.command('SPATIAL3D SNAPSHOT'), original)
        ack = self.peer.command(request)
        snapshot = self.peer.command('SPATIAL3D SNAPSHOT')
        new_header = dict(field.split('=', 1) for field in snapshot.splitlines()[0].split()[1:])
        self.assertEqual(ack, f"OK SPATIAL3D_SAVED REV={new_header['REV']}\r\n")
        self.assertNotEqual(header['REV'], new_header['REV'])
        self.assertEqual([new_header[key] for key in ('X', 'Y', 'Z', 'MASK')], ['600', '500', '400', '3'])
        self.assertEqual(len(snapshot.splitlines()), 10)
        self.assertIn('CH=1 KIND=FAN CENTER=200,300,400 U=1000,0,0 V=0,1000,0 SIZE=120', snapshot)
        self.assertIn('CH=2 KIND=STRIP CENTER=1000,1000,1000 U=-1000,0,0 V=0,-1000,0 SIZE=1000', snapshot)
        self.assertEqual(self.peer.command(request), 'ERR SPATIAL3D conflict\r\n')
        self.assertEqual(self.peer.command('SPATIAL3D SNAPSHOT'), snapshot)
        # Read queries at the exact secure inner bound must remain intact.
        self.assertEqual(self.peer.command('SPATIAL3D SNAPSHOT'.ljust(768)), snapshot)
        self.reconnect(); self.peer.start()
        self.assertEqual(self.peer.command('SPATIAL3D SNAPSHOT'), snapshot)

    def test_atomic_spatial_incomplete_transport_frame_never_commits(self):
        self.peer.start()
        original = self.peer.command('SPATIAL3D SNAPSHOT')
        header = dict(field.split('=', 1) for field in original.splitlines()[0].split()[1:])
        payload = self.peer.encode(self.spatial_apply(int(header['REV']), padded=True))
        frame = struct.pack('>HI', len(payload), self.peer.tx + 1) + payload
        self.peer.socket.sendall(frame[:-8])  # valid frame length, truncated ciphertext
        self.reconnect(); self.peer.start()
        self.assertEqual(self.peer.command('SPATIAL3D SNAPSHOT'), original)

    def test_spatial_snapshot_is_readable_while_gpio_restart_is_pending(self):
        self.peer.start()
        original = self.peer.command('SPATIAL3D SNAPSHOT')
        header = dict(field.split('=', 1) for field in original.splitlines()[0].split()[1:])
        self.assertEqual(self.peer.command('PINCFG SET 18 -1 -1 -1 -1 -1 -1 -1'), 'OK PINCFG_SAVED\r\n')
        self.assertEqual(self.peer.command('SPATIAL3D SNAPSHOT'), original)
        self.assertEqual(self.peer.command(self.spatial_apply(int(header['REV']))), 'ERR LAN GPIO pending\r\n')

    def test_metadata_transaction_disconnect_and_input_owner(self):
        self.peer.start()
        checksum = zlib.crc32(b'{}')
        begin = f'META BEGIN 0 2 {checksum}'
        self.assertEqual(self.peer.command(begin), f'META ACK {checksum} 0\r\n')
        self.reconnect(); self.peer.start()
        self.assertEqual(self.peer.command(begin), f'META ACK {checksum} 0\r\n')
        self.assertEqual(self.peer.command(f'META CHUNK {checksum} 0 7b7d'), f'META ACK {checksum} 2\r\n')
        self.assertEqual(self.peer.command(f'META COMMIT {checksum}'), f'OK META_SAVED {checksum}\r\n')
        self.assertEqual(self.peer.command(f'META READ {checksum} 0'), f'META DATA {checksum} 0 7B7D\r\n')
        self.assertEqual(self.peer.command('RFX SET 1 25 0 1 0 1000 1 255 0 0 0 0 255 5 100 0'), 'OK RFX\r\n')
        self.assertEqual(self.peer.command('RVAL 1 123'), 'OK RVAL\r\n')
        self.usb('USBINPUT')
        self.assertEqual(self.peer.command('RVAL 1 456'), 'ERR input owner\r\n')
        self.reconnect(); self.peer.start()
        self.assertIn('VALUE=999', self.peer.command('RFX? 1'))
        self.usb('ADVANCE')
        self.assertEqual(self.peer.command('RVAL 1 456'), 'OK RVAL\r\n')
        self.assertIn('VALUE=456', self.peer.command('RFX? 1'))

    def test_stream_claim_peer_lease_release_and_native_restore(self):
        self.peer.start()
        self.assertEqual(self.peer.command('LED 1 10 20 30'), 'OK\r\n')
        self.pixels()
        self.assertIn('CH=1 MODE=1', self.peer.command('ARGBSTATE?'))
        self.assertEqual(self.peer.command('RGBSTREAM CLAIM 1'), 'OK RGBSTREAM\r\n')
        self.pixels('127.0.0.3')
        self.assertIn('CH=1 MODE=1', self.peer.command('ARGBSTATE?'))
        self.pixels()
        self.assertIn('CH=1 MODE=3', self.peer.command('ARGBSTATE?'))
        self.assertEqual(self.peer.command('RGBSTREAM RELEASE 1'), 'OK RGBSTREAM\r\n')
        self.assertEqual(self.peer.command('RGBSTREAM?'), 'RGBSTREAM MASK=0 OWNED=0\r\n')
        self.assertIn('RGB=10,20,30', self.peer.command('ARGBSTATE?'))
        self.peer.command('RGBSTREAM CLAIM 1'); self.pixels()
        self.assertEqual(self.peer.command('LED 1 1 2 3'), 'OK\r\n')
        self.assertEqual(self.peer.command('RGBSTREAM?'), 'RGBSTREAM MASK=0 OWNED=0\r\n')
        self.peer.command('RGBSTREAM CLAIM 1'); self.pixels()
        self.reconnect()
        self.assertIn('RGB=1,2,3', self.peer.public('ARGBSTATE?'))

    def test_rotation_invalidates_live_session_and_usb_preempts_stream(self):
        self.peer.start(); self.peer.command('RGBSTREAM CLAIM 1'); self.pixels()
        self.usb('USBPIXEL'); self.pixels()
        self.assertEqual(self.peer.command('RGBSTREAM?'), 'RGBSTREAM MASK=0 OWNED=0\r\n')
        self.assertEqual(self.peer.command('LED 1 1 2 3'), 'ERR LAN ARGB streamed\r\n')
        self.usb('ROTATE')
        with self.assertRaises((EOFError, ConnectionResetError, BrokenPipeError)):
            self.peer.command('PING')
        self.reconnect()
        self.assertEqual(self.peer.start(bytes.fromhex('22' * 32)), 'OK LANSEC\r\n')

    @unittest.skipUnless(os.getenv('LIGHT_C6_PC_SOURCE'), 'set LIGHT_C6_PC_SOURCE to the matching PC checkout')
    def test_actual_desktop_cipher_device_profiles_and_management(self):
        source = str(Path(os.environ['LIGHT_C6_PC_SOURCE']).resolve())
        sys.path.insert(0, source)
        self.addCleanup(lambda: sys.path.remove(source))
        from pc_app.lan_control import LanPort, C6_TARGETS, verify_lan_identity
        from pc_app.light.lan import C6Wire, LightLan, Selection
        from pc_app.light.lan_security import Pairing, PairingStore
        from pc_app.light import layout

        self.peer.close(); time.sleep(.03)
        original = socket.create_connection
        with patch('pc_app.lan_control.address', side_effect=lambda value: value), \
             patch('pc_app.lan_control.socket.create_connection', side_effect=lambda _, timeout:
                   original(('127.0.0.1', self.port), timeout, source_address=('127.0.0.2', 0))):
            port = LanPort('127.0.0.1', limit=2048)
        self.addCleanup(port.close)
        cancelled = Event()
        caps = verify_lan_identity(port, cancelled, DEVICE_ID, C6_TARGETS[0],
                                   allowed_targets=C6_TARGETS, replay_readback=False)
        self.assertIn('RELEASE', caps)
        wire = C6Wire(port, cancelled, caps)
        wire.authenticate(Pairing(DEVICE_ID, C6_TARGETS[0], KEY))
        self.assertTrue(wire.authenticated)
        self.assertEqual(wire.capabilities['USB_MAC'], DEVICE_ID)
        self.assertEqual(len(wire.capabilities['USB_ELF']), 64)
        owner = LightLan(pairings=PairingStore(None))
        self.addCleanup(owner.close)
        owner._wire = wire; owner._session = 'a' * 32
        owner._selection = Selection('127.0.0.1', DEVICE_ID, C6_TARGETS[0])
        device = owner.device(owner._session)

        snapshot = device.argb_profile(owner._session, [1, 2], 3)
        self.assertEqual([row['channel'] for row in snapshot['zones']], [1, 2])
        desired = dict(zones=[dict(channel=1, effect='solid', color='#0a141e', brightness=70),
                             dict(channel=2, effect='rainbow', brightness=80)], groups=[])
        self.assertEqual(device.argb_profile(owner._session, [1, 2], 3, desired), desired)
        self.assertEqual(device.argb_profile(owner._session, [1, 2], 3), desired)

        payload = b'{"integration":"LANSEC metadata"}'
        self.assertEqual(layout.read_snapshot(wire), b'')
        layout.write_snapshot(wire, b'', payload)
        self.assertEqual(layout.read_snapshot(wire), payload)
        policy = dict(enabled=True, timeout_ms=12000, startup='standalone', host_events=True, restore_stream=True)
        self.assertEqual(device.presence('set', policy, session=owner._session), {'supported': True, 'policy': policy})
        self.assertEqual(device.gpio()['effective'][:2], [18, 19])
        self.assertEqual(device.pc_state(session=owner._session)['state'], 'unknown')
        self.assertEqual(device.network_settings('mqtt', 'broker', dict(broker='broker.local', port=1884))['port'], 1884)

        reactive = dict(source=25, fallback=0, style=1, low=200, high=800, pattern=1,
                        primary=[255, 0, 0], secondary=[0, 0, 255], speed=5, brightness=100, direction=0)
        read = device.lighting('reactive_set', dict(channel=1, scene=reactive), session=owner._session)
        self.assertEqual(read['scene'], reactive)
        device.lighting_inputs(owner._session, 'RFX', values=[(1, 456)])
        self.assertEqual(device.lighting('reactive_get', dict(channel=1), session=owner._session)['value'], 456)
        audio = dict(style=1, gain=100, brightness=90, primary=[1, 2, 3], secondary=[4, 5, 6])
        self.assertEqual(device.lighting('audio_set', dict(channel=2, scene=audio), session=owner._session)['scene'], audio)
        device.lighting_inputs(owner._session, 'AUDIO', levels=(10, 20, 30, 40))
        self.assertTrue(device.lighting('audio_get', dict(channel=2), session=owner._session)['fresh'])
        device._claim_rgb(wire, 3)
        self.assertEqual(owner._rgb_mask, 3)
        device.release_rgb_stream()
        self.assertEqual(owner._rgb_mask, 0)
        spatial = device.lighting('spatial_read', {}, session=owner._session)
        self.assertEqual(len(spatial['channels']), 8)
        geometry = dict(channel=1, kind='FAN', center=[200, 300, 400],
                        u=[1000, 0, 0], v=[0, 1000, 0], size=120)
        spatial = device.lighting('spatial_set', dict(box=[400, 500, 600], channels=[geometry], revision=spatial['revision']),
                                  session=owner._session)
        self.assertEqual(spatial['box'], [400, 500, 600])
        self.assertEqual(spatial['channels'][0], geometry)
        self.assertEqual(spatial['mask'] & 1, 1)
        self.assertEqual(device.lighting('spatial_read', {}, session=owner._session), spatial)
