# Copyright (c) 2026 The Brave Authors. All rights reserved.
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this file,
# You can obtain one at https://mozilla.org/MPL/2.0/.
"""The `aws` module API."""

from __future__ import annotations

from typing import TYPE_CHECKING

from recipe_api import RecipeApi

if TYPE_CHECKING:
    from recipe_modules import aws

# What a Bedrock API key lasts at most, in seconds.
MAX_BEDROCK_TOKEN_SECONDS = 12 * 60 * 60


class AwsApi(RecipeApi):
    """AWS, through the AWS CLI's session: `aws sso login` first when it has
    expired."""

    m: aws.DEPS

    def bedrock_token(
        self,
        *,
        profile: str = '',
        region: str = '',
        expires: int = MAX_BEDROCK_TOKEN_SECONDS,
    ) -> str:
        """A short-term Amazon Bedrock API key for the AWS session.

        It is valid for the shorter of *expires* and the session's remaining
        lifetime, and only in the region it was generated for. It is a secret:
        the step's command carries none of it, but the caller decides where
        the value goes.

        Args:
            profile: The AWS profile, else the usual `AWS_PROFILE`.
            region: The region the key is valid in, else the profile's, else
                `us-west-2`.
            expires: The requested lifetime in seconds, at most
                `MAX_BEDROCK_TOKEN_SECONDS`.
        """
        cmd = [
            self.m.depot_tools.vpython3(),
            self.resource('bedrock_auth.py'),
            '--expires',
            str(expires),
        ]
        if profile:
            cmd += ['--profile', profile]
        if region:
            cmd += ['--region', region]
        return self.m.step(
            'mint bedrock token',
            cmd,
            stdout=self.m.raw_io.output_text(),
            step_test_data=self.test_api.bedrock_token,
        ).stdout.strip()
