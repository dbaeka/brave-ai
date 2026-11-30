# Copyright (c) 2026 The Brave Authors. All rights reserved.
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this file,
# You can obtain one at https://mozilla.org/MPL/2.0/.
"""Mint a short-term Amazon Bedrock API key from the AWS session.

The key is the `token` output property, a secret: it is what Claude Code reads
as `AWS_BEARER_TOKEN_BEDROCK` with `CLAUDE_CODE_USE_BEDROCK=1`.
"""

from __future__ import annotations

from dataclasses import dataclass

import post_process
from PB.recipes.brave.bedrock.mint_token import InputProperties
from recipe_api import RecipeScriptApi
from recipe_modules import aws, step
from recipe_modules.aws.api import MAX_BEDROCK_TOKEN_SECONDS
from recipe_test_api import RecipeTestApi


@dataclass
class DEPS(RecipeScriptApi):
    aws: aws.API
    step: step.API


PROPERTIES = InputProperties


def RunSteps(api: DEPS, properties: InputProperties) -> None:
    token = api.aws.bedrock_token(
        profile=properties.profile,
        region=properties.region,
        expires=properties.expires_seconds or MAX_BEDROCK_TOKEN_SECONDS,
    )
    api.step.active_result.presentation.properties['token'] = token


@dataclass
class TEST_DEPS(RecipeTestApi):
    aws: aws.TEST_API


def GenTests(api: TEST_DEPS):
    yield api.test(
        'basic',
        api.post_process(post_process.StatusSuccess),
    )
    yield api.test(
        'options',
        api.properties(
            profile='brave', region='us-east-1', expires_seconds=3600
        ),
        api.post_process(
            post_process.StepCommandContains,
            'mint bedrock token',
            [
                '--expires',
                '3600',
                '--profile',
                'brave',
                '--region',
                'us-east-1',
            ],
        ),
        api.post_process(post_process.StatusSuccess),
    )
