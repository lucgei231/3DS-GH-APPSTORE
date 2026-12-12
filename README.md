*DISCLAIMER* This app is vibecoded.

# GitHub App Store for Nintendo 3DS

This repository contains a native New Nintendo 3DS homebrew app. GitHub Pages is
the app's catalog API; it is not the user interface.

## What it does

- Queries the catalog generated only from repositories tagged `3ds` or
  `3ds-homebrew`.
- Lists up to 210 qualifying apps. Topic-matching repositories owned by
  `lucgei231` are prioritized regardless of stars, and
  `QuizFabric/QuizFabric-3DS` is always checked and prioritized.
- Downloads selected release assets to the SD card.
- Installs CIA files through the 3DS AM title-install service after download.
- Copies 3DSX files directly into `/3ds/` for Homebrew Launcher.
- Uses the devkitPro libcurl port for GitHub Pages and release downloads,
  because the 3DS system HTTP service cannot connect to servers requiring
  modern TLS. Certificate-chain verification remains disabled for compatibility
  with the console; use trusted networks when downloading files.

The app requires a New Nintendo 3DS. The UI runs on core 0, network transfers
run on core 1, and avatar cache/image work runs on core 2. The Browse screen
shows a five-column, two-row app grid
on the top screen, with cached GitHub profile avatars. Use the D-pad to move
the selection; the bottom screen shows the selected app's GitHub description
and creator. Press Y to
search app names, creators, repositories, and descriptions. Press A to open
that app's release/download page, select a CIA or 3DSX, and press A to download
and install it. After starting a download, the app returns to Browse; transfer
progress and cancellation remain available on the Queue tab. CIA files are
installed through the 3DS title installer;
3DSX files are copied to the `/3ds/` Homebrew Launcher folder. Tap the
bottom-screen tab labels or use L/R to switch between Browse, Releases, Queue,
and Settings. The Settings tab lets you choose light or dark mode; the choice
is saved to `/3ds/GH-App-Store/settings.cfg` and restored on the next launch.
Press B during an app download to cancel it and return to Browse.
Profile images are cached by creator under `/3ds/GH-App-Store/avatars/`;
existing app-keyed images are reused and migrated, and only missing or invalid
cached images are downloaded. The catalog is displayed immediately, and only
the selected page's images are checked or fetched in the background as you
browse. The catalog cache is saved independently of image downloads, so slow or
unavailable avatars do not delay the app list. Cached texture data is versioned
so incompatible layouts are rebuilt from saved PNGs without redownloading them.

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

The CIA uses a native CGFX 3D HOME Menu banner (`assets/banner.cgfx`), built
directly into the CIA's banner data. Its editable multi-material source model is
`models/gh-app-store-handheld.3mf`. Regenerate the 3MF with
`python scripts/generate_3d_model.py`, then convert it to CGFX with
`python scripts/generate_cgfx_banner.py --pycgfx <path-to-pycgfx-main.py>`.
The converter is available at <https://github.com/skyfloogle/pycgfx>.

## Catalog API and GitHub Pages

The workflow runs once daily at midnight UTC to avoid unnecessary GitHub API
requests. You can also start it on demand from the **Actions** tab by choosing
**Build GitHub Pages catalog** and clicking **Run workflow**. It searches the
GitHub repository API only for the `3ds` and `3ds-homebrew` topic tags, merges
duplicates, and checks matching candidates' latest releases. It also checks
`QuizFabric/QuizFabric-3DS` regardless of topic or star count. Repositories
owned by `lucgei231` are included only when they match one of those topics. It writes:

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

The workflow searches every repository matching either of the two topics, splitting large
searches by creation date to work around GitHub's 1,000-result-per-query limit.
It checks each unique candidate's latest release, then publishes up to 210
qualifying apps with a CIA or 3DSX asset. The pinned
`QuizFabric/QuizFabric-3DS` app is prioritized first; qualifying public
repositories owned by `lucgei231` are prioritized next regardless of stars
when they match a topic. Remaining slots go to the highest-starred qualifying
apps. The script checks that the authenticated API quota can cover all release
checks before starting them.

Catalog generation uses only the Python standard library. Run its tests with:

```sh
python -m unittest discover -s scripts -p "test_*.py"
```

The workflow authenticates GitHub API requests with its built-in workflow token,
checks the API quota before scanning, and prints search/release-scan progress as
it runs. For local catalog generation, set `GH_TOKEN` or `GITHUB_TOKEN` to a
GitHub token to avoid the much lower unauthenticated API rate limit.
