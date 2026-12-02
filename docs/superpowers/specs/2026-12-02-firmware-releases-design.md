# Independent Firmware releases

Selected by the user together with the network reliability work. The Firmware
repository builds and publishes its own stable update; the Software repository
continues to publish the desktop application independently.

## Contract

- Branch, pull-request and manually dispatched builds are `development` builds.
- Only a pushed canonical `vMAJOR.MINOR.PATCH` tag can publish. It must resolve to
  the built commit in `origin/main` history. Existing releases are never replaced.
- The first split release must be newer than the last combined release, v1.0.41.
  Later stable releases must advance the latest published stable version.
- One installable R2 package contains exactly the five existing flash images,
  `manifest.json` and `SHA256SUMS`. Its public name remains
  `ESP32S3-N16R8-PROTOTYPE-R2-firmware.zip`.
- The build stamps both release and full source SHA into the application.
  Packaging validates the actual ZIP through a pinned Software updater, including
  both application-only and merged-image extraction. Target, GPIO map and image
  checks remain enforced. Debug symbols are a separate artifact.
- LC25 is compiled and checked with its distinct locked target. It is not
  silently substituted for the existing R2 update package.
- Publication uses a separate job with write permission, after all build/tests
  pass and after tag/history/version checks. Deleted tags and manual dispatches
  cannot publish. Publication does not flash a device.

## Validation

Real temporary Git repositories exercise lightweight/annotated tags, off-main
commits, source mismatches and release ordering. Internally consistent ESP32-S3
image fixtures exercise real updater extraction and reject a wrong hardware
target, stale build identity and mismatched full/application images. CI then runs
the same packaging path on both real PlatformIO outputs and retains the verified
ZIP and symbols.
