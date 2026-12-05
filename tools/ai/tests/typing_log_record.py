# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""The typing log record format, written again in Python for tests.

src/rewriter/typing_log_crypto.h is the definition. This second version uses
the standard library's hmac and the system's CommonCrypto (through ctypes),
so that the tests check the format against another implementation, not
against itself. macOS only; no extra packages.
"""

from __future__ import annotations

import base64
import ctypes
import hashlib
import hmac
import re

ENC_LABEL = b"Oshiruko typing log 1 encryption"
MAC_LABEL = b"Oshiruko typing log 1 authentication"
KEY_ID_LABEL = b"Oshiruko typing log key id"
TAG_CONTEXT = b"Oshiruko typing log record"

RECORD_RE = re.compile(
    r'^\{"enc":([0-9]+),"key":"([0-9a-f]{16})","seq":([1-9][0-9]{0,19}),'
    r'"data":"([A-Za-z0-9+/]+={0,2})"\}$'
)

_KCC_ENCRYPT = 0
_KCC_DECRYPT = 1
_KCC_AES = 0
_KCC_PKCS7 = 1


# Any digits as "seq": also records the writer never makes (damaged).
RECORD_FORM_RE = re.compile(
    r'^\{"enc":[0-9]+,"key":"[0-9a-f]{16}","seq":[0-9]+,'
    r'"data":"[A-Za-z0-9+/]+={0,2}"\}$'
)


def _common_crypto() -> ctypes.CDLL:
    lib = ctypes.CDLL("/usr/lib/system/libcommonCrypto.dylib")
    lib.CCCrypt.restype = ctypes.c_int32
    lib.CCCrypt.argtypes = [
        ctypes.c_uint32, ctypes.c_uint32, ctypes.c_uint32,
        ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p,
        ctypes.c_char_p, ctypes.c_size_t,
        ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t),
    ]
    return lib


def _aes_cbc(op: int, key: bytes, iv: bytes, data: bytes) -> bytes:
    lib = _common_crypto()
    out = ctypes.create_string_buffer(len(data) + 16)
    moved = ctypes.c_size_t(0)
    rc = lib.CCCrypt(op, _KCC_AES, _KCC_PKCS7, key, len(key), iv, data,
                     len(data), out, len(out), ctypes.byref(moved))
    if rc != 0:
        raise ValueError(f"CCCrypt failed: {rc}")
    return out.raw[: moved.value]


def _hmac(key: bytes, data: bytes) -> bytes:
    return hmac.new(key, data, hashlib.sha256).digest()


def key_id(key: bytes) -> str:
    return _hmac(key, KEY_ID_LABEL)[:8].hex()


def _tag_input(version: int, kid: str, seq: int, body: bytes) -> bytes:
    return (TAG_CONTEXT + b"\0" + str(version).encode() + b"\0" +
            kid.encode() + b"\0" + str(seq).encode() + b"\0" + body)


def encrypt_line(key: bytes, plain: str, iv: bytes, seq: int = 1) -> str:
    kid = key_id(key)
    body = iv + _aes_cbc(_KCC_ENCRYPT, _hmac(key, ENC_LABEL), iv,
                         plain.encode("utf-8"))
    tag = _hmac(_hmac(key, MAC_LABEL), _tag_input(1, kid, seq, body))
    data = base64.b64encode(body + tag).decode("ascii")
    return f'{{"enc":1,"key":"{kid}","seq":{seq},"data":"{data}"}}'


def decrypt_line(key: bytes, line: str) -> str:
    return decrypt_record(key, line)[1]


def decrypt_record(key: bytes, line: str) -> tuple[int, str]:
    """(seq, plain text) of a record of `key`; ValueError otherwise."""
    m = RECORD_RE.match(line)
    if not m or int(m.group(1)) != 1 or m.group(2) != key_id(key):
        raise ValueError("not a record of this key")
    seq = int(m.group(3))
    data = base64.b64decode(m.group(4), validate=True)
    body, tag = data[:-32], data[-32:]
    expected = _hmac(_hmac(key, MAC_LABEL),
                     _tag_input(1, m.group(2), seq, body))
    if not hmac.compare_digest(expected, tag):
        raise ValueError("damaged record")
    return seq, _aes_cbc(_KCC_DECRYPT, _hmac(key, ENC_LABEL), body[:16],
                         body[16:]).decode("utf-8")
