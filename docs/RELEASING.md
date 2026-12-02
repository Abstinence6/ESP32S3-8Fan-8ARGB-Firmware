# Firmware releases

Firmware and Software have separate release histories. The desktop updater
fetches Firmware from `Abstinence6/ESP32S3-8Fan-8ARGB-Firmware`; it fetches the
Windows executable from `Abstinence6/ESP32S3-8Fan-8ARGB-Software`.

## Development builds

Every branch push, pull request and manual workflow run builds the current R2
prototype and locked LC25 environments after native, Python and web checks.
`VERSION?` reports `RELEASE=development` and the exact built source commit. Pull
requests normally build GitHub's synthetic merge commit.

The Actions artifact `ESP32S3-N16R8-PROTOTYPE-R2` contains the updater-compatible
`ESP32S3-N16R8-PROTOTYPE-R2-firmware.zip`. Its seven entries are:

- `bootloader.bin`, `partitions.bin`, `boot_app0.bin`;
- `firmware.bin` (application-only, matching R2 OTA target);
- `ESP32S3-N16R8-PROTOTYPE-R2-DC-VALIDATED-FULL.bin`;
- `manifest.json` and `SHA256SUMS`.

The manifest binds all five binary files to their SHA-256, lengths, source commit
and exact R2 GPIO/flash layout. Packaging extracts both update forms through an
immutable compatible version of the actual desktop updater and compares the
bytes with the build outputs. It also checks the embedded release/source identity.
Only this explicit allowlist enters the ZIP; old work-directory files are ignored.

Debug symbols are available in `firmware-symbols-<GitHub SHA>` separately. LC25 is
built and its distinct `N16R8-LC25-LOCKED` target is verified; it is not the R2
release package and is not automatically offered as a replacement for R2.

## Publishing a stable version

After the reviewed changes are in `main`, choose a new canonical
`vMAJOR.MINOR.PATCH` tag. The first independent release must be newer than the
last combined version **v1.0.41**; for example, `v1.0.42` if it remains unused.
Subsequent versions must be newer than every published stable Firmware version.

Create the tag at the intended `main` commit and push that tag to this repository.
Both lightweight and annotated tags are supported. The workflow stamps the tag
and peeled source commit before compiling and uses those exact values for the
manifest and package verification. Manual dispatch remains a development build,
even if the selected ref happens to be a tag.

Publication runs only after successful verification, in a separate job with
`contents: write`. It checks the real tag, fetched `main` ancestry, the downloaded
artifact identity and all existing release metadata. It rejects:

- a tag not reachable from `origin/main`, a moved tag or a different built commit;
- a noncanonical version, a version at/below v1.0.41, or a downgrade;
- an existing release, including a draft with the same tag;
- unavailable or malformed release metadata.

Stable publication is serialized across tags. Existing assets are never
replaced. The new release attaches the verified ZIP; publication does not merge
code or flash connected devices.

## Migration and installation

An old Windows executable has the combined repository URL embedded in it. Install
a split-aware Software build once; thereafter its Firmware and Windows update
checks use their respective repositories. The repositories can release different
version numbers. A repository without a stable release returns an explicit
component-specific message instead of silently falling back to the old project.

An application-only update retains settings when the target and partition/active
slot checks pass. Writing the merged full image at `0x0` also resets NVS. Follow
the [R2 instructions](N16R8_PROTOTYPE.md) for the actual wiring and installation.

## Local verification

Check out the Software revision pinned in `.github/workflows/build.yml`, then
set `PYTHONPATH` to that checkout when running the Python tests and packaging.
Run `python -m unittest discover -s test/python -v`, `bash test/native/run.sh`,
`node test/web/test_layout.mjs`, and both CI PlatformIO environments. The release
tests use real temporary Git repositories and internally consistent ESP32-S3
fixtures; CI additionally validates the real compiled images.

These checks establish build and package compatibility. Radio recovery under a
particular access point, physical fan/LED wiring and LC25 qualification still
require the corresponding device tests.
