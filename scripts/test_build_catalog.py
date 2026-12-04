import io
import os
import tempfile
import unittest
from datetime import date, timedelta
from pathlib import Path
from unittest.mock import patch
from urllib.parse import parse_qs, urlparse

import build_catalog


class FakeApi:
    def __init__(self):
        self.searched_topics = []
        self.repos = [
            {
                "full_name": "maker/popular",
                "name": "popular",
                "owner": {"login": "maker", "avatar_url": "https://example.test/avatar.png"},
                "description": "A 3DS app",
                "html_url": "https://github.com/maker/popular",
                "stargazers_count": 250,
                "topics": ["3ds-homebrew"],
            },
            {
                "full_name": "other/source-only",
                "name": "source-only",
                "owner": {"login": "other", "avatar_url": "https://example.test/other.png"},
                "description": None,
                "html_url": "https://github.com/other/source-only",
                "stargazers_count": 500,
                "topics": ["homebrew"],
            },
        ]

    def get(self, url):
        if "/users/lucgei231/repos?" in url:
            raise AssertionError("Repository collection must only search configured topics.")
        if "/search/repositories?" in url:
            query = parse_qs(urlparse(url).query)["q"][0]
            topic = query.split(":", 1)[1].split()[0]
            self.searched_topics.append(topic)
            if "page=1" in url:
                items = [repo for repo in self.repos if topic in repo["topics"]]
                return {"items": items, "total_count": len(items)}
            return {"items": [], "total_count": 0}
        if url.endswith("/repos/maker/popular/releases/latest"):
            return {
                "tag_name": "v1.0",
                "name": "Version 1",
                "published_at": "2026-01-01T00:00:00Z",
                "html_url": "https://github.com/maker/popular/releases/tag/v1.0",
                "assets": [
                    {"name": "popular.CIA", "size": 2048, "browser_download_url": "https://asset.test/popular.cia"},
                    {"name": "popular.3dsx", "size": 1024, "browser_download_url": "https://asset.test/popular.3dsx"},
                    {"name": "source.zip", "size": 4096, "browser_download_url": "https://asset.test/source.zip"},
                ],
            }
        raise build_catalog.NotFound(url)


class TopCandidatesSearchApi:
    def __init__(self):
        self.pages = []

    def get(self, url):
        if "/users/lucgei231/repos?" in url:
            raise AssertionError("Repository collection must only search configured topics.")
        params = parse_qs(urlparse(url).query)
        query = params["q"][0]
        topic = query.split(":", 1)[1].split()[0]
        page = int(params["page"][0])
        date_range = query.partition("created:")[2]
        self.pages.append((topic, page, date_range))
        if not date_range:
            return {
                "total_count": build_catalog.SEARCH_RESULT_LIMIT + 500,
                "items": [],
            }
        return {
            "total_count": 150,
            "items": [
                {
                    "full_name": f"{topic}/{date_range}-{(page - 1) * build_catalog.SEARCH_PAGE_SIZE + index}",
                    "stargazers_count": build_catalog.TOPICS.index(topic) * 1000 + (page - 1) * build_catalog.SEARCH_PAGE_SIZE + index,
                }
                for index in range(
                    min(
                        build_catalog.SEARCH_PAGE_SIZE,
                        150 - (page - 1) * build_catalog.SEARCH_PAGE_SIZE,
                    )
                )
            ],
        }


class OwnerReleaseApi:
    def get(self, url):
        if url.endswith("/repos/lucgei231/qualifying/releases/latest"):
            return {
                "tag_name": "v1",
                "assets": [
                    {
                        "name": "release.3dsx",
                        "size": 1,
                        "browser_download_url": "https://asset.test/release.3dsx",
                    }
                ],
            }
        if url.endswith("/repos/lucgei231/source-only/releases/latest"):
            return {
                "tag_name": "v1",
                "assets": [
                    {
                        "name": "source.zip",
                        "size": 1,
                        "browser_download_url": "https://asset.test/source.zip",
                    }
                ],
            }
        raise build_catalog.NotFound(url)


class CatalogTests(unittest.TestCase):
    def test_api_uses_configured_token(self):
        with patch.dict(os.environ, {"GITHUB_TOKEN": "test-token"}):
            api = build_catalog.GitHubApi()
        with patch(
            "urllib.request.urlopen", return_value=io.BytesIO(b'{"ok": true}')
        ) as urlopen:
            self.assertEqual(api.get("https://api.github.com/test"), {"ok": True})
        request = urlopen.call_args.args[0]
        self.assertEqual(request.get_header("Authorization"), "Bearer test-token")

    def test_api_prefers_workflow_gh_token(self):
        with patch.dict(
            os.environ, {"GH_TOKEN": "workflow-token", "GITHUB_TOKEN": "fallback-token"}
        ):
            api = build_catalog.GitHubApi()
        with patch(
            "urllib.request.urlopen", return_value=io.BytesIO(b'{"ok": true}')
        ) as urlopen:
            api.get("https://api.github.com/test")
        request = urlopen.call_args.args[0]
        self.assertEqual(request.get_header("Authorization"), "Bearer workflow-token")

    def test_selects_only_releases_with_supported_assets(self):
        api = FakeApi()
        catalog = build_catalog.build_catalog(api)
        self.assertEqual(len(catalog["apps"]), 1)
        app = catalog["apps"][0]
        self.assertEqual(app["slug"], "maker-popular")
        self.assertEqual([asset["format"] for asset in app["assets"]], ["cia", "3dsx"])
        self.assertEqual(app["stars"], 250)
        self.assertEqual(build_catalog.TOPICS, ("3ds", "3ds-homebrew"))
        self.assertEqual(api.searched_topics, list(build_catalog.TOPICS))

    def test_searches_all_date_partitions_and_ranks_candidates(self):
        api = TopCandidatesSearchApi()
        repos = build_catalog.repository_candidates(api)
        self.assertEqual(
            len(repos),
            len(build_catalog.TOPICS) * 300,
        )
        self.assertEqual(
            [repo["stargazers_count"] for repo in repos],
            sorted(
                (repo["stargazers_count"] for repo in repos),
                reverse=True,
            ),
        )
        today = date.today()
        midpoint = build_catalog.SEARCH_START_DATE + (
            today - build_catalog.SEARCH_START_DATE
        ) // 2
        date_ranges = (
            "",
            f"{build_catalog.SEARCH_START_DATE}..{midpoint}",
            f"{midpoint + timedelta(days=1)}..{today}",
        )
        expected_pages = []
        for topic in build_catalog.TOPICS:
            expected_pages.append((topic, 1, date_ranges[0]))
            for date_range in date_ranges[1:]:
                expected_pages.extend(
                    (topic, page, date_range) for page in (1, 2)
                )
        self.assertEqual(api.pages, expected_pages)

    def test_checks_every_candidate_but_limits_catalog_to_100_qualifying_apps(self):
        candidates = [
            {
                "full_name": f"maker/app-{index}",
                "stargazers_count": 1000 - index,
                "owner": {"login": "maker"},
            }
            for index in range(250)
        ]
        candidates.append(
            {
                "full_name": "lucgei231/low-star-app",
                "stargazers_count": 0,
                "owner": {"login": "lucgei231"},
            }
        )
        checked = []

        def qualifying_app(_api, repo):
            checked.append(repo["full_name"])
            return {
                "slug": repo["full_name"].replace("/", "-"),
                "stars": repo["stargazers_count"],
                "owner": repo["owner"]["login"],
            }

        with patch("build_catalog.app_from_release", side_effect=qualifying_app):
            catalog = build_catalog.build_catalog(object(), candidates)

        self.assertEqual(len(checked), 251)
        self.assertEqual(len(catalog["apps"]), build_catalog.MAX_REPOSITORIES)
        self.assertIn(
            "lucgei231-low-star-app",
            [app["slug"] for app in catalog["apps"]],
        )
        self.assertEqual(
            sorted(
                app["stars"]
                for app in catalog["apps"]
                if app["owner"] != build_catalog.PRIORITIZED_OWNER
            ),
            list(range(902, 1001)),
        )

    def test_candidate_repositories_are_included_only_with_supported_release_assets(self):
        candidates = [
            {
                "full_name": "lucgei231/qualifying",
                "name": "qualifying",
                "owner": {"login": "lucgei231", "avatar_url": ""},
                "stargazers_count": 0,
            },
            {
                "full_name": "lucgei231/source-only",
                "name": "source-only",
                "owner": {"login": "lucgei231", "avatar_url": ""},
                "stargazers_count": 0,
            },
        ]

        catalog = build_catalog.build_catalog(OwnerReleaseApi(), candidates)

        self.assertEqual([app["slug"] for app in catalog["apps"]], ["lucgei231-qualifying"])
        self.assertEqual(catalog["apps"][0]["assets"][0]["format"], "3dsx")

    def test_writes_catalog_and_per_app_json(self):
        catalog = build_catalog.build_catalog(FakeApi())
        with tempfile.TemporaryDirectory() as temp:
            docs = Path(temp) / "docs"
            with patch.object(build_catalog, "DOCS", docs), patch.object(
                build_catalog, "APPS_DIR", docs / "apps"
            ):
                build_catalog.write_catalog(catalog)
            self.assertTrue((docs / "catalog.json").is_file())
            catalog_path = docs / "catalog.json"
            app_path = docs / "apps" / "maker-popular" / "app.json"
            self.assertTrue(app_path.is_file())
            self.assertNotIn(b"\r", catalog_path.read_bytes())
            self.assertNotIn(b"\r", app_path.read_bytes())


if __name__ == "__main__":
    unittest.main()
