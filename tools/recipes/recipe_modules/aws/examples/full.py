# Copyright (c) 2026 The Brave Authors. All rights reserved.
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this file,
# You can obtain one at https://mozilla.org/MPL/2.0/.
"""Example recipe exercising the `aws` module.

Its expectations record the full command `bedrock_token` runs.
"""

from __future__ import annotations

from dataclasses import dataclass

import post_process
from recipe_api import RecipeScriptApi
from recipe_modules import aws, env
from recipe_test_api import RecipeTestApi


@dataclass
class DEPS(RecipeScriptApi):
    aws: aws.API
    env: env.API


@dataclass
class TEST_DEPS(RecipeTestApi):
    aws: aws.TEST_API
    env: env.TEST_API


def RunSteps(api: DEPS):
    if api.env.get('MODE') == 'minimal':
        api.aws.bedrock_token()
        return
    api.aws.bedrock_token(profile='brave', region='us-east-1', expires=3600)


def GenTests(api: TEST_DEPS):
    # Every option.
    yield api.test(
        'full',
        api.post_process(post_process.StatusSuccess),
    )
    # Without any, the CLI's own profile and region and the longest lifetime.
    yield api.test(
        'minimal',
        api.env.set('MODE', 'minimal'),
        api.post_process(post_process.StatusSuccess),
    )
