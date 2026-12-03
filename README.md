# GitHub App Store for Nintendo 3DS

This repository contains a native Nintendo 3DS homebrew app. GitHub Pages is
the app's catalog API; it is not the user interface.

## What it does

- Queries the catalog generated from repositories tagged `3ds`, `3ds-homebrew`,
  or `homebrew`.
- Lists up to 100 repositories, ordered by stars, when their latest GitHub
  release includes a `.cia` and/or `.3dsx` asset.
- Downloads selected release assets to the SD card.
- Installs CIA files through the 3DS AM title-install service after download.
- Copies 3DSX files directly into `/3ds/` for Homebrew Launcher.

The app's browse screen uses a five-column grid with GitHub profile avatars.
Tap the bottom-screen tab labels or use L/R to switch between Browse, Details,
and Downloads; use the D-pad to select apps and release formats. A downloads a CIA and installs it; a 3DSX is
downloaded and copied directly to the `/3ds/` Homebrew Launcher folder. Y
downloads and processes every supported asset in the selected release.

## Build the 3DS app

Install devkitPro with the 3DS development tools (`3ds-dev`), then run:

```sh
make
```

The build produces `gh-app-store.3dsx`. Copy it to `/3ds/GH-App-Store/` on the
SD card and launch it with Homebrew Launcher.

## Catalog API and GitHub Pages

The workflow runs on pushes, once daily, and on manual dispatch. It searches
the GitHub repository API for the three topic tags, checks each candidate's
latest release, and writes:

- `docs/catalog.json` — the sorted catalog consumed by the 3DS app.
- `docs/apps/<owner>-<repository>/app.json` — one record per qualifying app.

The generated `docs/` directory is deployed to GitHub Pages by the same
workflow. Enable GitHub Pages for the repository with **GitHub Actions** as
the build and deployment source. The app's default catalog URL is
`https://lucgei231.github.io/3DS-GH-APPSTORE/catalog.json`. To override it,
place a plain-text URL in
`/3ds/GH-App-Store/catalog-url.txt` on the SD card.

Catalog generation uses only the Python standard library. Run its tests with:

```sh
python -m unittest discover -s scripts -p "test_*.py"
```
