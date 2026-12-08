"""Native C6 PC state, persisted wiring and real MQTT worker; no board or broker."""
import os
import json
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class LightC6PcMqttTest(unittest.TestCase):
    def native(self, name, sources, extra=()):
        with tempfile.TemporaryDirectory(prefix='light-c6-pc-') as folder:
            executable = Path(folder) / name
            subprocess.run([
                os.environ.get('CXX', 'g++'), '-std=c++17', '-pthread', '-Wall', '-Wextra', '-Werror',
                '-Wformat', '-Werror=format-security', '-DFANARGB_LIGHT_C6=1',
                '-DARDUINO_ARCH_ESP32=1', '-DCONFIG_IDF_TARGET_ESP32C6=1',
                '-Iinclude', '-Itest/native/mock', '-Itest/native/pc_power_mock',
                *extra, *sources, '-o', executable,
            ], cwd=ROOT, check=True, timeout=60)
            result = subprocess.run([executable], cwd=folder, timeout=10,
                                    text=True, capture_output=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            return result.stdout

    def test_polarity_persistence_gpio_binding_and_state_gated_pulses(self):
        self.native('pc-state', ['test/native/test_light_c6_pc_state.cpp',
                                'src/Light/C6PinConfig.cpp', 'test/native/mock/Arduino.cpp'])

    def test_independent_bounded_release_timer(self):
        self.native('pc-pulse', ['test/native/test_light_pc_power_pulse.cpp'])

    def test_real_mqtt_worker_commands_discovery_and_feedback(self):
        output = self.native('pc-mqtt', ['test/native/test_light_c6_pc_mqtt.cpp',
                                        'src/Light/LightMqtt.cpp', 'src/Light/C6PinConfig.cpp',
                                        'src/ArgbController.cpp', 'test/native/mock/Arduino.cpp'],
                             ['-Itest/native/c6_pc_mqtt_mock'])
        switch, button = map(json.loads, output.splitlines())
        self.assertEqual(switch['command_topic'], '~/pc/set')
        self.assertEqual(switch['state_topic'], '~/pc/state')
        self.assertIs(switch['optimistic'], False)
        self.assertEqual((switch['payload_on'], switch['payload_off']), ('ON', 'OFF'))
        self.assertEqual(button['command_topic'], '~/pc/force_off/set')
        self.assertEqual(button['payload_press'], 'PRESS')
        self.assertNotIn('state_topic', button)
        self.assertEqual(switch['device'], button['device'])
        self.assertNotEqual(switch['unique_id'], button['unique_id'])
        for entity, available in ((switch, '~/pc/availability'),
                                  (button, '~/pc/force_off/availability')):
            self.assertEqual(entity['qos'], 0)
            self.assertIs(entity['retain'], False)
            self.assertEqual(entity['availability_mode'], 'all')
            self.assertEqual(entity['availability'], [{'topic': '~/availability'}, {'topic': available}])
            self.assertNotIn('availability_topic', entity)


if __name__ == '__main__':
    unittest.main()
