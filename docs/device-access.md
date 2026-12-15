# Giving a local user access to the SV600 scan engine

The scan engine (`04c5:128e`) is a vendor-specific USB interface, so a
userspace libusb backend needs permission to open `/dev/bus/usb/...` for that
function. This is independent of the UVC camera, which is managed by
`uvcvideo`/V4L2.

## Recommended host rule

On the *host running the backend* (not inside a container), create
`/etc/udev/rules.d/65-scansnap-sv600-dev.rules` with:

```udev
# Allow the active local desktop session to access only the SV600 scan engine.
SUBSYSTEM=="usb", ATTR{idVendor}=="04c5", ATTR{idProduct}=="128e", TAG+="uaccess"
```

Reload and replug the scan engine:

```sh
sudo udevadm control --reload-rules
sudo udevadm trigger --subsystem-match=usb --attr-match=idVendor=04c5 --attr-match=idProduct=128e
```

Then log out/in if the desktop session did not receive its ACL, or physically
replug the scanner. Confirm access without sending a scanner command:

```sh
getfacl /dev/bus/usb/001/NNN
./build/sv600-inspect
```

Replace `001/NNN` with the bus/device node reported by `lsusb`.

## Boundaries

- Do **not** use `chmod 666` or a broad rule for all Fujitsu USB devices.
- Do **not** install the third-party `scansnap-sv600` Debian package just to
  obtain this access: it also diverts the system-wide Fujitsu SANE backend
  (see [`vendor-audit.md`](vendor-audit.md)).
- A container must be given the USB device explicitly (for example by its
  runtime); host udev ACLs alone do not make `/dev/bus/usb` appear inside the
  container.
- The scanner interface must remain unbound from a kernel driver while this
  experimental userspace backend claims it. The camera remains bound to
  `uvcvideo` and is not affected by this rule.
