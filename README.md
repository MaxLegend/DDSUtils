# Asset tools

Three Win32 tools sharing one core. Two write textures as **DXT5 (BC3) with a full mip
chain**, the third writes **binary FBX 7.4** models - both formats verified against the
assets already shipping in the game.

No external dependencies: PNG/JPG/BMP/TIFF come in through Windows' built-in WIC, TGA
through our own reader, and the BC3 compressor, DDS writer, OBJ reader and FBX writer are
all ours. Each build is a single self-contained `.exe` (static CRT).

## Building

```bash
build.bat
```

Produces `DDSBuilder.exe`, `PNGtoDDSConverter.exe` and `OBJtoFBXConverter.exe` in the
project root. Requires the MSVC build tools ("Desktop development with C++"); nothing else.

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

## OBJtoFBX Converter

Turns Wavefront OBJ models into the binary FBX 7.4 files the engine loads through ufbx.
Queue models the same way as in the texture converter - files, a folder, or drag and drop -
and press Convert.

What ends up in the file:

- one mesh holding the OBJ's vertices, with normals and UVs written as `ByPolygonVertex` /
  `IndexToDirect` layers, which is exactly how the OBJ already indexes them;
- one FBX material per `usemtl`, **keeping the name verbatim** - material names are the key
  the building JSON config maps textures onto, so they must survive the trip;
- `Kd`, `Ka`, `Ks`, `Ns`, `d` carried into the Phong material, and `map_Kd` / `map_Ks` /
  `map_Bump` emitted as Texture + Video objects when "Include texture references" is on.

Axes go straight through - the OBJ is already Y-up, and so is FBX, so nothing is rotated.
Units follow the reference models: geometry stays in metres, the file declares centimetres,
and the mesh node carries the 100x that reconciles them.

"Triangulate faces" is off by default, since FBX stores n-gons happily and the engine
triangulates on load. Turning it on runs a proper ear-clipping triangulation on each face's
best-fit plane - a plain fan would fold in on itself, because SketchUp exports concave
outlines with up to forty-odd corners and cuts holes with zero-width bridges.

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
src/objtofbx/   OBJtoFBX Converter: OBJ/MTL reader, FBX record writer, scene export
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

For the model converter:

```bash
build_objtest.bat
```

`objtest.exe <source.obj> <reference.fbx> <work-dir>` converts an OBJ and then loads both
our output and the reference model through **the engine's own ufbx**, with the same load
options `FBXModelLoader.cpp` uses, and compares what the engine would actually see: mesh
count, triangle count, material names, bounding box in metres, UV range and total surface
area. Run against the models the reference FBX files were made from:

| source | reference |
|---|---|
| `residental1/res1w.obj` | `resources/models/buildings/aeroflot.fbx` |
| `residental1/aeroflot.obj` | `residental1/aeroflot.fbx` |
| `residental1/res1 skp WIP1 LOD.obj` | `residental1/aeroflot_lod1.fbx` |

All three match the reference bounding box to within a micrometre and the surface area to
within 0.03%; the small triangle-count difference is Blender's exporter collapsing
degenerate slivers inside the big SketchUp n-gons. The area check is also what proves the
ear clipper is right - triangulating the same model produces the identical surface, which a
naive fan does not.

Window settings live in `%APPDATA%\DDS Builder\settings.ini` and
`%APPDATA%\PNGtoDDS Converter\settings.ini`.
