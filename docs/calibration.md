# Open optical-calibration experiment

The baseline PPM is deliberately uncorrected. This experiment collects the
measurements needed for an open geometric fit without relying on reconstructed
tables from vendor binaries.

1. Print [calibration-grid-a3.svg](calibration-grid-a3.svg) on A3 landscape at
   **100% scale**. Disable any printer scaling, borderless enlargement, or
   automatic rotation.
2. Lay it face-up, landscape, centred under the SV600. Use a matte, dark,
   non-reflective background around the sheet.
3. Acquire one scan with `sv600-acquire`, then export its baseline PPM with the
   explicit eight-row tail omission.
4. Keep the raw file locally. Share only the PPM if its printed target contains
   no sensitive annotations; the scanner's raw stream and any USB capture may
   expose unrelated material.

The target provides 20 cross fiducials, a centre cross, an outer border, and a
100 mm reference. The next tool will detect those known points and report only
their measured positions and residuals. It will not send scanner commands or
need the vendored reference package.

## Paired Windows reference scans

A flat, feature-rich sheet can also bootstrap correction before an A3 printer
is available. Keep the sheet unmoved; acquire a Linux raw/PPM scan and one
Windows scan with the same fixed paper profile. Extract the PDF's embedded
image without rasterising the page, then run:

```sh
pdfimages -j windows.pdf captures/windows-reference
tools/sv600-pair-register.py \
  --linux captures/linux.ppm \
  --windows captures/windows-reference-000.jpg \
  --report captures/pair-registration.json
```

This report is an initial global registration, not a correction. The Windows
output has already been cropped, remapped, and JPEG-compressed, so it can
teach this project how to approximate that output but cannot establish
physical accuracy beyond it.
