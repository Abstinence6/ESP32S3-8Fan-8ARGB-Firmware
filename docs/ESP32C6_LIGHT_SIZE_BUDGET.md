# C6 application size and OTA spare space

The C6 release workflows require **32,768 bytes of spare space in each existing OTA slot**. Each slot remains `0x140000` (1,310,720 bytes), at app0 `0x10000` and app1 `0x150000`. The resulting maximum release app BIN is 1,277,952 bytes. This is a budget on the complete application image, including its headers, padding and checksum, rather than PlatformIO's smaller section-size estimate.

## Measured local builds, 9 December 2026

All columns below were built in the same workspace with PlatformIO 6.1.18, pioarduino 55.03.36, Arduino 3.3.6 / ESP-IDF 5.5.2, GCC 14.2.0+20251107 and NeoPixel 1.15.2. The unchanged baseline source was `60cb19d6f441f8e143faec9b997f719a57a940f6`. The candidate column keeps the baseline counters; the final column includes the release-counter change.

| Connector | Baseline BIN, r23/r24 | Typed-LTO candidate, r23/r24 | Final local BIN, r25/r26 | Saved bytes | Final spare space | Above the 32 KiB budget |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| CDC | 1,291,296 | 1,267,104 | 1,267,104 | 24,192 | 43,616 | 10,848 |
| UART | 1,300,400 | 1,275,328 | 1,275,328 | 25,072 | 35,392 | 2,624 |

These are measured local working-tree images, not measurements of a subsequent CI run or published release. The baseline is a local rebuild, not the downloaded r23/r24 release asset. Build paths and diagnostic strings can affect size slightly. Every CI build measures its own actual BIN and publishes that image's SHA-256 with the budget result; use that report when assessing a release.

Both final local partition tables and bootloaders were byte-identical to their corresponding baselines. The partition-table SHA-256 was `148b959cbff1c38aa8e1d5c0ba9d612c54997b945e56a63f41223eef650653a1` in all four builds. No partition size, NVS layout, GPIO map, network protocol or precompiled ESP-IDF component was changed.

## How the space is recovered

`scripts/c6_lto.py` enables GCC link-time optimization for the C6 application, Arduino core and source libraries, while retaining `-Os`. The pinned platform already uses the LTO-aware `gcc-ar` and `gcc-ranlib`. The final link also enables LTO explicitly and treats `-Wlto-type-mismatch` as an error. The existing `-fno-exceptions` policy, SDK unwind sections and NVS initialization wrapper remain in place. C3 and S3 environments do not use this script.

NeoPixel 1.15.2 has an incompatible C/C++ declaration for `espShow`: its C++ caller declares a `uint16_t` pin and `uint8_t` rate flag, while `esp.c` implements a `uint8_t` pin and `bool` flag. `C6NeoPixelAbi.cpp` supplies a typed adapter with explicit conversions. A file-scoped define renames only the `esp.c` implementation; the vendor files remain unmodified. This permits valid cross-module optimization without hiding the mismatch or dropping LED functionality. Legal C6 GPIO values and the 800 kHz flag preserve their original values across this boundary.

The C6-only source filter adds that adapter and retains all existing production sources. The Waveshare release counters advance to CDC r25 and UART r26. The generic C6 counters and all pin/transport defaults remain unchanged. `-Oz` was measured but gave no additional saving on this toolchain and is not retained.

## Gate and reports

Run a normal build, then check its generated files:

```sh
pio run -e esp32c6_light_waveshare_zero_uart
python scripts/check_c6_size.py .pio/build/esp32c6_light_waveshare_zero_uart \
  --environment esp32c6_light_waveshare_zero_uart \
  --output size-reports/C6-size-UART.json
```

The checker validates the SDK partition-table checksum and end marker, both exact OTA slot offsets/sizes, the C6 image header, and the complete BIN length. It reports spare bytes, minimum spare bytes, utilization and SHA-256 values. Insufficient spare space returns a failing exit status but still writes the JSON report and optional Markdown summary. A larger image fails even when running a diagnostic check with a zero minimum budget.

Both keyless and external-signing-input workflows run this gate before packaging. They retain the report in a separate Actions artifact, including on a budget failure. Existing release and signing-input artifact contents remain unchanged. The report does not replace the packager's image/metadata checks or OTA signature verification.

## Verification

The six size-budget tests cover the exact boundary, one-byte overrun, existing undersized margins, oversized images, altered/corrupt partition tables, wrong chip, invalid inputs and failure reports. C6 native/Python regression checks cover USB/LAN effects and geometry, NVS preservation, MQTT, the actual desktop secure-LAN client, real mbedTLS P-256 verification and boot/OTA recovery boundaries.

The real pinned NeoPixel harness additionally runs the generic vendor TX path across eight valid GPIO values, checks exact GRB bytes and 800 kHz RMT symbols, and exercises both Waveshare connectors with normal and injected driver failures. Its two legacy negative controls still fail as required. Run the same LTO/typed-adapter mode used in CI with:

```sh
C6_TEST_SIZE_OPT=1 bash test/native/run_c6_pinned_neo.sh \
  '.pio/libdeps/esp32c6_light_waveshare_zero_native_usb/Adafruit NeoPixel'
```

The optimized harness also passed with AddressSanitizer on the host. Its bounded process ends after all assertions without C++ static teardown, matching Arduino's non-returning loop and keeping native GPIO mocks from being destroyed ahead of static NeoPixel objects. These checks did not flash a controller or verify physical USB enumeration, electrical waveforms or board timing.
