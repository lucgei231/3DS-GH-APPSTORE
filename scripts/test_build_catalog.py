import io
import os
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import build_catalog


class FakeApi:
    def __init__(self):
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
        if "/search/repositories?" in url:
            if "page=1" in url:
                topic = "3ds-homebrew" if "3ds-homebrew" in url else "homebrew"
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
        catalog = build_catalog.build_catalog(FakeApi())
        self.assertEqual(len(catalog["apps"]), 1)
        app = catalog["apps"][0]
        self.assertEqual(app["slug"], "maker-popular")
        self.assertEqual([asset["format"] for asset in app["assets"]], ["cia", "3dsx"])
        self.assertEqual(app["stars"], 250)

    def test_writes_catalog_and_per_app_json(self):
        catalog = build_catalog.build_catalog(FakeApi())
        with tempfile.TemporaryDirectory() as temp:
            docs = Path(temp) / "docs"
            with patch.object(build_catalog, "DOCS", docs), patch.object(
                build_catalog, "APPS_DIR", docs / "apps"
            ):
                build_catalog.write_catalog(catalog)
            self.assertTrue((docs / "catalog.json").is_file())
            self.assertTrue((docs / "apps" / "maker-popular" / "app.json").is_file())


if __name__ == "__main__":
    unittest.main()
