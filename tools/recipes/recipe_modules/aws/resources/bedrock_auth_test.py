#!/usr/bin/env vpython3
# Copyright (c) 2026 The Brave Authors. All rights reserved.
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this file,
# You can obtain one at https://mozilla.org/MPL/2.0/.
"""Tests for bedrock_auth.py."""

from __future__ import annotations

import base64
import datetime
import unittest
import urllib.parse

import bedrock_auth

_NOW = datetime.datetime(2026, 11, 26, 10, 30, 5, tzinfo=datetime.timezone.utc)


def _decode(token: str) -> tuple[str, dict[str, str]]:
    """The host and query a token presigns."""
    assert token.startswith('bedrock-api-key-')
    url = base64.b64decode(token.removeprefix('bedrock-api-key-')).decode()
    host, _, query = url.partition('/?')
    return host, dict(urllib.parse.parse_qsl(query))


class GenerateTokenTest(unittest.TestCase):
    def _token(self, **credentials: str) -> str:
        return bedrock_auth.generate_token(
            {'AccessKeyId': 'AKIDEXAMPLE', 'SecretAccessKey': 'secret'}
            | credentials,
            'us-west-2',
            3600,
            _NOW,
        )

    def test_presigns_a_call_with_bearer_token(self):
        host, query = _decode(self._token(SessionToken='a+b/c'))
        self.assertEqual(host, 'bedrock.amazonaws.com')
        self.assertEqual(query['Action'], 'CallWithBearerToken')
        self.assertEqual(query['X-Amz-Date'], '20261126T103005Z')
        self.assertEqual(query['X-Amz-Expires'], '3600')
        self.assertEqual(
            query['X-Amz-Credential'],
            'AKIDEXAMPLE/20261126/us-west-2/bedrock/aws4_request',
        )
        self.assertEqual(query['X-Amz-Security-Token'], 'a+b/c')
        self.assertEqual(len(query['X-Amz-Signature']), 64)

    def test_leaves_out_the_session_token_of_a_static_key(self):
        _, query = _decode(self._token())
        self.assertNotIn('X-Amz-Security-Token', query)

    def test_is_deterministic_and_depends_on_the_secret(self):
        self.assertEqual(self._token(), self._token())
        self.assertNotEqual(self._token(), self._token(SecretAccessKey='other'))


if __name__ == '__main__':
    unittest.main()
