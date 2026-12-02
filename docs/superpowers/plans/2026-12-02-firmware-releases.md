# Firmware release implementation

- [x] Define independent release and compatibility contract.
- [x] Add failing Git-policy and real-updater package tests.
- [x] Implement release eligibility and atomic verified ZIP packaging.
- [x] Update CI build identity, packaging and gated publication.
- [x] Run unit/native/PlatformIO verification; review publication boundaries.
- [x] Document release operation and record actual verification results.

## Verification, 2026-12-02

[CI run 46869608021](https://github.com/Abstinence6/ESP32S3-8Fan-8ARGB-Firmware/actions/runs/46869608021)
passed web/Python interoperability, the full native suite, all 13 Python tests,
both R2 and locked LC25 PlatformIO builds, target verification and the actual
updater's FULL/application package round trips. Its source was the synthetic
merge of branch commit `7afab5c9d6af7a6f2946fe68f6371d4df039f2bc`.

Both environments also compiled locally at that branch commit. Local R2
packaging validated all seven ZIP entries and extracted both images using the
real Software updater. An independent review reran all nine release-specific
tests and found a GitHub CLI option conflict in the publication command. That
follow-up is fixed by piping paginated JSON to external `jq --slurp 'add'` under
`pipefail`; actual jq checks cover multiple pages, an empty release list and
malformed JSON. Publication policy is tested with real temporary Git repos,
including lightweight and annotated tags, ancestry, existing releases and
numeric version ordering.

No stable tag or release was created to exercise publication. The reviewed
development packages are not evidence of a physical Wi-Fi soak test, device
flashing, or LC25 electrical qualification.

No merge, release publication or device flashing is implied by a development
artifact. The user-selected work is implemented on the review branch.
