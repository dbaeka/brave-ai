#!/usr/bin/env vpython3
# Copyright (c) 2026 The Brave Authors. All rights reserved.
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this file,
# You can obtain one at https://mozilla.org/MPL/2.0/.
"""Prints a short-term Amazon Bedrock API key for the current AWS session.

The key is a SigV4-presigned `bedrock:CallWithBearerToken` request, encoded the
same way as the `aws-bedrock-token-generator` libraries, so it needs only the
AWS CLI (for the session's credentials) and the standard library. It is valid
for the shorter of `--expires` and the session's remaining lifetime, and only
in the region it was generated for.

Usage, in fish:

    set -x AWS_BEARER_TOKEN_BEDROCK (vpython3 bedrock_auth.py)
    set -x CLAUDE_CODE_USE_BEDROCK 1
    set -x AWS_REGION us-west-2

The `aws` recipe module runs it as a step. The AWS session comes from the usual `AWS_PROFILE`, or `--profile`; run
`aws sso login` first when it has expired.
"""

from __future__ import annotations

import argparse
import base64
import datetime
import hashlib
import hmac
import json
import subprocess
import sys
import urllib.parse

_DEFAULT_REGION = 'us-west-2'
_MAX_EXPIRES_SECONDS = 12 * 60 * 60
_SERVICE = 'bedrock'
_HOST = 'bedrock.amazonaws.com'
_TOKEN_PREFIX = 'bedrock-api-key-'


def _sign(key: bytes, message: str) -> bytes:
    return hmac.new(key, message.encode(), hashlib.sha256).digest()


def _export_credentials(profile: str | None) -> dict[str, str]:
    """Returns the session's credentials, as `aws configure export-credentials`
    reports them."""
    command = ['aws', 'configure', 'export-credentials', '--format', 'process']
    if profile:
        command += ['--profile', profile]
    try:
        output = subprocess.run(
            command, check=True, capture_output=True, text=True
        ).stdout
    except FileNotFoundError:
        sys.exit('The AWS CLI (`aws`) is not installed.')
    except subprocess.CalledProcessError as error:
        sys.exit(
            f'`aws configure export-credentials` failed '
            f'(try `aws sso login`):\n{error.stderr.strip()}'
        )
    return json.loads(output)


def _region(profile: str | None) -> str:
    command = ['aws', 'configure', 'get', 'region']
    if profile:
        command += ['--profile', profile]
    result = subprocess.run(
        command, check=False, capture_output=True, text=True
    )
    return result.stdout.strip() or _DEFAULT_REGION


def generate_token(
    credentials: dict[str, str],
    region: str,
    expires: int,
    now: datetime.datetime,
) -> str:
    """Returns a short-term Bedrock API key for `credentials`.

    `credentials` has the `AccessKeyId`, `SecretAccessKey` and, for temporary
    sessions, `SessionToken` keys.
    """
    amz_date = now.strftime('%Y%m%dT%H%M%SZ')
    date = amz_date[:8]
    scope = f'{date}/{region}/{_SERVICE}/aws4_request'

    query = {
        'Action': 'CallWithBearerToken',
        'X-Amz-Algorithm': 'AWS4-HMAC-SHA256',
        'X-Amz-Credential': f'{credentials["AccessKeyId"]}/{scope}',
        'X-Amz-Date': amz_date,
        'X-Amz-Expires': str(expires),
        'X-Amz-SignedHeaders': 'host',
    }
    if credentials.get('SessionToken'):
        query['X-Amz-Security-Token'] = credentials['SessionToken']

    def encode(items) -> str:
        return '&'.join(
            f'{urllib.parse.quote(name, safe="-_.~")}='
            f'{urllib.parse.quote(value, safe="-_.~")}'
            for name, value in items
        )

    canonical_query = encode(sorted(query.items()))
    canonical_request = '\n'.join(
        [
            'POST',
            '/',
            canonical_query,
            f'host:{_HOST}\n',
            'host',
            hashlib.sha256(b'').hexdigest(),
        ]
    )
    string_to_sign = '\n'.join(
        [
            'AWS4-HMAC-SHA256',
            amz_date,
            scope,
            hashlib.sha256(canonical_request.encode()).hexdigest(),
        ]
    )

    key = _sign(('AWS4' + credentials['SecretAccessKey']).encode(), date)
    for part in (region, _SERVICE, 'aws4_request'):
        key = _sign(key, part)
    signature = hmac.new(
        key, string_to_sign.encode(), hashlib.sha256
    ).hexdigest()

    url = f'{_HOST}/?{encode(query.items())}&X-Amz-Signature={signature}&Version=1'
    return _TOKEN_PREFIX + base64.b64encode(url.encode()).decode()


def main() -> None:
    parser = argparse.ArgumentParser(
        description=__doc__.split('\n\n', maxsplit=1)[0]
    )
    parser.add_argument(
        '--profile', help='AWS profile (default: the usual AWS_PROFILE).'
    )
    parser.add_argument(
        '--region',
        help='Region the key is valid in (default: the '
        f'profile\'s, else {_DEFAULT_REGION}).',
    )
    parser.add_argument(
        '--expires',
        type=int,
        default=_MAX_EXPIRES_SECONDS,
        help='Requested lifetime in seconds (max 12 hours).',
    )
    args = parser.parse_args()
    if not 0 < args.expires <= _MAX_EXPIRES_SECONDS:
        parser.error(f'--expires must be 1..{_MAX_EXPIRES_SECONDS}')

    credentials = _export_credentials(args.profile)
    now = datetime.datetime.now(datetime.timezone.utc)
    print(
        generate_token(
            credentials, args.region or _region(args.profile), args.expires, now
        )
    )


if __name__ == '__main__':
    main()
