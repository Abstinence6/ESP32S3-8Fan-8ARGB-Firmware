"""Send loopback E1.31 through PC Light and a PTY into the production C6 loop."""
import http.client
import json
import os
from pathlib import Path
import select
import signal
import socket
import subprocess
import tempfile
import time
import unittest

if os.name != 'posix' or os.environ.get('LIGHT_C6_WIRE_TEST') != '1':
    raise unittest.SkipTest('set LIGHT_C6_WIRE_TEST=1 and PYTHONPATH to PC Light (requires pyserial)')

import termios
import tty
from serial import Serial
from pc_app.light.server import create_server
from pc_app.light.transport import BAUD, LightSerial
from pc_app.sacn_bridge import encode_rgb_frame
from pc_app.tests.test_sacn import make_sacn

FIRMWARE = Path(__file__).resolve().parents[2]


class LightC6RgbTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        temp = tempfile.TemporaryDirectory(prefix='light-c6-rgb-')
        cls.addClassCleanup(temp.cleanup)
        cls.executables = [Path(temp.name) / name for name in ('uart', 'cdc')]
        for cdc, executable in enumerate(cls.executables):
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            '-DFANARGB_LIGHT_C6=1', f'-DARDUINO_USB_CDC_ON_BOOT={cdc}',
                            '-Iinclude', '-Itest/native/mock', 'test/native/mock/Arduino.cpp',
                            'src/ArgbController.cpp', 'src/Light/main.cpp', 'src/Light/C6Network.cpp', 'src/Light/C6LanAuth.cpp',
                            'src/Light/C6Ota.cpp', 'src/Light/C6PinConfig.cpp', 'test/native/light_c6_rgb_driver.cpp',
                            '-o', str(executable)], cwd=FIRMWARE, check=True, timeout=45)

    def connect(self, *, cdc=False, finite_cdc=False):
        master, slave = os.openpty()
        tty.setraw(slave, termios.TCSANOW)
        args = [self.executables[cdc]]
        if finite_cdc:
            args.append('--finite-cdc')
        self.process = subprocess.Popen(args, stdin=master, stdout=subprocess.PIPE,
                                        bufsize=0)
        os.close(master)
        self.addCleanup(self.finish, slave)
        self.port = os.ttyname(slave)
        self.wire = LightSerial(lambda: [{'device': self.port}],
                                lambda path: Serial(path, BAUD, timeout=0.1, write_timeout=0.3))
        self.addCleanup(self.wire.disconnect)
        self.wire.connect(self.port)
        self.colors = {}
        self.pending = b''

    def finish(self, slave):
        os.close(slave)
        try:
            self.assertEqual(self.process.wait(timeout=5), 0)
        finally:
            if self.process.poll() is None:
                self.process.kill()
                self.process.wait()
            self.process.stdout.close()

    def command(self, line, reply):
        self.wire._write(line)
        self.wire._expect(reply, line)

    def observe(self, timeout):
        output = self.process.stdout
        if not select.select([output], [], [], timeout)[0]:
            return False
        chunk = os.read(output.fileno(), 4096)
        self.assertTrue(chunk, 'native LED observer exited')
        *lines, self.pending = (self.pending + chunk).split(b'\n')
        for line in lines:
            pin, colors = line.split()
            self.colors[int(pin)] = bytes.fromhex(colors.decode('ascii'))
        return True

    def expect_colors(self, expected, timeout=1.0):
        deadline = time.monotonic() + timeout
        while any(self.colors.get(pin) != rgb for pin, rgb in expected.items()):
            if not self.observe(max(0, deadline - time.monotonic())):
                self.fail(f'NeoPixel RGB: expected {expected!r}, observed {self.colors!r}')

    def assert_no_show(self, timeout=0.05):
        self.assertFalse(self.observe(timeout), f'unexpected NeoPixel update: {self.colors!r}')

    def send_rgb(self, raw):
        self.wire._write_bytes(raw)

    def two_pixel_strip(self):
        self.command('STRIP 1 2', 'OK STRIP_SAVED')
        self.expect_colors({18: bytes(6)})
        while self.observe(0.05):
            pass  # drain initial render of the other provisioned strip

    def test_loopback_bridge_delivers_exact_pixels_to_both_c6_pins(self):
        self.connect(cdc=True, finite_cdc=True)
        self.command('STRIP 1 170', 'OK STRIP_SAVED')
        self.command('STRIP 2 2', 'OK STRIP_SAVED')
        self.assertEqual(self.wire._version().get('USB_RGB'), '1')
        first = bytes.fromhex('ff0100 0203ee a55a0a') + b'\x01\x02\x03' * 167
        second = bytes.fromhex('aa0d00 00ff20')
        with create_server(controller=self.wire, port=0, openrgb_port=0) as server, \
                socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sender:
            sender.sendto(make_sacn(1, first.ljust(512, b'\0')), server.openrgb.address)
            sender.sendto(make_sacn(2, second.ljust(512, b'\0')), server.openrgb.address)
            sender.sendto(make_sacn(3, first.ljust(512, b'\0')), server.openrgb.address)
            server.service_actions()
            self.expect_colors({18: first, 19: second})
            self.assertEqual(set(self.colors), {18, 19})
            channels = self.wire.state()['channels']
            self.assertEqual(len(channels), 8)
            self.assertEqual(channels[0]['effect'], 'external')
        self.command('ALLOFF', 'OK')
        self.expect_colors({18: bytes(510), 19: bytes(6)})

    def test_fragmented_frame_crc_and_ascii_line_boundary(self):
        self.connect()
        self.two_pixel_strip()
        rgb = bytes.fromhex('0d0aa5 5a00ff')
        packet = encode_rgb_frame(1, rgb)
        boundary_packet = encode_rgb_frame(1, b'ABCDEF')
        self.assertNotIn(b'\n', boundary_packet)
        self.send_rgb(b'LED 1 1 ' + boundary_packet + b'\n')
        self.assertEqual(self.wire._serial.read_until(), b'ERR malformed or oversized line\n')
        self.assertEqual(self.wire._version()['USB_RGB'], '1')
        self.assert_no_show()
        self.send_rgb(packet[:-1] + bytes((packet[-1] ^ 1,)) + b'VERSION?\n')
        self.assertTrue(self.wire._serial.read_until().startswith(b'FW '))
        self.assert_no_show()
        self.send_rgb(packet[:6])
        self.assert_no_show()
        self.send_rgb(packet[6:])
        self.expect_colors({18: rgb})

    def test_invalid_headers_quarantine_payload_until_idle(self):
        self.connect()
        self.two_pixel_strip()
        for header in (b'\xa5!', b'\xa5\x5a\x00', b'\xa5\x5a\x09',
                       b'\xa5\x5a\x01\x00\x00', b'\xa5\x5a\x01\xab\x00',
                       b'\xa5\x5a\x01\x03\x00', b'\xa5\x5a\x03\x01\x00'):
            with self.subTest(header=header):
                self.send_rgb(header + b'\nLED 1 100 0 0\n')
                self.assert_no_show(0.34)
                self.assertEqual(self.wire._serial.in_waiting, 0)
                self.assertEqual(self.wire._version()['USB_RGB'], '1')
        rgb = bytes.fromhex('ff0201')
        self.send_rgb(encode_rgb_frame(1, rgb))
        self.expect_colors({18: rgb + bytes(3)})

    def test_truncated_frame_cannot_latch_after_idle_or_wall_deadline(self):
        self.connect()
        self.two_pixel_strip()
        packet = encode_rgb_frame(1, b'abcdef')
        self.send_rgb(packet[:-1])
        self.assert_no_show(0.34)
        self.assertEqual(self.wire._version()['USB_RGB'], '1')

        # Each gap stays inside the idle deadline, but the whole frame takes >1 s.
        self.send_rgb(packet[:5])
        for value in packet[5:]:
            self.assert_no_show(0.16)
            self.send_rgb(bytes((value,)))
        self.send_rgb(b'\nLED 1 100 0 0\n')
        self.assert_no_show(0.34)
        self.assertEqual(self.wire._serial.in_waiting, 0)
        self.assertEqual(self.wire._version()['USB_RGB'], '1')
        self.send_rgb(packet)
        self.expect_colors({18: b'abcdef'})

    def test_cdc_reset_clears_pixels_and_requires_a_new_ping(self):
        self.connect(cdc=True)
        self.command('STRIP 1 2', 'OK STRIP_SAVED')
        self.command('STRIP 2 1', 'OK STRIP_SAVED')
        self.command('LED 2 1 2 3', 'OK')
        self.command('BRIGHT 2 255', 'OK')
        self.send_rgb(encode_rgb_frame(1, b'abcdef'))
        self.expect_colors({18: b'abcdef', 19: bytes.fromhex('010203')})
        next_frame = encode_rgb_frame(1, b'xxxxxx')
        self.send_rgb(next_frame[:-1])
        self.assert_no_show()
        self.process.send_signal(signal.SIGUSR1)
        self.expect_colors({18: bytes(6), 19: bytes.fromhex('010203')})
        self.send_rgb(next_frame)
        self.assert_no_show()
        self.command('PING', 'PONG 5')
        self.send_rgb(next_frame)
        self.expect_colors({18: b'xxxxxx'})

    def test_disabling_bridge_expires_only_external_pixels(self):
        self.connect()
        self.command('STRIP 1 1', 'OK STRIP_SAVED')
        self.command('STRIP 2 1', 'OK STRIP_SAVED')
        self.command('LED 2 1 2 3', 'OK')
        self.command('BRIGHT 2 255', 'OK')
        with create_server(controller=self.wire, port=0, openrgb_port=0) as server, \
                socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sender:
            sender.sendto(make_sacn(1, b'abc'), server.openrgb.address)
            server.service_actions()
            self.expect_colors({18: b'abc', 19: bytes.fromhex('010203')})
        self.expect_colors({18: bytes(3)}, timeout=3.5)
        self.assertEqual(self.colors[19], bytes.fromhex('010203'))
        self.assertEqual(self.wire.state()['channels'][0]['effect'], 'off')

    def test_pc_reconnect_drops_old_colors_and_queued_udp(self):
        self.connect()
        self.command('STRIP 1 1', 'OK STRIP_SAVED')
        with create_server(controller=self.wire, port=0, openrgb_port=0) as server, \
                socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sender:
            def post(path, payload):
                conn = http.client.HTTPConnection(server.authority, timeout=2)
                try:
                    conn.request('POST', path, json.dumps(payload),
                                 {'Origin': server.origin, 'Content-Type': 'application/json'})
                    server.handle_request()
                    reply = conn.getresponse()
                    self.assertEqual((reply.status, json.load(reply)), (200, {'ok': True}))
                finally:
                    conn.close()

            sender.sendto(make_sacn(1, b'abc'), server.openrgb.address)
            server.service_actions()
            self.expect_colors({18: b'abc'})
            post('/api/disconnect', {})
            sender.sendto(make_sacn(1, b'old'), server.openrgb.address)
            post('/api/connect', {'port': self.port})
            self.expect_colors({18: bytes(3)})
            time.sleep(0.06)
            server.service_actions()
            self.assert_no_show()
            sender.sendto(make_sacn(1, b'new'), server.openrgb.address)
            time.sleep(0.06)
            server.service_actions()
            self.expect_colors({18: b'new'})


if __name__ == '__main__':
    unittest.main()
