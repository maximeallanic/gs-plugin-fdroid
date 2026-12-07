# gs-plugin-fdroid

A GNOME Software plugin that lists, installs, updates and removes F-Droid apps, and runs them through
[Android Translation Layer](https://github.com/maximeallanic/android_translation_layer) (ATL).

**Status: beta.** Written and tested on one machine (Debian testing, GNOME 51). It needs ATL with the
`--install` / `--uninstall` support carried by the `atl-m3e` branch of the fork linked above; upstream ATL does not
have it yet. Without ATL the catalogue shows, but nothing installs. Not packaged by any distribution, not endorsed by
GNOME or F-Droid.

<p align="center">
  <img src="docs/media/search-and-details.gif" width="800" alt="Recording of GNOME Software 51: 'fossify' is typed in the search field, the F-Droid apps of that name are listed, and a click on Fossify Calendar opens its page, with its icon, the F-Droid source and the Install button, then its screenshots.">
  <br><sub>GNOME Software 51 in a throwaway nested GNOME Shell, with this plugin and the IzzyOnDroid index (real, public). Played 1.3 times faster. Search and the details page only: installing needs ATL and a desktop portal, which this capture session does not have. The list shows a generic icon for apps whose icon is not loaded yet.</sub>
</p>

## Why

F-Droid has thousands of free Android apps. With ATL they run on a Linux desktop, but installing one by hand means
finding an APK, checking it and running a command. This plugin puts them in GNOME Software next to your other apps:
search, install, update, uninstall, with the usual launcher icon afterwards.

## What it does

* Reads a repository index (F-Droid by default; IzzyOnDroid can be added from the Repositories dialog) and verifies
  it against the signed `entry.jar` before using it.
* Turns the index into an AppStream catalogue in a separate helper process (`gs-fdroid-convert`), so the index is
  never parsed inside GNOME Software itself. Only apps with a release that can run here are listed (no native code, or
  `x86_64`).
* Downloads the APK and checks size, hash and signer against the signed index before it is handed to ATL.
* Installs and removes through ATL (`android-translation-layer --install`), passes the app's categories to its launcher.
* Shows F-Droid anti-features, adopts an app that was installed outside GNOME Software, and refuses a package that two
  repositories sign with different keys.

## Install

Debian testing / Ubuntu with GNOME Software 51 or later: download the `.deb` from the
[latest release](https://github.com/maximeallanic/gs-plugin-fdroid/releases/latest), then

    sudo apt install ./gnome-software-fdroid_*_amd64.deb

and install ATL (see the fork's `FORK.md` for build steps). Restart GNOME Software (`gnome-software --quit`).
Other distributions: build from source (below). The package is built against one GNOME Software ABI
(plugin directory `plugins-23`); after a GNOME Software upgrade that changes it, rebuild the package.

If `android-translation-layer` is not in `PATH`, tell the plugin where it is in
`~/.config/gnome-software-fdroid/atl.conf`:

    [atl]
    binary=/path/to/android-translation-layer
    library-path=/path/to/lib      # optional, prepended to LD_LIBRARY_PATH

Repositories are configured in `~/.config/gnome-software-fdroid/repos.conf` or from the plugin's dialog.

## Build

Dependencies: meson, a C compiler, glib-2.0, json-glib, gnutls, libarchive, libsoup-3.0, libxmlb, appstream and
`gnome-software-dev` (51 or later).

    meson setup build
    meson compile -C build
    meson test -C build
    dpkg-buildpackage -us -uc -b     # builds the .deb

## Uninstall

    sudo apt remove gnome-software-fdroid

Apps installed through ATL stay; remove them in GNOME Software first. Your configuration in
`~/.config/gnome-software-fdroid/` is left alone.

## gs-fdroid-convert

    gs-fdroid-convert --repo-name NAME --repo-url URL --index index-v2.json \
        [--diff DIFF.json --out-index PATCHED.json] --out-xml catalogue.xml.gz

Turns an F-Droid index v2 into a gzip AppStream catalogue, one `desktop-application` per package with a complete
runnable version; the highest runnable `versionCode` wins. Download details ride in `<custom>` keys (`fdroid::apk-url`,
`fdroid::apk-sha256`, `fdroid::apk-size`, `fdroid::version-code`, `fdroid::signer`, `fdroid::permissions`,
`fdroid::anti-features`, `fdroid::repo`). The output is written to a temporary file and renamed.

## Limits

* Beta: one machine, one distribution. The plugin API of GNOME Software is private to it and changes with each major
  version.
* Android apps run through ATL, which does not run every app. Apps that need Google Play services may not work.
* Screenshots are not included yet.

## How it works

The plugin is a GNOME Software plugin (`libgs_plugin_fdroid.so`, in the `gnome-software` plugin directory). Index
conversion runs in `/usr/libexec/gnome-software-fdroid`. Installation and removal are subprocesses of ATL, so a crash
in an app or in ATL never takes GNOME Software down.

## Credits and licence

GPL-2.0-or-later, the licence of GNOME Software. Written by Maxime Allanic with an AI assistant (Claude, Anthropic);
reviewed and tested by the author. F-Droid is a trademark of its owners; this project is independent.
