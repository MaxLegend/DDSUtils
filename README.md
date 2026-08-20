# DDS Builder / PNGtoDDS Converter

Two Win32 tools that share one conversion core. Both write **DXT5 (BC3) with a full mip
chain** - the format verified byte for byte against the textures already shipping in the
game (`resources/textures/buildings/512`).

No external dependencies: PNG/JPG/BMP/TIFF come in through Windows' built-in WIC, TGA
through our own reader, and the BC3 compressor and DDS writer are ours and multithreaded.
Each build is a single self-contained `.exe` (static CRT).

## Building

```bash
build.bat
```

Produces `DDSBuilder.exe` and `PNGtoDDSConverter.exe` in the project root. Requires the
MSVC build tools ("Desktop development with C++"); nothing else.

## DDS Builder

Assembles a full material set out of separate PBR maps:

| output | source | contents |
|---|---|---|
| `name_albedo.dds` | `-basecolor` | colour (sRGB) |
| `name_normal.dds` | `-normal` | normal |
| `name_surface.dds` | `-ao` + `-roughness` + `-metallic` | R = AO, G = roughness, B = metallic |
| `name_disp.dds` | `-displacement` | height (optional, per checkbox) |

**Automatic mode** takes a folder and groups files by the name in front of the suffix:
`brick-basecolor.png`, `brick-normal.png`, `brick-ao.png` ... become the set `brick`. The
separator may be `-`, `_`, `.` or a space, and synonyms are recognised (`albedo`,
`diffuse`, `metalness`, `height`, `nrm` and so on). "Scan only" reports what was found
without writing anything.

**Manual mode** takes an explicit path per map, for files that do not follow the naming
convention. The set name is guessed from the first map picked.

A missing map simply means that output is not created; missing surface channels are filled
with constants (AO 255, roughness 255, metallic 0) and the log says so.

## PNGtoDDS Converter

A plain image-to-DDS converter. Queue single files, a whole folder, or drag and drop
either onto the window, then pick an output size - **Original**, 512, 256 or 128 - and
press Convert.

**Create pack** writes all three reduced versions in one pass, into subfolders named
`512`, `256` and `128`.

Sizes cap the **longest side** and keep the aspect ratio, so a non-square texture stays
non-square: a 512x256 source becomes 256x128 in `256` and 128x64 in `128`. A source that
is already smaller than the target is left alone rather than upscaled.

"Detect map type from file name" is on by default: a file ending in `-normal` or
`-roughness` gets the mip treatment that map type needs instead of being filtered as
colour. Turn it off to treat every input as plain colour.

## What matters in the processing

These choices are not cosmetic - each one fixes a specific in-game defect:

- **Albedo mips** are averaged in linear light, not in sRGB. Otherwise the texture
  brightens with distance.
- **Roughness / metallic / surface / displacement mips** are averaged in linear 8-bit
  space with **no** gamma correction. This is linear PBR data; gamma-space averaging
  drags the mean upward and the material grows shinier at a distance.
- **Normals** are renormalised after every reduction, so vector length stays 1.0 at every
  level. Without it a normal map looks right up close and fades out in the distance.
- **Compression error** is measured with perceptual channel weights for albedo and equal
  weights for packed data (`surface`, `disp`), where each channel is an independent signal
  and a luminance model does not apply.

## Layout

```
src/core/       image loading, resampling, mip chains, BC3, DDS, map-name parsing, sizing
src/ui/         shared Win32 helpers: DPI, fonts, controls, dialogs, log pane, settings
src/ddsbuilder/ DDS Builder
src/pngtodds/   PNGtoDDS Converter
tools/          console test harnesses
```

## Tests

```bash
build_selftest.bat
```

Builds two console programs into `build\selftest\`:

- `selftest.exe [reference.dds]` - BC3 round-trip quality (PSNR), the opaque-alpha block
  matching the game's own bytes, no mean drift down the mip chain, unit-length normals,
  and a DDS header identical to the reference texture.
- `pipetest.exe <work-dir>` - generates sources (PNG + TGA), runs both pipelines and
  decodes the results back: AO/roughness/metallic really land in R/G/B, missing maps fall
  back to constants, and the pack sizes come out proportional (512x256 -> 256x128 -> 128x64).

Window settings live in `%APPDATA%\DDS Builder\settings.ini` and
`%APPDATA%\PNGtoDDS Converter\settings.ini`.
