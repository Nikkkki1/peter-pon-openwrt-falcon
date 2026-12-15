# SPDX-License-Identifier: GPL-2.0-only
"""json_source.py — how the library's source files are read: as JSON, every key ending in "@" left out at any depth. Such a key
is a maintainer's note written beside a statement; no statement of the library is read from one, so the compiled library is the
same with or without them. lib_dist.py and gen_oem_classes.py read their inputs through load()."""
import json


def drop(o):
    """a parsed document without its keys ending in "@", at any depth"""
    if isinstance(o, dict):
        return {k: drop(v) for k, v in o.items() if not k.endswith("@")}
    return [drop(v) for v in o] if isinstance(o, list) else o


def load(path):
    """json.load of one source file, without its keys ending in "@\""""
    with open(path, encoding="utf-8") as f:
        return drop(json.load(f))
