"""Merge and verify both ESP32-C6 Light builds offline using PlatformIO metadata."""
import argparse
import csv
import hashlib
import json
from pathlib import Path
import subprocess
import sys

ENVIRONMENTS = ('esp32c6_light_native_usb', 'esp32c6_light_uart')
WAVESHARE_ZERO_ENVIRONMENTS = ('esp32c6_light_waveshare_zero_native_usb', 'esp32c6_light_waveshare_zero_uart')
WAVESHARE_ZERO_BOARD = 'WAVESHARE_ESP32_C6_ZERO'
WAVESHARE_ZERO_MARKER = b'FANARGB-WS-C6-ZERO-V1'.ljust(24, b'\0')


def signed_ota_metadata(environment, image):
    transport = 'CDC' if environment.endswith('_native_usb') else 'UART'
    target = f'FANARGB-OTA-V1:ESP32C6-LIGHT-{transport}'
    version = int.from_bytes(image[0x150:0x154], 'little')
    segment_end = 32 + int.from_bytes(image[28:32], 'little')
    if (len(image) < 1024 or image[0] != 0xe9 or image[12:14] != b'\x0d\x00'
            or image[32:36] != b'\x32\x54\xcd\xab'
            or not 0x154 <= segment_end <= len(image)
            or image[0x120:0x148] != target.encode('ascii').ljust(40, b'\0')
            or image[0x148:0x150] != b'\xff' * 8 or not version):
        raise ValueError(f'{environment}: not a signed-OTA-capable C6 Light app')
    waveshare = segment_end >= 0x16c and image[0x154:0x16c] == WAVESHARE_ZERO_MARKER
    if waveshare != (environment in WAVESHARE_ZERO_ENVIRONMENTS):
        raise ValueError(f'{environment}: unexpected or missing Waveshare board marker')
    release = dict(chip_id=13, transport=transport, target=target, map_hex=image[0x148:0x150].hex(),
                   version=version, size=len(image), sha256=hashlib.sha256(image).hexdigest(),
                   signature=None, signature_format='ECDSA-P256-SHA256-RAW-RS')
    if waveshare:
        release['board'] = WAVESHARE_ZERO_BOARD
    return release


def esptool(*args):
    return subprocess.check_output([sys.executable, '-m', 'esptool', '--chip', 'esp32c6', *args],
                                   text=True)


def package(environment, metadata, out, signed_ota=False):
    image_paths = {Path(row['path']).name: (int(row['offset'], 0), Path(row['path']))
                   for row in metadata['extra']['flash_images']}
    if set(image_paths) != {'bootloader.bin', 'partitions.bin', 'boot_app0.bin'}:
        raise ValueError(f'{environment}: unexpected framework flash components')
    boot_offset, _ = image_paths['bootloader.bin']
    ota_offset, ota = image_paths['boot_app0.bin']
    partition_offset, partitions = image_paths['partitions.bin']
    if boot_offset != 0:
        raise ValueError(f'{environment}: full BIN must start at offset zero')
    decoded = subprocess.check_output([
        sys.executable, ota.parent.parent / 'gen_esp32part.py', partitions], text=True)
    table = {row[0]: row for row in csv.reader(line for line in decoded.splitlines()
                                              if line and not line.startswith('#'))}
    app_slot = table['app0']
    app_offset = int(app_slot[3], 0)
    if (app_slot[1:3] != ['app', 'ota_0'] or table['otadata'][1:3] != ['data', 'ota']
            or int(table['otadata'][3], 0) != ota_offset or partition_offset >= ota_offset
            or ota.stat().st_size > int(table['otadata'][4].removesuffix('K')) * 1024):
        raise ValueError(f'{environment}: framework offsets disagree with the partition table')
    firmware = Path(metadata['prog_path']).with_suffix('.bin')
    if firmware.stat().st_size > int(app_slot[4].removesuffix('K')) * 1024:
        raise ValueError(f'{environment}: app exceeds its slot')
    image_paths[firmware.name] = (app_offset, firmware)
    components = sorted(image_paths.values())
    merged = out / f'{environment}-full.bin'
    app = out / f'{environment}-app.bin'
    args = [value for offset, path in components for value in (hex(offset), path)]
    esptool('merge-bin', '--flash-mode', 'keep', '--flash-size', 'keep', '--flash-freq', 'keep',
            '-o', merged, *args)
    app.write_bytes(firmware.read_bytes())
    if signed_ota:
        release = signed_ota_metadata(environment, app.read_bytes())
        if (app_slot[3:5] != ['0x10000', '1280K'] or
                table['app1'][1:5] != ['app', 'ota_1', '0x150000', '1280K']):
            raise ValueError(f'{environment}: unsupported OTA partition pair')
        release.update(app=app.name, active_initial=app_offset, ota_slots=[0x10000, 0x150000],
                       slot_size=0x140000, full_recovery=merged.name)
        if environment in WAVESHARE_ZERO_ENVIRONMENTS:
            release.update(flash_layout_mb=4, status_led_gpio=8)
        (out / f'{environment}-metadata.json').write_text(json.dumps(release, indent=2) + '\n', encoding='utf-8')
    full = merged.read_bytes()
    previous = 0
    offsets = []
    for offset, path in components:
        component = path.read_bytes()
        end = offset + len(component)
        if (not component or offset < previous or full[offset:end] != component
                or full[previous:offset] != b'\xff' * (offset - previous)):
            raise ValueError(f'{environment}: component or gap mismatch at {offset:#x}')
        offsets.append(f'{offset:#07x}  {path.name}  {len(component)} bytes')
        previous = end
    if previous != len(full):
        raise ValueError(f'{environment}: trailing bytes in merged image')
    report = [*offsets, '', decoded]
    for path in (app, merged):
        info = esptool('image-info', path)
        if ('Chip ID: 13 (ESP32-C6)' not in info or 'Flash size: 4MB' not in info
                or info.count('(valid)') != 2):
            raise ValueError(f'{path.name}: unexpected C6 header or invalid checksum/hash\n{info}')
        report.extend((path.name, info))
    (out / f'{environment}-verification.txt').write_text('\n'.join(report), encoding='utf-8')
    return (app, merged)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('metadata', type=Path, help='pio project metadata --json-output-path file')
    parser.add_argument('output', type=Path, help='new output directory')
    parser.add_argument('--signed-ota-layout', action='store_true', help='validate the OTA descriptor and emit unsigned build metadata')
    parser.add_argument('--waveshare-zero', action='store_true', help='package only the GPIO8 status-enabled Waveshare builds')
    args = parser.parse_args()
    metadata = json.loads(args.metadata.read_text(encoding='utf-8'))
    args.output.mkdir()
    environments = WAVESHARE_ZERO_ENVIRONMENTS if args.waveshare_zero else ENVIRONMENTS
    files = [path for name in environments for path in package(name, metadata[name], args.output, args.signed_ota_layout)]
    sums = ''.join(f'{hashlib.sha256(path.read_bytes()).hexdigest()}  {path.name}\n' for path in files)
    (args.output / 'SHA256SUMS').write_text(sums, encoding='ascii')
    print(sums, end='')


if __name__ == '__main__':
    main()
