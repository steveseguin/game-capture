"""Offline gates for the Linux download workflow's handling of GitHub responses."""
import importlib.util
import io
import json
from email.message import Message
from pathlib import Path
import tempfile
import unittest
from unittest.mock import Mock
from urllib.error import HTTPError


spec = importlib.util.spec_from_file_location('update', Path(__file__).with_name('linux-update-network.py'))
update = importlib.util.module_from_spec(spec)
spec.loader.exec_module(update)


class UpdateNetworkGate(unittest.TestCase):
    def probe(self, status, headers=None, body=b''):
        direct = Mock()
        fields = Message()
        for key, value in (headers or {}).items():
            fields[key] = value
        direct.open.side_effect = HTTPError(update.API, status, 'response', fields, io.BytesIO(body))
        return update.confirm_rate_limit(direct)

    def test_rate_limits(self):
        self.assertEqual(self.probe(429)['httpStatus'], 429)
        self.assertEqual(self.probe(403, {'Retry-After': '65'})['retryAfter'], '65')
        quota = self.probe(403, {'x-ratelimit-remaining': '0', 'x-ratelimit-reset': '123'})
        self.assertEqual(quota['reset'], '123')
        self.assertEqual(self.probe(403, body=b'{"message":"API rate limit exceeded"}')['httpStatus'], 403)

    def test_other_errors_still_fail(self):
        for code in (401, 403, 404, 500, 503):
            with self.subTest(code=code), self.assertRaises(HTTPError):
                self.probe(code, {'X-RateLimit-Remaining': '27'}, b'Forbidden')
        direct = Mock()
        direct.open.side_effect = TimeoutError()
        with self.assertRaises(TimeoutError):
            update.confirm_rate_limit(direct)

    def test_reachable_api_does_not_excuse_an_unavailable_updater(self):
        direct = Mock()
        direct.open.return_value = io.BytesIO(b'{}')
        with self.assertRaisesRegex(AssertionError, 'reachable'):
            update.confirm_rate_limit(direct)

    def test_snapshot_needs_no_extra_request_and_must_be_stable(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            snapshot = root/'release.json'
            direct = Mock()
            public = {'draft': False, 'prerelease': False, 'tag_name': 'v0.2.69'}
            snapshot.write_text(json.dumps(public))
            self.assertEqual(update.public_release(direct, {}, snapshot, root), public)
            direct.open.assert_not_called()
            for bad in ({'draft': True}, {'prerelease': True}, {'tag_name': 'v0.2.69-beta'}):
                snapshot.write_text(json.dumps({**public, **bad}))
                with self.assertRaises(AssertionError):
                    update.public_release(direct, {}, snapshot, root)

    def test_empty_release_and_malformed_cache_are_distinct(self):
        with tempfile.TemporaryDirectory() as directory:
            cache = Path(directory)/'update-check.ini'
            fields = '[General]\nLastAttempt=123\nLastSuccess=0\nLastAttemptSucceeded=false\nRelease='
            cache.write_text(fields+'@ByteArray()\n')
            self.assertIsNone(update.read_cache(cache)['release'])
            cache.write_text(fields+'@ByteArray(broken)\n')
            with self.assertRaises(ValueError):
                update.read_cache(cache)


if __name__ == '__main__':
    unittest.main()
