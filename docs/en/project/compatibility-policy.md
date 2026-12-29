# Compatibility policy

## Before the stable release

- Cross-commit API and ABI compatibility is not guaranteed.
- Correctness, clean boundaries, and maintainability take priority.
- API changes update repository callers and both documentation languages in the
  same change.
- Unreleased interfaces do not accumulate permanent compatibility burden.

## x86-64 development baseline

Version 1.0 in [ABI discovery](../api/process.md) identifies an interface family.
SceneOS is still in development. [abi-v1.json](../../../compat/x86_64/abi-v1.json)
pins 332 constants, size, alignment, field offsets and widths for 20 structures,
61 library exports and additional public declarations. Append new calls, keep
assigned numbers and test additions. Document migrations and legacy results
for breaking changes.

The [fixture inventory](../../../compat/x86_64/fixtures.json) gives source commits
and SHA-256 hashes. Three static programs were rebuilt once from `7bf2113` sources,
headers, startup, libc and linker script. The dynamic calculator and units v1
package preserve Release artifacts from `09c9bad`. CI feeds those fixed bytes to
`--shell` and checks pipelines, redirection, error exits, arithmetic, installation
and unit conversion. Historical applications, configuration and window behavior
are only partially covered.

## From 1.0 onward

- The system-call ABI primarily grows instead of changing.
- Public structures do not expose kernel-internal layouts.
- Public libraries have independent ABI major versions; incompatible majors
  can coexist.
- Deprecation includes diagnostics, migration guidance, and a reasonable shim
  period.
- Configuration, data formats, command behavior, errors, and window protocols
  are compatibility surfaces too.
- CI retains historical application binaries and representative data.
- Severe security issues may break compatibility, with documented impact and
  migration.

## Windows and Linux compatibility personalities

Native SceneOS semantics remain Unix-like. Drive letters, backslashes,
case-insensitive lookup, and foreign system calls belong to independent
user-space compatibility personalities. Before 1.0, SceneOS does not promise
Windows or Linux binary compatibility; its own long-term compatibility comes
first.

