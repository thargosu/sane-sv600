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
need any third-party or vendor package.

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

## Geometric model (first fit, 2026-12-15)

The SV600 head sits on the scanner foot and rotates to sweep its scan line
across the bed, looking further from the foot as the scan progresses. Each
device row is one straight line on the bed seen from a different distance.
Paired scans of unmoved books show:

- Device rows are already evenly spaced on the bed. A rotating-angle (`tan`)
  row model fits worse than a linear one.
- Each row is a *uniform* horizontal scale and offset. Adding in-row
  (lens-like) terms does not reduce residuals.
- The per-row horizontal scale grows smoothly from about ×1.045 near the
  foot (row 300) to ×1.41 at row 3900.

`tools/sv600-geometry.py fit` measures dense texture matches against a
Windows reference and fits `X = A(v) + S(v)·u`, `Y = B(v) + small u terms`, with
A and S cubic in the row and B quadratic. On four comic albums covering
rows 278–3878 it reached 0.16 px (X) / 0.21 px (Y) RMS with 221 of 225
matches as inliers. Fitting only a linear per-row scale leaves 12 px of error.
`tools/sv600-geometry.py apply` then writes a corrected PPM in the
reference's frame. Shapes land at the same pixel positions as the Windows
output.

Limits: ScanSnap's crop shifts by tens of pixels between sessions, apparently
from its IR height measurement. A model therefore carries one session's offset,
and object height is not yet modelled. The bottom ~550 device rows were not
covered by texture and are extrapolated. The Windows output is a reference,
not physical ground truth; a ruler or the printed A3 target is still needed
for millimetre accuracy.

## Colour-channel misregistration (corrected 2026-12-16)

The three colour components are separate sensor lines. In the baseline PPM,
component 0 lies below component 1 and component 2 lies above it by the same
amount. The offset grows smoothly from about 0.5 px at row 300 to about
14 px at row 4050, plus a roughly constant 0.7 px horizontal offset. This
causes visible colour fringes on horizontal edges far from the foot. It can be
measured from a single Linux scan without a Windows reference.

`sv600-geometry.py channels` measures it with phase correlation on 128-px
patches and fits half the component 0 minus component 2 shift as a cubic in
the row plus small column terms. On 870 patches from the books4, book-01 and
A3 sessions, the two outer components move by equal and opposite amounts
(asymmetry under 0.07 px). The fit leaves 0.11 px RMS in x and 0.28 px in y,
so it is a device property and ships as the built-in default in `apply`. At
mid-width the vertical offset is 0.8 px near the foot and 14 px at row 4100.
book-01 measured alone agrees within the sessions' coverage.

## Ruler scale anchor (2026-12-15)

Four Linux-only scans of a 40 cm aluminium ruler (vertical along the centre;
horizontal near the foot, mid-bed, and at the far edge) were corrected with the
Windows-fitted model. The 1 mm tick phase was then tracked over 355–418 mm per
scan:

| Ruler | Scale error, Windows-fitted model |
| --- | --- |
| Horizontal, near foot (output row ~110) | +0.66 % |
| Horizontal, mid-bed (row ~1967) | +1.08 % |
| Horizontal, far edge (row ~3950, extrapolated rows) | +1.32 % |
| Vertical, centre | +1.2–1.4 % near foot, falling to ~0.5 % far |

Within each horizontal scan the scale is uniform: the residual after one
scale factor is the same ±0.2 mm pattern in all three positions, which is the
ruler's own. This confirms the "one uniform scale per row" model in physical
units. Only the absolute size inherited from the Windows reference is off.

The error grows with distance in X, so it is not just the ruler's raised face.
A raised face would shrink the error with distance. Anchoring the per-row X
scale (quadratic through the three points) and the Y position (cubic through
the vertical ruler's accumulated error) gives a second model. On the same four
rulers it measures +0.002 %, +0.012 %, +0.020 % and +0.002 %, with the vertical
accumulated error within about ±0.2 mm over 355 mm. This is an in-sample
consistency check, not an independent validation. The ruler's graduated face
also sits a few millimetres above the bed, so a flat reference is still needed
to remove that height offset.

This anchored model ships as `data/geometry-model-v1.json`, the default of
`scripts/sv600-scan.sh`.

## Colour and tone (first fit, 2026-12-16)

Pair `colour-01`: a comic cover and a white sheet, scanned unmoved with
`scan -F -k` and with ScanSnap Manager (colour, 300 dpi, no crop). The
geometry fit on this pair gave 0.15/0.27 px RMS with the unchanged method.
The Linux scan was mapped into the Windows frame (with channel
registration), both were box-filtered over 9 px, and smooth areas were
compared on an 8 px grid.

- ScanSnap lifts shadows strongly: raw 16 becomes about 63, raw 64 about
  140. Paper white (raw about 226) becomes 255.
- Best global model: linear = (raw/255)^1.4, a 3x3 matrix, then the sRGB
  curve. RMS 10.7 of 255, against 25.5 for no correction and 12.6 for a
  diagonal (white-balance-only) matrix. It is `DEFAULT_COLOUR` in
  `sv600-geometry.py`.
- A per-channel power law plus a cubic position term reaches 3.5 to 4 %
  RMS, so illumination varies a lot across the bed. The raw white sheet
  ranges from 186 near the edge to clipped 255 near the middle. With only
  a cover and one sheet, the position term extrapolates badly outside them,
  so it is not used yet.

Next: a white target covering the whole bed (several plain sheets) scanned
on Linux alone gives the illumination field directly. Refit the colour model
after flat-fielding.

## Sharpness (2026-12-16)

On `colour-01`, ScanSnap's output has 2.3 times steeper edges. The ratio of
the two amplitude spectra (512 px tiles over the cover) rises from 1.2 at
0.04 cycles/px to 3.5 at 0.20 cycles/px (a 5 px period) and falls back to
1.0 near Nyquist. A luminance band boost, Y + K (G(0.98) Y - G(1.57) Y)
with K = 6.93, follows that curve. ScanSnap also smooths noise, so the full
boost looks grainier than its output. `apply` and `sv600-scan.sh` use half
strength by default.
