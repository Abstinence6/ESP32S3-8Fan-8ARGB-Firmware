# ESP32S3-8Fan-8ARGB-Firmware

ESP32-S3 C++ firmware, PlatformIO environments, GPIO configuration, native tests and Web UI.

See [protocol](docs/PROTOCOL.md), [prototype instructions](docs/N16R8_PROTOTYPE.md), [LC25 firmware](docs/LC25_FIRMWARE.md) and [wiring](docs/WIRING.md). Build with `pio run`; run `bash test/native/run.sh`. LC25 remains an engineering build; DC safety guards are unchanged. Cross-language CI uses the migration-pinned Software commit for compatibility tests and image validation.

## Related repositories

- [Software](https://github.com/Abstinence6/ESP32S3-8Fan-8ARGB-Software)
- [Firmware](https://github.com/Abstinence6/ESP32S3-8Fan-8ARGB-Firmware)
- [Hardware](https://github.com/Abstinence6/ESP32S3-8Fan-8ARGB-Hardware)

## Migration

- Source: [ESP32S3-8Fan-8ARGB at `3f2ec598be1e`](https://github.com/Abstinence6/ESP32S3-8Fan-8ARGB/tree/3f2ec598be1e832601decf4e3de2f78e218c3cfb).
- Filtered Git history; commit IDs change after filtering. Original source, branches and releases are untouched.
- [Original project documentation](https://github.com/Abstinence6/ESP32S3-8Fan-8ARGB/blob/3f2ec598be1e832601decf4e3de2f78e218c3cfb/README.md).
- [Existing combined releases](https://github.com/Abstinence6/ESP32S3-8Fan-8ARGB/releases) remain the update source during migration.
- The old combined release workflow is archived where relevant. Independent release publication and updater routing require a separate coordinated change.
