#!/usr/bin/env python3
"""Regenerates index-small.json and index-small.diff.json from the real F-Droid index.

    python3 -I tests/data/make-index-small.py build/index/index-v2.json tests/data

The full index (https://f-droid.org/repo/index-v2.json, ~70 MB) is downloaded into
the build directory and never committed. Packages are picked by rule, not by name,
so the fixture can be regenerated from a newer index:

  x86_64    smallest package whose latest version ships x86_64 and that has an icon,
            screenshots, donation link, web site, author and anti-features
  arm-only  smallest package whose every version has native code but no x86_64
  no-native smallest package whose latest version has no native code
  partial   smallest package with an icon, several name locales and fewer
            description locales than name locales
  nsfw      smallest other native-free package; the real index carries no NSFW
            package today, so the NSFW anti-feature is added to its latest version
            (the only synthetic edit, so the rating path is covered)

The diff (RFC 7386 merge patch) bumps the x86_64 package to a new versionCode,
deletes the arm-only package and moves repo.timestamp.
"""
import copy
import json
import sys


def latest(entry):
    return max(entry["versions"].values(), key=lambda v: v["manifest"]["versionCode"])


def abis(version):
    return version["manifest"].get("nativecode") or []


def size(entry):
    return len(json.dumps(entry))


def smallest(packages, pred, exclude):
    found = [(size(e), k) for k, e in packages.items() if k not in exclude and pred(e)]
    return min(found)[1]


def main(index_path, out_dir):
    with open(index_path, encoding="utf-8") as f:
        index = json.load(f)
    packages = index["packages"]
    chosen = {}

    def pick(role, pred):
        chosen[role] = smallest(packages, pred, set(chosen.values()))

    pick("x86_64", lambda e: "x86_64" in abis(latest(e)) and all(
        k in e["metadata"] for k in ("icon", "screenshots", "donate", "webSite", "authorName"))
        and "antiFeatures" in latest(e) and "usesPermission" in latest(e)["manifest"])
    pick("arm", lambda e: all(abis(v) and "x86_64" not in abis(v) for v in e["versions"].values()))
    pick("none", lambda e: not abis(latest(e)))
    pick("partial", lambda e: "icon" in e["metadata"] and "description" in e["metadata"]
         and len(e["metadata"]["name"]) >= 3
         and len(e["metadata"]["description"]) < len(e["metadata"]["name"]))
    pick("nsfw", lambda e: not abis(latest(e)))

    small = {"repo": {"name": index["repo"]["name"], "timestamp": index["repo"]["timestamp"]},
             "packages": {k: copy.deepcopy(packages[k]) for k in chosen.values()}}
    nsfw = latest(small["packages"][chosen["nsfw"]])
    nsfw.setdefault("antiFeatures", {})["NSFW"] = {}

    x86 = latest(small["packages"][chosen["x86_64"]])
    bumped = copy.deepcopy(x86)
    bumped["manifest"]["versionCode"] += 1
    bumped["manifest"]["versionName"] += "-bumped"
    bumped["file"]["name"] = bumped["file"]["name"].replace(".apk", "-bumped.apk")
    bumped["file"]["sha256"] = "ab" * 32
    diff = {"repo": {"timestamp": index["repo"]["timestamp"] + 1},
            "packages": {chosen["x86_64"]: {"versions": {"ab" * 32: bumped}},
                         chosen["arm"]: None}}

    with open(f"{out_dir}/index-small.json", "w", encoding="utf-8") as f:
        json.dump(small, f, ensure_ascii=False, indent=1, sort_keys=True)
        f.write("\n")
    with open(f"{out_dir}/index-small.diff.json", "w", encoding="utf-8") as f:
        json.dump(diff, f, ensure_ascii=False, indent=1, sort_keys=True)
        f.write("\n")
    print(json.dumps(chosen, indent=1))


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
