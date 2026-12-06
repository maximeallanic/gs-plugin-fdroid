#pragma once

#include <glib.h>
#include "fdroid-error.h"
#include "fdroid-repos.h"

G_BEGIN_DECLS

/* Repository of an APK that has no (valid) state entry, i.e. one that was put
 * into ATL by hand rather than installed by this plugin. No repository can
 * carry this name (fdroid-repos.h). Such an app is shown as installed with the
 * origin "local" and never gets updates. */
#define FDROID_REPO_LOCAL FDROID_REPO_NAME_LOCAL

/*
 * One installed Android app.
 *
 * Source of truth for "is it installed": the file
 * <atl data base>/_installed_apks_/<package>.apk. Everything else comes from
 * state.conf, which only this plugin writes when it installs an APK whose hash
 * and signer were verified against the signed index.
 *
 * state.conf is a GKeyFile with one group per package:
 *   [org.example.app]
 *   repo=F-Droid                       name of the repository that installed it
 *   version-code=42                    Android versionCode
 *   version=1.4.2                      versionName (optional)
 *   signer=ab12...                     lowercase hex SHA-256 of the signing certificate
 *   permissions=android.permission.INTERNET;...   (optional)
 *   anti-features=Ads;Tracking;...                (optional)
 * "permissions" and "anti-features" are what the installed version declared
 * when it was installed, so that the next update can be compared with it
 * without reading the APK's binary manifest. A missing key means "unknown",
 * which is not the same as an empty list: everything the new version declares
 * is then treated as added.
 */
typedef struct {
  char *package;
  char *repo;
  gint64 version_code;      /* 0 for a hand-installed APK */
  char *version;            /* (nullable) versionName */
  char *signer;             /* (nullable) as recorded at install time; NULL for a hand-installed APK */
  char **permissions;       /* (nullable) NULL-terminated; NULL = unknown */
  char **anti_features;     /* (nullable) NULL-terminated; NULL = unknown */
} FdroidInstalled;

void fdroid_installed_free (FdroidInstalled *installed);
G_DEFINE_AUTOPTR_CLEANUP_FUNC (FdroidInstalled, fdroid_installed_free)

/* ~/.local/share/android_translation_layer and
 * ~/.local/share/gnome-software-fdroid/state.conf (g_get_user_data_dir ()). */
char *fdroid_state_default_atl_base (void);
char *fdroid_state_default_path (void);

/*
 * package -> FdroidInstalled (the key is the struct's own package string).
 * Entries of _installed_apks_ that are not regular files are skipped. APKs are
 * never opened: a scan is a directory listing plus one stat each, so it is cheap
 * enough for every refine. An APK without a valid state entry is hand-installed
 * (FDROID_REPO_LOCAL). A state.conf that cannot be parsed, or one bad entry in
 * it, is reported with g_warning () and treated as "no state" for what it
 * covers, so one bad byte never takes the whole store down. A missing
 * _installed_apks_ or state.conf means nothing installed / no state.
 */
GHashTable *fdroid_state_scan (const char *atl_data_base, const char *state_path, GError **error);

/* Serialised by a process-wide lock, see fdroid-state.c. Atomic: the file is rewritten under a temporary name and renamed. The
 * directory is created with mode 0700. A state.conf that cannot be parsed is
 * never overwritten: FDROID_ERROR_INVALID_CONFIG, so that nothing is lost. */
gboolean fdroid_state_record (const char *state_path, const FdroidInstalled *entry, GError **error);
/* Removing a package that has no entry succeeds. */
gboolean fdroid_state_forget (const char *state_path, const char *package, GError **error);

G_END_DECLS
