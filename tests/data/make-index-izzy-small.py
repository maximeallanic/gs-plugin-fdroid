#!/usr/bin/env python3
"""Regenerates index-izzy-small.json and index-izzy-shared-fdroid.json from the real indexes.

    python3 -I tests/data/make-index-izzy-small.py IZZY/index-v2.json FDROID/index-v2.json tests/data

IZZY is https://apt.izzysoft.de/fdroid/repo/index-v2.json (~15 MB), FDROID is
https://f-droid.org/repo/index-v2.json (~70 MB); neither is committed. Packages are
picked by rule, not by name, so the fixture can be regenerated from newer indexes:

  izzy-only  smallest package of IzzyOnDroid that F-Droid does not carry, runnable here
             (latest version has no native code or ships x86_64)
  shared     smallest package carried by both whose signing certificates are disjoint
             (the ~150 packages that the two repositories sign with different keys), runnable
             in both

index-izzy-small.json holds both packages as IzzyOnDroid publishes them;
index-izzy-shared-fdroid.json holds the shared one as F-Droid publishes it.
"""
import copy
import json
import sys


def latest(entry):
    return max(entry["versions"].values(), key=lambda v: v["manifest"]["versionCode"])


def runnable(entry):
    abis = latest(entry)["manifest"].get("nativecode") or []
    return not abis or "x86_64" in abis


def signers(entry):
    found = set()
    for v in entry["versions"].values():
        found.update(v["manifest"].get("signer", {}).get("sha256", []))
    return found


def smallest(packages, pred):
    return min((len(json.dumps(e)), k) for k, e in packages.items() if pred(k, e))[1]


def main(izzy_path, fdroid_path, out_dir):
    with open(izzy_path, encoding="utf-8") as f:
        izzy = json.load(f)
    with open(fdroid_path, encoding="utf-8") as f:
        fdroid = json.load(f)
    ip, fp = izzy["packages"], fdroid["packages"]
    only = smallest(ip, lambda k, e: k not in fp and runnable(e) and "icon" in e["metadata"])
    shared = smallest(ip, lambda k, e: k in fp and runnable(e) and runnable(fp[k])
                      and not (signers(e) & signers(fp[k])))
    small = {"repo": {"name": izzy["repo"]["name"], "timestamp": izzy["repo"]["timestamp"]},
             "packages": {k: copy.deepcopy(ip[k]) for k in (only, shared)}}
    other = {"repo": {"name": fdroid["repo"]["name"], "timestamp": fdroid["repo"]["timestamp"]},
             "packages": {shared: copy.deepcopy(fp[shared])}}
    for name, doc in (("index-izzy-small.json", small), ("index-izzy-shared-fdroid.json", other)):
        with open(f"{out_dir}/{name}", "w", encoding="utf-8") as f:
            json.dump(doc, f, ensure_ascii=False, indent=1, sort_keys=True)
    print("izzy-only:", only, "shared:", shared)


if __name__ == "__main__":
    main(*sys.argv[1:4])
