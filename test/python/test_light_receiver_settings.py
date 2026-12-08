"""Native tests for the production receiver NVS policy; no physical ESP."""
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
import unittest

ROOT = Path(__file__).resolve().parents[2]

class ReceiverSettingsTest(unittest.TestCase):
    def test_nonvolatile_receiver_policy_and_failures(self):
        with TemporaryDirectory(prefix='light-receiver-nvs-') as folder:
            binary = Path(folder) / 'receiver-policy'
            subprocess.run([os.environ.get('CXX', 'g++'), '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            'test/native/test_receiver_settings.cpp', '-o', str(binary)],
                           cwd=ROOT, timeout=30, check=True)
            subprocess.run([str(binary)], cwd=folder, timeout=5, check=True)
