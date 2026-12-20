#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""USB writer fit arithmetic for CRE3 files (d11.md, engines-dev.md 'File size').

The USB writer stages at most 15,360 bytes for the whole file: H + 3n <= 15,360, n = 384 shim words + engine words.
A measured over-cap file takes the card-reader route; nothing here truncates anything.
"""
import sys

STAGING = 15360
SHIM = 384


def max_body_words(h):
    return (STAGING - h) // 3


def max_engine_words(h):
    return max_body_words(h) - SHIM


def fit(h, engine_words):
    size = h + 3 * (SHIM + engine_words)
    return {'H': h, 'engine_words': engine_words, 'file_bytes': size, 'staging_bytes': STAGING,
            'usb_fits': size <= STAGING, 'over_by': max(0, size - STAGING), 'max_engine_words_at_h': max_engine_words(h),
            'max_body_words_at_h': max_body_words(h)}


if __name__ == '__main__':
    h, words = int(sys.argv[1]), int(sys.argv[2])
    print(fit(h, words))
