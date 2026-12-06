#!/usr/bin/env python3
"""Builds the signed fixture repositories used by test-refresh.

    PATH=$JDK/bin:$PATH python3 -I make-repo-fixture.py

Needs keytool and jarsigner (a JDK). Writes, next to this script:

  repo-fixture.keystore    throw-away signing key (committed, test only)
  repo-fixture.fingerprint SHA-256 of its certificate, upper-case hex
  repo-v1/                 entry.jar + index-v2.json (= index-small.json)
  repo-v2/                 entry.jar (newer timestamp, one diff named in it),
                           index-v2.json (index-small.json + the diff) and
                           diff/<old timestamp>.json (= index-small.diff.json)
"""
import hashlib
import json
import os
import shutil
import subprocess
import tempfile
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
KEYSTORE = os.path.join(HERE, "repo-fixture.keystore")
PASS = "fixture"
ALIAS = "fixture"


def merge_patch(target, patch):
    """RFC 7386."""
    if not isinstance(patch, dict):
        return patch
    if not isinstance(target, dict):
        target = {}
    for k, v in patch.items():
        if v is None:
            target.pop(k, None)
        else:
            target[k] = merge_patch(target.get(k), v)
    return target


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def ensure_key():
    if os.path.exists(KEYSTORE):
        return
    subprocess.run(["keytool", "-genkeypair", "-keystore", KEYSTORE, "-storepass", PASS,
                    "-keypass", PASS, "-alias", ALIAS, "-keyalg", "RSA", "-keysize", "2048",
                    "-validity", "36500", "-dname", "CN=gs-plugin-fdroid test fixture"],
                   check=True)


def fingerprint():
    out = subprocess.run(["keytool", "-exportcert", "-keystore", KEYSTORE, "-storepass", PASS,
                          "-alias", ALIAS], check=True, capture_output=True).stdout
    return hashlib.sha256(out).hexdigest().upper()


def make_jar(path, entry):
    with tempfile.TemporaryDirectory() as tmp:
        unsigned = os.path.join(tmp, "entry.jar")
        with zipfile.ZipFile(unsigned, "w", zipfile.ZIP_DEFLATED) as z:
            z.writestr("entry.json", json.dumps(entry))
        subprocess.run(["jarsigner", "-keystore", KEYSTORE, "-storepass", PASS,
                        "-digestalg", "SHA-256", "-sigalg", "SHA256withRSA",
                        "-sigfile", "FIXTURE", unsigned, ALIAS], check=True,
                       capture_output=True)
        shutil.copy(unsigned, path)


def ref(path, data):
    return {"name": path, "sha256": sha256(data), "size": len(data)}


def main():
    ensure_key()
    with open(os.path.join(HERE, "repo-fixture.fingerprint"), "w") as f:
        f.write(fingerprint() + "\n")

    base = open(os.path.join(HERE, "index-small.json"), "rb").read()
    diff = open(os.path.join(HERE, "index-small.diff.json"), "rb").read()
    old_ts = json.loads(base)["repo"]["timestamp"]
    new_ts = json.loads(diff)["repo"]["timestamp"]
    patched = json.dumps(merge_patch(json.loads(base), json.loads(diff)), indent=1).encode()

    for name in ("repo-v1", "repo-v2"):
        shutil.rmtree(os.path.join(HERE, name), ignore_errors=True)
        os.makedirs(os.path.join(HERE, name, "diff"))

    open(os.path.join(HERE, "repo-v1", "index-v2.json"), "wb").write(base)
    make_jar(os.path.join(HERE, "repo-v1", "entry.jar"),
             {"timestamp": old_ts, "version": 30000, "maxAge": 14,
              "index": dict(ref("/index-v2.json", base), numPackages=5), "diffs": {}})

    open(os.path.join(HERE, "repo-v2", "index-v2.json"), "wb").write(patched)
    open(os.path.join(HERE, "repo-v2", "diff", "%d.json" % old_ts), "wb").write(diff)
    make_jar(os.path.join(HERE, "repo-v2", "entry.jar"),
             {"timestamp": new_ts, "version": 30000, "maxAge": 14,
              "index": dict(ref("/index-v2.json", patched), numPackages=4),
              "diffs": {str(old_ts): dict(ref("/diff/%d.json" % old_ts, diff), numPackages=2)}})
    os.rmdir(os.path.join(HERE, "repo-v1", "diff"))


if __name__ == "__main__":
    main()
