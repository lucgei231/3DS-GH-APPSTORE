#!/usr/bin/env python3
"""Build the GitHub Pages catalog from tagged GitHub repositories."""

from __future__ import annotations

from concurrent.futures import ThreadPoolExecutor
from datetime import date, timedelta
import json
import os
import shutil
import time
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[1]
DOCS = ROOT / "docs"
APPS_DIR = DOCS / "apps"
API = "https://api.github.com"
TOPICS = ("3ds", "3ds-homebrew", "homebrew")
PRIORITIZED_OWNER = "lucgei231"
SEARCH_PAGE_SIZE = 100
SEARCH_RESULT_LIMIT = 1_000
SEARCH_START_DATE = date(2008, 1, 1)
MAX_REPOSITORIES = 100
RELEASE_CHECK_WORKERS = 8
RELEASE_CHECK_BATCH_SIZE = 40


class GitHubApi:
    def __init__(self) -> None:
        self.token = os.environ.get("GH_TOKEN") or os.environ.get("GITHUB_TOKEN")
        self._last_search_request = 0.0

    def get(self, url: str) -> Any:
        if "/search/" in url:
            elapsed = time.monotonic() - self._last_search_request
            if elapsed < 2.1:
                time.sleep(2.1 - elapsed)
            self._last_search_request = time.monotonic()
        headers = {
            "Accept": "application/vnd.github+json",
            "User-Agent": "3ds-gh-app-store-catalog",
            "X-GitHub-Api-Version": "2022-11-28",
        }
        if self.token:
            headers["Authorization"] = "Bearer " + self.token
        request = urllib.request.Request(url, headers=headers)
        try:
            with urllib.request.urlopen(request, timeout=30) as response:
                return json.load(response)
        except urllib.error.HTTPError as error:
            if error.code == 404:
                raise NotFound(url) from error
            if error.code == 403 and error.headers.get("X-RateLimit-Remaining") == "0":
                reset = error.headers.get("X-RateLimit-Reset", "unknown")
                raise RuntimeError(
                    f"GitHub API rate limit exceeded; reset timestamp: {reset}: {url}"
                ) from error
            raise RuntimeError(f"GitHub API request failed ({error.code}): {url}") from error
        except (urllib.error.URLError, TimeoutError, json.JSONDecodeError) as error:
            raise RuntimeError(f"GitHub API request failed: {url}: {error}") from error


class NotFound(Exception):
    pass


def repository_candidates(api: GitHubApi) -> list[dict[str, Any]]:
    repositories: dict[str, dict[str, Any]] = {}
    for topic in TOPICS:
        candidates = _search_topic_repositories(api, topic)
        for repo in candidates:
            repositories[repo["full_name"].lower()] = repo
    for repo in _owner_repositories(api, PRIORITIZED_OWNER):
        repositories.setdefault(repo["full_name"].lower(), repo)
    ranked = sorted(
        repositories.values(),
        key=lambda repo: (
            -int(repo.get("stargazers_count", 0)),
            repo["full_name"].lower(),
        ),
    )
    return ranked


def _owner_repositories(api: GitHubApi, owner: str) -> list[dict[str, Any]]:
    repositories = []
    page = 1
    while True:
        result = api.get(
            f"{API}/users/{owner}/repos?type=public&sort=updated"
            f"&per_page={SEARCH_PAGE_SIZE}&page={page}"
        )
        if not isinstance(result, list):
            raise RuntimeError(f"GitHub API returned an invalid repository list for {owner}.")
        repositories.extend(result)
        if len(result) < SEARCH_PAGE_SIZE:
            return repositories
        page += 1


def _search_topic_repositories(api: GitHubApi, topic: str) -> list[dict[str, Any]]:
    def search_page(page: int, date_range: tuple[date, date] | None = None) -> dict[str, Any]:
        query = f"topic:{topic}"
        if date_range:
            query += f" created:{date_range[0].isoformat()}..{date_range[1].isoformat()}"
        query = urllib.parse.urlencode(
            {
                "q": query,
                "sort": "stars",
                "order": "desc",
                "per_page": SEARCH_PAGE_SIZE,
                "page": page,
            }
        )
        return api.get(f"{API}/search/repositories?{query}")

    def search_range(date_range: tuple[date, date] | None = None) -> list[dict[str, Any]]:
        result = search_page(1, date_range)
        total_count = int(result.get("total_count", 0))
        if date_range is None:
            print(f"Searching topic '{topic}' ({total_count} repositories)...", flush=True)
        if total_count > SEARCH_RESULT_LIMIT:
            start, end = date_range or (SEARCH_START_DATE, date.today())
            if start >= end:
                raise RuntimeError(
                    f"GitHub Search API returned more than {SEARCH_RESULT_LIMIT} "
                    f"repositories for topic '{topic}' created on {start}."
                )
            midpoint = start + (end - start) // 2
            return search_range((start, midpoint)) + search_range(
                (midpoint + timedelta(days=1), end)
            )

        repositories = list(result.get("items", []))
        page_count = (total_count + SEARCH_PAGE_SIZE - 1) // SEARCH_PAGE_SIZE
        for page in range(2, page_count + 1):
            page_result = search_page(page, date_range)
            items = page_result.get("items", [])
            repositories.extend(items)
            if len(items) < SEARCH_PAGE_SIZE:
                break
        return repositories

    return search_range()


def app_from_release(api: GitHubApi, repo: dict[str, Any]) -> dict[str, Any] | None:
    full_name = repo["full_name"]
    try:
        release = api.get(f"{API}/repos/{full_name}/releases/latest")
    except NotFound:
        return None

    assets = []
    for asset in release.get("assets", []):
        filename = str(asset.get("name", ""))
        suffix = Path(filename).suffix.lower().lstrip(".")
        if suffix not in {"cia", "3dsx"}:
            continue
        assets.append(
            {
                "name": filename,
                "format": suffix,
                "size": int(asset.get("size", 0)),
                "download_url": asset.get("browser_download_url", ""),
            }
        )
    if not assets:
        return None

    owner = repo["owner"]
    slug = full_name.replace("/", "-").lower()
    return {
        "slug": slug,
        "name": repo.get("name") or full_name.split("/", 1)[1],
        "owner": owner.get("login", ""),
        "owner_avatar": owner.get("avatar_url", ""),
        "description": repo.get("description") or "",
        "html_url": repo.get("html_url", ""),
        "stars": int(repo.get("stargazers_count", 0)),
        "topics": sorted(str(value) for value in repo.get("topics", [])),
        "release": {
            "tag_name": release.get("tag_name", ""),
            "name": release.get("name") or release.get("tag_name", ""),
            "published_at": release.get("published_at"),
            "html_url": release.get("html_url", ""),
        },
        "assets": assets,
    }


def build_catalog(
    api: GitHubApi, candidates: list[dict[str, Any]] | None = None
) -> dict[str, Any]:
    apps = []
    if candidates is None:
        candidates = repository_candidates(api)
    print(
        f"Found {len(candidates)} unique repositories; checking latest releases.",
        flush=True,
    )
    with ThreadPoolExecutor(max_workers=RELEASE_CHECK_WORKERS) as executor:
        for start in range(0, len(candidates), RELEASE_CHECK_BATCH_SIZE):
            batch = candidates[start : start + RELEASE_CHECK_BATCH_SIZE]
            results = executor.map(lambda repo: app_from_release(api, repo), batch)
            for app in results:
                if app:
                    apps.append(app)
            checked = min(start + len(batch), len(candidates))
            print(
                f"Checked releases: {checked}/{len(candidates)} "
                f"({len(apps)} qualifying apps found).",
                flush=True,
            )
    apps.sort(
        key=lambda app: (
            app["owner"].casefold() != PRIORITIZED_OWNER,
            -app["stars"],
            app["slug"],
        )
    )
    apps = apps[:MAX_REPOSITORIES]
    return {
        "schema_version": 1,
        "generated_at": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "source": "GitHub repository topics, lucgei231 repositories, and latest releases",
        "apps": apps,
    }


def write_catalog(catalog: dict[str, Any]) -> None:
    DOCS.mkdir(parents=True, exist_ok=True)
    APPS_DIR.mkdir(parents=True, exist_ok=True)
    expected = set()
    for app in catalog["apps"]:
        slug = app["slug"]
        expected.add(slug)
        app_dir = APPS_DIR / slug
        app_dir.mkdir(parents=True, exist_ok=True)
        (app_dir / "app.json").write_text(
            json.dumps(app, ensure_ascii=False, indent=2) + "\n",
            encoding="utf-8",
            newline="\n",
        )
    for app_dir in APPS_DIR.iterdir():
        if app_dir.is_dir() and app_dir.name not in expected:
            shutil.rmtree(app_dir)
    (DOCS / "catalog.json").write_text(
        json.dumps(catalog, ensure_ascii=False, indent=2) + "\n",
        encoding="utf-8",
        newline="\n",
    )


def main() -> None:
    api = GitHubApi()
    if not api.token:
        raise RuntimeError(
            "Set GH_TOKEN or GITHUB_TOKEN before building the catalog; "
            "unauthenticated GitHub API limits are too low for a full scan."
        )
    limits = api.get(f"{API}/rate_limit").get("resources", {}).get("core", {})
    limit = int(limits.get("limit", 0))
    remaining = int(limits.get("remaining", 0))
    if limit <= 60:
        raise RuntimeError(
            "GitHub API token is not being accepted (core quota is unauthenticated)."
        )
    if remaining < 1:
        raise RuntimeError(
            "No GitHub API core requests remain for the release scan."
        )
    print(f"GitHub API core quota: {remaining}/{limit} requests remaining.", flush=True)
    candidates = repository_candidates(api)
    limits = api.get(f"{API}/rate_limit").get("resources", {}).get("core", {})
    remaining = int(limits.get("remaining", 0))
    if remaining < len(candidates):
        raise RuntimeError(
            f"Only {remaining} GitHub API core requests remain; "
            f"{len(candidates)} are required to check every candidate release."
        )
    catalog = build_catalog(api, candidates)
    write_catalog(catalog)
    print(f"Wrote {len(catalog['apps'])} apps to docs/catalog.json and docs/apps/.", flush=True)


if __name__ == "__main__":
    main()
