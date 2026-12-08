"""Drive a Light entry point with the unmodified PC Light transport (no ESP required)."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

C6 = os.environ.get('LIGHT_C6_WIRE_TEST') == '1'
if os.name != 'posix' or not (C6 or os.environ.get('LIGHT_C3_WIRE_TEST') == '1'):
    raise unittest.SkipTest('set LIGHT_C6_WIRE_TEST=1 or LIGHT_C3_WIRE_TEST=1 and PYTHONPATH to PC Light')

from pc_app.case_layout import DEFAULT_POSITIONS, default_group
from pc_app.light import layout
from pc_app.light.transport import LightSerial, RequestError
from pc_app.tests.test_light_layout import saved_record

FIRMWARE = Path(__file__).resolve().parents[2]


class PipeSerial:
    def __init__(self, process):
        self.process = process

    def reset_input_buffer(self):
        pass

    def write(self, data):
        count = self.process.stdin.write(data)
        self.process.stdin.flush()
        return count

    def read_until(self, size):
        import select
        if not select.select([self.process.stdout], [], [], 0.1)[0]:
            return b''
        return self.process.stdout.readline(size)

    def close(self):
        self.process.stdin.close()


class LightWireTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        temp = tempfile.TemporaryDirectory(prefix='light-wire-')
        cls.addClassCleanup(temp.cleanup)
        cls.executables = {}
        for enabled in (False, True):
            output = Path(temp.name) / ('provisioned' if enabled else 'unconfigured')
            flags = []
            if enabled:
                flags = ['-DLIGHT_FANARGB_TEST_PROVISIONED']
                if not C6:
                    flags.extend(['-DLIGHT_ARGB_GPIOS=3,4,-1,-1,-1,-1,-1,-1', '-DLIGHT_DS18_GPIO=5'])
            target = 'C6' if C6 else 'C3'
            result = subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                f'-DFANARGB_LIGHT_{target}=1', '-Iinclude', '-Itest/native/mock', *flags,
                'test/native/mock/Arduino.cpp', 'src/ArgbController.cpp',
                'src/Light/main.cpp', *(['src/Light/C6Network.cpp', 'src/Light/C6LanAuth.cpp', 'src/Light/C6Ota.cpp',
                                        'src/Light/C6PinConfig.cpp'] if C6 else []),
                'test/native/light_c3_driver.cpp', '-o', str(output)],
                cwd=FIRMWARE, capture_output=True, text=True, timeout=45)
            if result.returncode != 0:
                raise AssertionError(f'{target} Light native firmware did not build:\n' + result.stderr)
            cls.executables[enabled] = output

    def connect(self, enabled, probe=False):
        args = [self.executables[enabled], '--probe'] if probe else [self.executables[enabled]]
        process = subprocess.Popen(args, stdin=subprocess.PIPE,
                                   stdout=subprocess.PIPE, bufsize=0)
        assert process.stdin is not None and process.stdout is not None
        def finish():
            process.stdin.close()
            try:
                self.assertEqual(process.wait(timeout=5), 0)
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait()
                process.stdout.close()
        self.addCleanup(finish)
        wire = LightSerial(lambda: [{'device': 'test'}], lambda _: PipeSerial(process))
        self.addCleanup(wire.disconnect)
        wire.connect('test')
        return wire

    def test_default_has_no_outputs_or_cooling_and_reports_no_sensors(self):
        wire = self.connect(False)
        info = wire._version()
        self.assertEqual({key: info[key] for key in ('TARGET', 'FANMASK', 'ARGBMASK', 'DS18B20', 'SENSORS')},
                         dict(TARGET='ESP32C6_LIGHT' if C6 else 'ESP32C3_LIGHT', FANMASK='0', ARGBMASK='0',
                              DS18B20='0', SENSORS='0'))
        self.assertEqual(len(wire.state()['channels']), 8)
        self.assertFalse(any(ch['available'] for ch in wire.state()['channels']))
        self.assertEqual(wire._record('HTEMP?', 'HTEMP '), 'HTEMP ENABLED=0 VALID=0')
        self.assertEqual(wire._record('HTLIST?', 'HTSENSOR_END '), 'HTSENSOR_END COUNT=0')
        self.assertEqual(wire.lighting('network', {}), dict(enabled=False, connected=False, ip=None))
        with self.assertRaisesRegex(RequestError, 'unavailable'):
            wire.apply(1, 'power', True)
        for line in ('PUMP?', 'FAN 1 100', 'RPM', 'TEMP 1 250', 'STATUS',
                     'WIFI OFF EXTRA' if C6 else 'WIFI OFF', 'LED 1 1 2 3'):
            wire._write(line)
            with self.assertRaisesRegex(OSError, 'rejected'):
                wire._expect('OK', line)
        self.assertTrue(wire.state()['connected'])

    @unittest.skipUnless(C6, 'network provisioning is C6-only')
    def test_c6_usb_network_provisioning_does_not_echo_secrets(self):
        wire = self.connect(False)
        self.assertEqual(wire._version()['NETCFG'], '1')
        self.assertIn('ENABLED=0 CONNECTED=0', wire._record('MQTT CONFIG?', 'MQTT_CONFIG '))
        self.assertIn('TRUSTED=0 ARMED=0', wire._record('OTA?', 'OTA '))

        def command(line, reply):
            wire._write(line)
            wire._expect(reply, line)

        for bad in ('OTA ARM', 'WIFI SETHEX 41 KEEP', 'WIFI SETHEX 00 -',
                    'MQTT ON', 'MQTT BROKER bad/name 1883', 'MQTT AUTHHEX - 41'):
            with self.assertRaisesRegex(OSError, 'rejected'):
                command(bad, 'OK')
        password = 'pass word!'.encode().hex()
        command(f'WIFI SETHEX 4c414e {password}', 'OK WIFI_SET')
        status = wire._record('WIFI CONFIG?', 'WIFI_CONFIG ')
        self.assertIn('ENABLED=1 CONNECTED=0 SSID_HEX=4C414E PASSWORD_SET=1', status)
        self.assertNotIn(password.upper(), status.upper())
        command('WIFI SETHEX 4c414e KEEP', 'OK WIFI_SET')
        command('MQTT BROKER broker.local 1883', 'OK MQTT_SAVED')
        command(f'MQTT AUTHHEX 75736572 {password}', 'OK MQTT_SAVED')
        command('MQTT HA ON', 'OK MQTT_SAVED')
        status = wire._record('MQTT CONFIG?', 'MQTT_CONFIG ')
        self.assertIn('ENABLED=0 CONNECTED=0 HOST_HEX=', status)
        self.assertIn('AUTH=1 DISCOVERY=1', status)
        self.assertNotIn(password.upper(), status.upper())
        command('MQTT ON', 'OK MQTT_SAVED')
        command('MQTT CLEAR', 'OK MQTT_SAVED')
        self.assertIn('ENABLED=0 CONNECTED=0 HOST_HEX=-', wire._record('MQTT CONFIG?', 'MQTT_CONFIG '))
        command('WIFI OFF', 'OK WIFI_OFF')
        self.assertIn('SSID_HEX=- PASSWORD_SET=0', wire._record('WIFI CONFIG?', 'WIFI_CONFIG '))

    @unittest.skipIf(C6, 'C6 pin policy is checked separately')
    def test_pin_provisioning_rejects_reserved_duplicates_and_incomplete_maps(self):
        for pins, sensor, diagnostic in (
            ('3,4', -1, 'requires exactly eight'),
            ('18,-1,-1,-1,-1,-1,-1,-1', -1, 'reserved, or duplicate'),
            ('3,3,-1,-1,-1,-1,-1,-1', -1, 'reserved, or duplicate'),
            ('3,-1,-1,-1,-1,-1,-1,-1', 3, 'reserved, or duplicate'),
            ('-1,-1,-1,-1,-1,-1,-1,-1', 8, 'reserved Light DS18B20 GPIO'),
        ):
            with self.subTest(pins=pins, sensor=sensor):
                result = subprocess.run(['g++', '-std=c++11', '-fsyntax-only', '-Iinclude',
                    '-DFANARGB_LIGHT_C3=1', f'-DLIGHT_ARGB_GPIOS={pins}', f'-DLIGHT_DS18_GPIO={sensor}',
                    '-x', 'c++', '-'], input='#include "LightPins.h"\n', cwd=FIRMWARE,
                    capture_output=True, text=True, timeout=10)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(diagnostic, result.stderr)

    def test_provisioned_channels_effect_and_spatial_group_read_back(self):
        wire = self.connect(True)
        self.assertEqual([c['channel'] for c in wire.state()['channels'] if c['available']], [1, 2])
        wire.apply(1, 'rgb', '#010203')
        self.assertEqual(wire.state()['channels'][0]['color'], '#010203')
        wire.apply(1, 'effect', 'rainbow')
        wire.apply(1, 'power', False)
        config = wire.lighting('channel_get', {'channel': 1})
        expected = dict(channel=1, count=37, reverse=True, brightness=44, budget_ma=config['budget_ma'])
        if C6:
            expected['led_counts'] = {'ring': 37, 'hub': 0}
        self.assertEqual(wire.lighting('channel_set', dict(channel=1, count=37, reverse=True, brightness=44)), expected)
        self.assertTrue(wire.lighting('identify', {'channel': 1})['acknowledged'])
        for value in (True, False):
            self.assertTrue(wire.lighting('calibration', {'channel': 1, 'enabled': value})['acknowledged'])
        scene = dict(channel='all', mode=25, primary=[1, 2, 3], secondary=[4, 5, 6], speed=5,
                     brightness=81, direction=1)
        self.assertEqual([r['channel'] for r in wire.lighting('effect', scene)['effects']], [1, 2])
        self.assertTrue(all(r['active'] for r in wire.lighting('effects', {'channel': 'all'})['effects']))
        group = dict(default_group(), channels=[2, 1], layout=12)
        positions = [list(pos) for pos in DEFAULT_POSITIONS]
        result = wire.lighting('group_set', dict(slot=3, group=group, positions=positions))
        self.assertEqual((result['active_mask'], result['positions']), (3, positions))
        self.assertTrue(wire.lighting('group_save', {'slot': 3, 'boot': True})['group']['boot'])
        self.assertEqual(wire.lighting('group_stop', {'slot': 3})['active_mask'], 0)
        self.assertEqual(wire.lighting('group_start', {'slot': 3})['active_mask'], 3)
        self.assertEqual(wire._record('HTEMP?', 'HTEMP '), f'HTEMP ENABLED={int(not C6)} VALID=0')
        self.assertEqual(wire._record('HTLIST?', 'HTSENSOR_END '), 'HTSENSOR_END COUNT=0')

    def test_empty_layout_can_be_explicitly_seeded_then_edited_with_exact_readback(self):
        wire = self.connect(False)
        empty = wire.layout()
        self.assertTrue(empty['supported'])
        self.assertFalse(empty['writable'])
        original = saved_record()
        layout.write_snapshot(wire, b'', layout.encode(original))
        old = wire.layout()
        self.assertEqual(old['layout']['argb_names'][2], 'Strip')
        saved = wire.save_layout(old['revision'], {'argb_mask': 42})
        self.assertEqual(saved, wire.layout())
        original['settings']['installedArgbMaskV1'] = '42'
        self.assertEqual(layout.decode(layout.read_snapshot(wire)), original)
        with self.assertRaisesRegex(RequestError, 'changed'):
            wire.save_layout(old['revision'], {'argb_mask': 43})
        with self.assertRaisesRegex(OSError, 'rejected'):
            layout.write_snapshot(wire, b'', layout.encode(original))

    @unittest.skipIf(C6, 'C6 has no OneWire support')
    def test_ds18b20_readback_matches_legacy_client_and_drops_disconnected_samples(self):
        wire = self.connect(True, probe=True)
        wire._write('@tick')
        wire._expect('HARNESS_OK', 'test clock')
        self.assertRegex(wire._record('HTEMP?', 'HTEMP '), r'^HTEMP ENABLED=1 VALID=1 TEMP=236 AGE_MS=\d+$')
        self.assertRegex(wire._record('HTLIST?', 'HTSENSOR '),
                         r'^HTSENSOR 1 ROM=2801020304050607 VALID=1 KIND=DS18B20 TEMP=236 AGE_MS=\d+$')
        wire._expect('HTSENSOR_END COUNT=1', 'sensor list')
        wire._write('@lost')
        wire._expect('HARNESS_OK', 'mock probe disconnect')
        wire._write('@tick')
        wire._expect('HARNESS_OK', 'test clock')
        self.assertEqual(wire._record('HTEMP?', 'HTEMP '), 'HTEMP ENABLED=1 VALID=0')


if __name__ == '__main__':
    unittest.main()
