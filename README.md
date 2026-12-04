*DISCLAIMER* This app is vibecoded.

# GitHub App Store for Nintendo 3DS

This repository contains a native Nintendo 3DS homebrew app. GitHub Pages is
the app's catalog API; it is not the user interface.

## What it does

- Queries the catalog generated from repositories tagged `3ds`, `3ds-homebrew`,
  or `homebrew`.
- Lists matching repositories from the 200 highest-starred topic candidates
  when their latest GitHub release includes a `.cia` and/or `.3dsx` asset.
- Downloads selected release assets to the SD card.
- Installs CIA files through the 3DS AM title-install service after download.
- Copies 3DSX files directly into `/3ds/` for Homebrew Launcher.
- Uses the devkitPro libcurl port for GitHub Pages and release downloads,
  because the 3DS system HTTP service cannot connect to servers requiring
  modern TLS. Certificate-chain verification remains disabled for compatibility
  with the console; use trusted networks when downloading files.

The Browse screen uses a light theme and shows a five-column, two-row app grid
on the top screen, with cached GitHub profile avatars. Use the D-pad to move
the selection; the bottom screen shows the selected app's GitHub description
and creator. Press Y to
search app names, creators, repositories, and descriptions. Press A to open
that app's release/download page, select a CIA or 3DSX, and press A to download
and install it. CIA files are installed through the 3DS title installer;
3DSX files are copied to the `/3ds/` Homebrew Launcher folder. Tap the
bottom-screen tab labels or use L/R to switch between Browse, Download, and
Queue. Press B during an app download to cancel it and return to Browse.
Profile images are cached by creator under `/3ds/GH-App-Store/avatars/`;
existing app-keyed images are reused and migrated, and only missing or invalid
cached images are downloaded. Cache checks and missing-image downloads run in
the background; a centered progress panel stays visible until the initial icon
pass finishes. The current page's cached icons are loaded as needed as you
browse.

## Build the 3DS app

Install devkitPro with the 3DS development tools (`3ds-dev`) and port libraries
(`3ds-curl`), then run:

```sh
make
```

The build produces `gh-app-store.3dsx`. Copy it to `/3ds/GH-App-Store/` on the
SD card and launch it with Homebrew Launcher.

To also build an installable CIA, run:

```sh
make cia
```

This requires the devkitPro `makerom` and `bannertool` utilities. The CIA uses
the app's generated SMDH and can be installed from the 3DS.

## Catalog API and GitHub Pages

The workflow runs once daily at midnight UTC to avoid unnecessary GitHub API
requests. You can also start it on demand from the **Actions** tab by choosing
**Build GitHub Pages catalog** and clicking **Run workflow**. It searches the
GitHub repository API for the three topic tags, merges duplicate repositories,
and checks the latest release for only the top 200 by stars. It writes:

- `docs/catalog.json` — the sorted catalog consumed by the 3DS app.
- `docs/apps/<owner>-<repository>/app.json` — one record per qualifying app.

The generated `docs/` directory is deployed to GitHub Pages by the same
workflow. The Pages root also contains a searchable HTML catalog at
`https://lucgei231.github.io/3DS-GH-APPSTORE/`; downloads link directly to each
project's GitHub release assets. Enable GitHub Pages for the repository with
**GitHub Actions** as the build and deployment source. The app's default catalog URL is
`https://lucgei231.github.io/3DS-GH-APPSTORE/`; the app reads
`catalog.json` from that Pages root. To override it,
place a plain-text URL in
`/3ds/GH-App-Store/catalog-url.txt` on the SD card.

For each topic, the catalog workflow searches up to the 1,000 results exposed
by GitHub's repository Search API, merges duplicate repositories, then checks
the 200 highest-starred unique candidates overall. There is no minimum-star
threshold: fewer than 200 apps appear when fewer of those candidates have a
latest release containing a CIA or 3DSX. Release checks use at most 200 API
requests per run; the script checks that the authenticated API quota can cover
both searching and release checks before starting.

Catalog generation uses only the Python standard library. Run its tests with:

```sh
python -m unittest discover -s scripts -p "test_*.py"
```

The workflow authenticates GitHub API requests with its built-in workflow token,
checks the API quota before scanning, and prints search/release-scan progress as
it runs. For local catalog generation, set `GH_TOKEN` or `GITHUB_TOKEN` to a
GitHub token to avoid the much lower unauthenticated API rate limit.
