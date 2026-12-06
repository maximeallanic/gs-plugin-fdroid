#pragma once

#include <gio/gio.h>
#include "fdroid-atl.h"
#include "fdroid-state.h"

G_BEGIN_DECLS

typedef void (*FdroidProgressFunc) (guint64 bytes_done, guint64 bytes_total, gpointer user_data);

/*
 * Downloads @url into @dest_path (a file it creates, replacing one that exists)
 * with progress and cancellation; on failure it may leave a partial file, which
 * the caller removes. Called from a worker thread. APKs are too big for
 * FdroidFetcher (a whole GBytes, no progress), hence this second typedef.
 */
typedef gboolean (*FdroidDownloader) (const char *url, const char *dest_path, guint64 max_bytes,
                                      FdroidProgressFunc progress, gpointer progress_data,
                                      GCancellable *cancellable, GError **error);

/*
 * The most an APK download may ever write when the catalogue gives no size, and
 * the most any size is believed: 2 GiB. Real APKs on f-droid.org stay in the low
 * hundreds of MB (the largest games a few hundred); 2 GiB leaves ample room, is
 * the limit of the 32-bit offsets the ZIP end record used for the signing block
 * relies on, and is still something a disk can absorb before the hash is known.
 */
#define FDROID_APK_MAX_BYTES (G_GUINT64_CONSTANT (2) * 1024 * 1024 * 1024)

/* Which part of an install runs: GNOME Software separates "download" from "apply". */
typedef enum {
  FDROID_PHASE_ALL,             /* download, verify, install */
  FDROID_PHASE_DOWNLOAD,        /* download and verify, keep the verified APK in the private cache */
  FDROID_PHASE_APPLY,           /* the APK must already be in the cache: verify it again, install */
} FdroidInstallPhase;

typedef struct {
  const FdroidAtl *atl;
  const char *apk_dir;          /* download cache, created with mode 0700 */
  const char *atl_data_base;    /* where ATL keeps _installed_apks_ (fdroid-state.h) */
  const char *state_path;       /* state.conf */
  FdroidDownloader download;
} FdroidInstallContext;

/* One version offered by a signed catalogue (everything borrowed). */
typedef struct {
  const char *package;
  const char *display_name;     /* for messages */
  const char *repo;
  const char *version;          /* (nullable) versionName */
  gint64 version_code;
  const char *apk_url;
  const char *apk_sha256;       /* from the signed index */
  guint64 apk_size;             /* from the signed index, 0 = unknown (then FDROID_APK_MAX_BYTES caps it) */
  FdroidInstallPhase phase;
  const char *const *signers;   /* signer.sha256 values of this version in the index */
  const char *const *permissions;
  const char *const *anti_features;
  const char *const *categories; /* freedesktop categories of the launcher, NULL = none */
  gboolean consent;             /* the user agreed to what an update adds */
} FdroidInstallRequest;

/*
 * Installs (@installed NULL) or updates (@installed set) one app. In this order:
 *  1. for an update: the offer must be an update of @installed (fdroid_update_evaluate:
 *     same repository, newer, recorded signer among the offer's), and what it
 *     adds in permissions and anti-features needs request->consent
 *     (FDROID_ERROR_CONSENT_REQUIRED). Catalogue data only, so it is done before
 *     spending bandwidth;
 *  2. download to <apk_dir>/PACKAGE-VERSIONCODE.apk.part, never more than the
 *     index size (or FDROID_APK_MAX_BYTES), and exactly that size
 *     (FDROID_ERROR_BAD_SIZE);
 *  3. SHA-256 against apk_sha256: this is the authenticity check
 *     (FDROID_ERROR_BAD_DIGEST);
 *  4. rename to PACKAGE-VERSIONCODE.apk;
 *  5. signer of that same file: it must be one of request->signers
 *     (FDROID_ERROR_SIGNER_MISMATCH). Never accepted on its own;
 *  6. ATL install;
 *  7. state record (with the permissions and anti-features of this version);
 *  8. delete the cached APK.
 * FDROID_PHASE_DOWNLOAD stops after step 5 and keeps the APK (an APK that is
 * already cached and verifies is not downloaded again); FDROID_PHASE_APPLY
 * starts at step 3 on that cached file and fails with FDROID_ERROR_FAILED when
 * it is not there, so the hash and signer are re-checked right before ATL.
 * On any failure nothing after the failing step happens, no .part or APK is
 * left in the cache and no state is written. Not interruptible once ATL runs
 * (killing it would leave a half-installed app).
 */
gboolean fdroid_install_apk (const FdroidInstallContext *ctx, const FdroidInstallRequest *request,
                             const FdroidInstalled *installed, FdroidProgressFunc progress,
                             gpointer progress_data, GCancellable *cancellable, GError **error);

/*
 * Uninstalls @package through ATL (which removes its data too, like Android),
 * then forgets its state. A package ATL does not have any more (removed behind
 * our back) is not an error: only the stale state entry is forgotten.
 * Works for hand-installed ("local") apps as well.
 */
gboolean fdroid_uninstall_package (const FdroidInstallContext *ctx, const char *package, const char *display_name,
                                   GCancellable *cancellable, GError **error);

/* g_desktop_app_info_new ("<package>.desktop") then g_app_info_launch (). */
gboolean fdroid_launch_package (const char *package, const char *display_name, GError **error);

G_END_DECLS
