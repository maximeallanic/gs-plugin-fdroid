#!/usr/bin/env python3
"""Regenerate the derived jar fixtures from the real entry-fdroid.jar.

Run from this directory: python3 -I make-fixtures.py

  entry-tampered.jar       entry.json changed, nothing else touched
  entry-bad-manifest.jar   entry.json changed and its digest updated in
                           MANIFEST.MF; .SF and signature block untouched
  entry-bad-signature.jar  as above, and the manifest digest updated in the
                           .SF; original signature block kept
  entry-bomb.jar           the genuine jar plus 100 unrelated 3 MiB members
"""
import base64
import hashlib
import re
import zipfile

SRC = "entry-fdroid.jar"


def b64sha256(data):
    return base64.b64encode(hashlib.sha256(data).digest())


def read_members():
    with zipfile.ZipFile(SRC) as z:
        return [(i, z.read(i.filename)) for i in z.infolist()]


def write_jar(path, members):
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for info, data in members:
            z.writestr(info, data)


def tamper_json(data):
    assert b'"maxAge": 14' in data
    return data.replace(b'"maxAge": 14', b'"maxAge": 15')


def replace_digest(text, old_digest, new_digest):
    assert old_digest in text
    return text.replace(old_digest, new_digest, 1)


def with_member(members, name, fn):
    return [(i, fn(d) if i.filename == name else d) for i, d in members]


def main():
    members = read_members()
    by_name = {i.filename: d for i, d in members}
    old_json = by_name["entry.json"]
    new_json = tamper_json(old_json)

    # Only entry.json changed.
    write_jar("entry-tampered.jar", with_member(members, "entry.json", tamper_json))

    # (a) entry.json + manifest digest of entry.json.
    bad_manifest = with_member(members, "entry.json", tamper_json)
    new_manifest = replace_digest(by_name["META-INF/MANIFEST.MF"],
                                  b64sha256(old_json), b64sha256(new_json))
    bad_manifest = with_member(bad_manifest, "META-INF/MANIFEST.MF", lambda _: new_manifest)
    write_jar("entry-bad-manifest.jar", bad_manifest)

    # (b) additionally the manifest digest inside the .SF.
    sf_name = next(n for n in by_name if n.endswith(".SF"))
    new_sf = replace_digest(by_name[sf_name],
                            b64sha256(by_name["META-INF/MANIFEST.MF"]),
                            b64sha256(new_manifest))
    write_jar("entry-bad-signature.jar", with_member(bad_manifest, sf_name, lambda _: new_sf))

    # Many large unrelated members: must be skipped, never kept in memory.
    bomb = list(members)
    for n in range(100):
        info = zipfile.ZipInfo("junk/%03d.bin" % n, date_time=(2026, 11, 14, 8, 9, 0))
        info.compress_type = zipfile.ZIP_DEFLATED
        bomb.append((info, bytes(3 * 1024 * 1024)))
    write_jar("entry-bomb.jar", bomb)


if __name__ == "__main__":
    main()
