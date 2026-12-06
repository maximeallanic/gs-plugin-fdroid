#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

/*
 * The Android Translation Layer command line this plugin drives, configured by
 * ~/.config/gnome-software-fdroid/atl.conf:
 *   [atl]
 *   binary=/path/to/android-translation-layer
 *   library-path=/path/to/lib          (optional, prepended to LD_LIBRARY_PATH of the child)
 * A missing file means the defaults (android-translation-layer found in PATH, no library path);
 * an unreadable one is FDROID_ERROR_INVALID_CONFIG.
 */
typedef struct {
  char *binary;
  char *library_path;
} FdroidAtl;

char *fdroid_atl_default_conf_path (void);
FdroidAtl *fdroid_atl_load (const char *conf_path, GError **error);
void fdroid_atl_free (FdroidAtl *atl);
G_DEFINE_AUTOPTR_CLEANUP_FUNC (FdroidAtl, fdroid_atl_free)

/*
 * `binary --install --non-interactive [--categories=A;B;] APK`. @categories is
 * the app's freedesktop categories (NULL-terminated, NULL or empty = no option, so
 * no Categories= key in the launcher); each one must be [A-Za-z0-9-]+, anything
 * else is FDROID_ERROR_INVALID_ENTRY and ATL is not run. Success is the exit status 0 and
 * nothing else. On failure @error is FDROID_ERROR_ATL and its message is the
 * detail of the last `error:` line ATL printed on stderr (ATL's text is English
 * only, it is relayed as is), or the exit status when there was none.
 * ATL's install replaces an installed package in place and keeps its data.
 */
gboolean fdroid_atl_install (const FdroidAtl *atl, const char *apk_path, const char *const *categories,
                             GCancellable *cancellable, GError **error);

/*
 * `binary --uninstall PACKAGE`: removes the launcher, the D-Bus service, the
 * APK and the data directory, and can be retried. @package must match the
 * Android package name grammar (FDROID_ERROR_INVALID_ENTRY otherwise): it is
 * never passed to ATL in any other shape, so it cannot look like an option.
 */
gboolean fdroid_atl_uninstall (const FdroidAtl *atl, const char *package, GCancellable *cancellable, GError **error);

/* Android's package name grammar: two or more dot-separated segments, each one
 * a letter followed by letters, digits or underscores. */
gboolean fdroid_package_name_is_valid (const char *package);

G_END_DECLS
