# Esquisse

<p align="center">
  <img src="docs/marketing/out/en/readme_banner.png" alt="Esquisse — Your sketchbook, completely offline." width="100%">
</p>

Esquisse is a free, offline drawing and sketching app for Android phones and tablets. It works without ads, trackers, accounts or Internet access.

Developed by **Pilmil Studio** (France). The app interface and detailed project documentation are currently in French; this README provides an English overview.

## Project status

Esquisse is pre-1.0. Notebook and Studio modes are implemented in the app, using a C++17 / OpenGL ES 3.0 engine and a Compose interface. Wider real-device testing is still needed.

Features include brushes and stylus support, layers, selection and transformation, symmetry tools, local notebooks and paper layouts, and import/export for OpenRaster, PSD, PNG, JPEG, PDF and project backups.

## Build

Requirements: JDK 17 or newer, the Android SDK, NDK `28.2.13676358` and CMake `4.1.2`.

```sh
./gradlew :app:assembleDebug
./gradlew :app:testDebugUnitTest
```

## Project documentation

Detailed [roadmap](ROADMAP.md), [feature specification](specs/fonctionnalites.md), [UX specification](specs/ux-onboarding.md), [design and research](docs/conception.md) and [architecture](docs/architecture.md) documents are currently in French.

## License

[MPL-2.0](LICENSE). Third-party component licenses are listed in [`licences/`](licences/README.md).
