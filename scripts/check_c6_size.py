"""Enforce spare space in the actual, unchanged C6 OTA partition pair."""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import struct


MIN_HEADROOM_BYTES = 32 * 1024
ENVIRONMENTS = {
    'esp32c6_light_native_usb', 'esp32c6_light_uart',
    'esp32c6_light_waveshare_zero_native_usb', 'esp32c6_light_waveshare_zero_uart',
}
EXPECTED_SLOTS = ((0x10, 0x10000, 0x140000), (0x11, 0x150000, 0x140000))


def ota_slots(data: bytes) -> list[dict]:
    """Read the SDK's 32-byte partition entries and verify its MD5/end marker."""
    if len(data) != 0xc00:
        raise ValueError('Expected the SDK 3 KiB binary partition table.')
    rows, hashed = [], bytearray()
    digest_seen = False
    for offset in range(0, len(data), 32):
        entry = data[offset:offset + 32]
        if entry == b'\xff' * 32:
            if not digest_seen or data[offset:] != b'\xff' * (len(data) - offset):
                raise ValueError('Missing partition checksum or unexpected trailing data.')
            break
        if entry[:2] == b'\xeb\xeb':
            if digest_seen or entry[:16] != b'\xeb\xeb' + b'\xff' * 14 or entry[16:] != hashlib.md5(hashed).digest():
                raise ValueError('Partition table checksum mismatch.')
            digest_seen = True
            continue
        if digest_seen:
            raise ValueError('Partition entry follows the table checksum.')
        magic, kind, subtype, start, size, name, flags = struct.unpack('<2sBBII16sI', entry)
        if magic != b'\xaa\x50' or not size or start + size > 4 * 1024 * 1024:
            raise ValueError('Invalid partition entry or flash boundary.')
        hashed.extend(entry)
        if kind == 0:
            if flags:
                raise ValueError('Unexpected app partition flags.')
            rows.append(dict(name=name.split(b'\0', 1)[0].decode('ascii'),
                             subtype=subtype, offset=start, size=size))
    else:
        raise ValueError('Partition table has no end marker.')
    rows.sort(key=lambda row: row['subtype'])
    if tuple((row['subtype'], row['offset'], row['size']) for row in rows) != EXPECTED_SLOTS:
        raise ValueError('C6 OTA partition ABI changed; this check never expands the slots.')
    return rows


def inspect(build: Path, environment: str, minimum_headroom: int = MIN_HEADROOM_BYTES) -> dict:
    if environment not in ENVIRONMENTS:
        raise ValueError('Expected a supported C6 Light environment.')
    partition_bytes = (build / 'partitions.bin').read_bytes()
    slots = ota_slots(partition_bytes)
    slot_bytes = min(row['size'] for row in slots)
    if type(minimum_headroom) is not int or not 0 <= minimum_headroom <= slot_bytes - 1024:
        raise ValueError('Invalid minimum spare-space budget.')
    image = (build / 'firmware.bin').read_bytes()
    if len(image) < 1024 or image[0] != 0xe9 or image[12:14] != b'\x0d\0':
        raise ValueError('Expected a built ESP32-C6 application image.')
    headroom = slot_bytes - len(image)
    return dict(schema=1, environment=environment, app_bytes=len(image),
                app_sha256=hashlib.sha256(image).hexdigest(),
                partitions_sha256=hashlib.sha256(partition_bytes).hexdigest(),
                ota_slots=slots, slot_bytes=slot_bytes, headroom_bytes=headroom,
                minimum_headroom_bytes=minimum_headroom,
                utilization_percent=round(100 * len(image) / slot_bytes, 3),
                passed=headroom >= minimum_headroom)


def summary(report: dict) -> str:
    status = 'PASS' if report['passed'] else 'FAIL: insufficient OTA spare space'
    return (f"### C6 app size: {report['environment']}\n\n"
            '| App image | OTA slot | Spare space | Required spare space | Result |\n'
            '| ---: | ---: | ---: | ---: | --- |\n'
            f"| {report['app_bytes']:,} B | {report['slot_bytes']:,} B | "
            f"{report['headroom_bytes']:,} B | {report['minimum_headroom_bytes']:,} B | {status} |\n\n"
            f"App SHA-256: `{report['app_sha256']}`. Both existing OTA slots are checked.\n")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path, help='PlatformIO environment build directory')
    parser.add_argument('--environment', required=True, choices=sorted(ENVIRONMENTS))
    parser.add_argument('--minimum-headroom', type=int, default=MIN_HEADROOM_BYTES,
                        help='Spare bytes required in each OTA slot (default: 32768)')
    parser.add_argument('--output', type=Path, help='Write a JSON report, including on a budget failure')
    parser.add_argument('--summary', type=Path, help='Append the report to a CI Markdown summary')
    args = parser.parse_args()
    try:
        report = inspect(args.build, args.environment, args.minimum_headroom)
    except (OSError, ValueError, UnicodeError, struct.error) as exc:
        parser.exit(2, f'C6 size check failed: {exc}\n')
    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    text = summary(report)
    if args.summary:
        with args.summary.open('a', encoding='utf-8') as stream:
            stream.write(text + '\n')
    print(text, end='')
    return 0 if report['passed'] else 1


if __name__ == '__main__':
    raise SystemExit(main())
