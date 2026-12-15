# Audit: vendored `scansnap-sv600` reference

The pinned `vendor/scansnap-sv600` submodule is useful as reverse-engineering
evidence. It is not a dependency and must not be installed from this workspace.
This is a static source review of commit `42326fc4`; it is not a malware
attestation or legal opinion.

## Observed system impact

Its Debian build/installation path is materially broader than this project's
userspace tools:

- `packaging/preinst` uses `dpkg-divert` to rename the system Fujitsu SANE
  backend at `/usr/lib/x86_64-linux-gnu/sane/libsane-fujitsu.so.1`.
- `packaging/postinst` replaces that library path with a symlink to its patched
  backend and reloads/triggers udev rules for both SV600 USB functions.
- Its build script downloads a particular SANE source revision, requires Wine,
  and packages several proprietary Windows DLLs supplied separately through
  `SV600_VENDOR_DIR`.
- Its removal script attempts to undo the diversion and symlink, but any such
  system-wide replacement still deserves an isolated VM and a package review.

The scripts examined do not show an unrelated network upload, credential
collection, firmware update, or destructive scanner command. That absence is
not a proof of safety; it only explains why the submodule is retained as
read-only protocol research rather than executed.

## Reuse boundary

The repository has no `LICENSE` or `COPYING` file. Its exact optical-map and
colour-table data are described as derived from Fujitsu Windows binaries. This
project therefore does **not** copy those tables, link to their Wine pipeline,
or redistribute the referenced DLLs.

The open baseline implemented here instead consists of independently observed
USB commands, a native raw RGB capture path, and an explicit PPM exporter. Any
future geometric correction will be fitted from calibration scans made with
this toolchain and documented with reproducible measurements.
