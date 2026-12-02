# ESP32S3-8Fan-8ARGB-Firmware

ESP32-S3 C++ firmware, PlatformIO environments, GPIO configuration, native tests and Web UI.

See [protocol](docs/PROTOCOL.md), [prototype instructions](docs/N16R8_PROTOTYPE.md), [LC25 firmware](docs/LC25_FIRMWARE.md), [wiring](docs/WIRING.md) and [release instructions](docs/RELEASING.md). Build with `pio run`; run `bash test/native/run.sh`. LC25 remains an engineering build; DC safety guards are unchanged. Cross-language CI uses an immutable compatible Software commit for interoperability tests and verification through the desktop updater.

## Builds and updates

Branches, pull requests and manual runs produce a verified development ZIP and
separate debug symbols. A new stable version is published only for a pushed
`vMAJOR.MINOR.PATCH` tag whose source belongs to `main` history, after all tests
and both PlatformIO builds pass. Publication rejects an existing release or an
older version. The first split release must be newer than **v1.0.41**.

The installable package is
`ESP32S3-N16R8-PROTOTYPE-R2-firmware.zip`: matching application and full images,
flash components, manifest and checksums. The locked LC25 build has a different
hardware target and is checked separately. The Software updater uses this
repository for Firmware releases and its own repository for the Windows app.

## Related repositories

- [Software](https://github.com/Abstinence6/ESP32S3-8Fan-8ARGB-Software)
- [Firmware](https://github.com/Abstinence6/ESP32S3-8Fan-8ARGB-Firmware)
- [Hardware](https://github.com/Abstinence6/ESP32S3-8Fan-8ARGB-Hardware)

## Migration

- Source: [ESP32S3-8Fan-8ARGB at `3f2ec598be1e`](https://github.com/Abstinence6/ESP32S3-8Fan-8ARGB/tree/3f2ec598be1e832601decf4e3de2f78e218c3cfb).
- Filtered Git history; commit IDs change after filtering. Original source, branches and releases are untouched.
- [Original project documentation](https://github.com/Abstinence6/ESP32S3-8Fan-8ARGB/blob/3f2ec598be1e832601decf4e3de2f78e218c3cfb/README.md).
- [Existing combined releases](https://github.com/Abstinence6/ESP32S3-8Fan-8ARGB/releases) remain available for historical recovery. Old installed desktop versions still contain the old update URL; install a split-aware Software build once to migrate.
- The combined release workflow is archived. Firmware publication now belongs to this repository; creating a branch or a PR does not publish a stable release.
