# Esquisse

<p align="center">
  <img src="docs/marketing/out/en/readme_banner.png" alt="Esquisse — Offline sketchbook for Android tablets and phones." width="100%">
</p>

Esquisse is a free, open-source drawing and sketching app for Android tablets and phones, designed for both fingers and styluses. It runs a custom C++17 / OpenGL ES 3.0 engine built to stay responsive even on modest 2 GB RAM hardware — with no ads, no trackers, no account and zero permissions.

- **Website:** [esquisse.pilmil.org](https://esquisse.pilmil.org/) · [English](https://esquisse.pilmil.org/en/)
- **Google Play:** [Install Esquisse](https://play.google.com/store/apps/details?id=fr.esquisse.app) · [Latest APK (`v1.3.1`)](https://github.com/Pilmil-Studio/esquisse/releases/latest)
- **Privacy:** [docs/confidentialite.html](https://esquisse.pilmil.org/confidentialite.html) · [English](https://esquisse.pilmil.org/en/privacy.html)
- **License:** [MPL-2.0](LICENSE) · Third-party licenses: [`licences/`](licences/README.md)

<p align="center">
  <img src="docs/marketing/out/en/tablet_01_drawing.png" alt="Esquisse on a tablet" width="32%">
  <img src="docs/marketing/out/en/tablet_02_brushes.png" alt="Brush picker" width="32%">
  <img src="docs/marketing/out/en/tablet_04_studio.png" alt="Studio mode with layers" width="32%">
</p>

## Highlights

- **Fast Notebook & full Studio:** start sketching immediately in a notebook with tinted papers and grids, or switch to Studio mode for layers, blending modes, clipping masks, folders, selections, transforms, liquefy, symmetry, 1–3 point perspective guides, text, gradients and frame-by-frame animation with onion skinning.
- **Natural brushes & stylus comfort:** 14 brushes (pencil, ink, brush, charcoal, watercolor pigment mixing, gouache, airbrush, smudge, eraser and more), custom brush editor, adaptive smoothing, finger pressure simulation, stylus pressure/tilt/eraser/button support and palm rejection.
- **Open formats & local backups:** import and export OpenRaster (`.ora`, compatible with Krita and GIMP) and PSD; export PNG, JPEG, full notebook PDF, MP4 timelapse, journal archives (`.esqj`) and encrypted `.pilmil` vaults.
- **14 languages:** English, French, Spanish, German, Italian, Dutch, Polish, Ukrainian, Brazilian Portuguese, Indonesian, Japanese, Korean, Simplified and Traditional Chinese.
- **Zero permissions:** no Internet, camera or storage permissions required.

## Build and test

Requirements: JDK 17+, Android SDK, NDK `28.2.13676358`, CMake `4.1.2`.

```sh
git submodule update --init --recursive
./gradlew :app:testDebugUnitTest detekt
cmake -S engine -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build && ctest --test-dir build -E Stress100k
```

Documentation: [architecture](docs/architecture.md), [design notes](docs/conception.md), [roadmap](ROADMAP.md).

## Guides

[Mode d’emploi](https://esquisse.pilmil.org/guides.html) · [User guides](https://esquisse.pilmil.org/en/guides.html)
