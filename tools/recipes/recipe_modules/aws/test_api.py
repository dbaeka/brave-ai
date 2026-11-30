# Copyright (c) 2026 The Brave Authors. All rights reserved.
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this file,
# You can obtain one at https://mozilla.org/MPL/2.0/.
"""Test API for `aws`: simulate the session's Bedrock token."""

from __future__ import annotations

from recipe_test_api import RecipeTestApi, TestData

TOKEN = 'bedrock-api-key-test'


class AwsTestApi(RecipeTestApi):
    def bedrock_token(self, token: str = TOKEN) -> TestData:
        """The output of the `mint bedrock token` step."""
        return self.m.raw_io.stream_output_text(token)
