/* Install, update, uninstall and launch: see fdroid-install.h for the order of
 * the checks. The downloaded APK is untrusted until its SHA-256 matches the
 * one in the signed catalogue. */
#include <errno.h>
#include <gio/gdesktopappinfo.h>
#include <glib/gi18n.h>
#include <glib/gstdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "fdroid-apk.h"
#include "fdroid-error.h"
#include "fdroid-install.h"
#include "fdroid-update.h"

static gboolean
list_has (const char *const *list, const char *item)
{
  for (guint i = 0; list != NULL && list[i] != NULL; i++)
    if (g_ascii_strcasecmp (list[i], item) == 0)
      return TRUE;
  return FALSE;
}

static gboolean
is_sha256_hex (const char *text)
{
  if (text == NULL || strlen (text) != 64)
    return FALSE;
  for (guint i = 0; i < 64; i++)
    if (!g_ascii_isxdigit (text[i]))
      return FALSE;
  return TRUE;
}

/* A leftover that cannot be removed is logged: the failure being reported is the first one. */
static void
discard (const char *path)
{
  if (g_unlink (path) != 0 && errno != ENOENT)
    g_warning ("Cannot remove %s: %s", path, g_strerror (errno));
}

/* The download cache: ours alone, so that nobody else can swap the APK between
 * the hash and the signer extraction. */
static gboolean
prepare_apk_dir (const char *apk_dir, GError **error)
{
  GStatBuf st;

  if (g_mkdir_with_parents (apk_dir, 0700) != 0)
    {
      int saved = errno;

      g_set_error (error, FDROID_ERROR, FDROID_ERROR_FAILED, _("Cannot create %s: %s"), apk_dir, g_strerror (saved));
      return FALSE;
    }
  /* look before touching: a symlink must be refused before chmod can follow it */
  if (g_lstat (apk_dir, &st) != 0 || !S_ISDIR (st.st_mode) || st.st_uid != geteuid () || g_chmod (apk_dir, 0700) != 0)
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_FAILED, _("%s is not a private directory of yours"), apk_dir);
      return FALSE;
    }
  return TRUE;
}

static char *
file_sha256 (const char *path, GCancellable *cancellable, GError **error)
{
  g_autoptr(GFile) file = g_file_new_for_path (path);
  g_autoptr(GFileInputStream) in = g_file_read (file, cancellable, error);
  g_autoptr(GChecksum) sum = g_checksum_new (G_CHECKSUM_SHA256);
  guchar buffer[65536];
  gssize n;

  if (in == NULL)
    return NULL;
  while ((n = g_input_stream_read (G_INPUT_STREAM (in), buffer, sizeof buffer, cancellable, error)) > 0)
    g_checksum_update (sum, buffer, n);
  if (n < 0)
    return NULL;
  return g_strdup (g_checksum_get_string (sum));
}

/* Step 1: is the offer an update of what is installed, and may it be applied. */
static gboolean
check_update (const FdroidInstallRequest *req, const FdroidInstalled *installed, GError **error)
{
  FdroidOffer offer = { req->repo, req->version_code, req->signers, req->permissions, req->anti_features };
  g_auto(GStrv) added_permissions = NULL;
  g_auto(GStrv) added_anti_features = NULL;
  const char *name = req->display_name;

  switch (fdroid_update_evaluate (installed, &offer, &added_permissions, &added_anti_features))
    {
    case FDROID_UPDATE_AVAILABLE:
      if (!req->consent && (g_strv_length (added_permissions) > 0 || g_strv_length (added_anti_features) > 0))
        {
          g_set_error (error, FDROID_ERROR, FDROID_ERROR_CONSENT_REQUIRED,
                       _("The update of %s needs new permissions or anti-features and has to be confirmed"), name);
          return FALSE;
        }
      return TRUE;
    case FDROID_UPDATE_SIGNER_MISMATCH:
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_SIGNER_MISMATCH,
                   _("The update of %s is signed by a different key than the installed version"), name);
      return FALSE;
    case FDROID_UPDATE_SIGNER_UNKNOWN:
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_SIGNER_MISMATCH,
                   _("The signer of the installed %s is unknown, so an update cannot be checked against it"), name);
      return FALSE;
    case FDROID_UPDATE_HAND_INSTALLED:
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_FAILED,
                   _("%s was installed by hand and is never updated from a repository"), name);
      return FALSE;
    case FDROID_UPDATE_OTHER_REPO_SIGNER:
      /* Translators: 1 = app name, 2 = repository it is installed from, 3 = repository that is being installed from */
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_SIGNER_MISMATCH,
                   _("%1$s is installed from %2$s, and %3$s signs it with a different key: the two versions cannot "
                     "replace each other. Uninstall %1$s first (its data is lost), then install it from %3$s."),
                   name, installed->repo, req->repo);
      return FALSE;
    case FDROID_UPDATE_OTHER_REPO:
      /* Translators: 1 = app name, 2 = repository it is installed from, 3 = repository that is being installed from */
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_FAILED,
                   _("%1$s is installed from %2$s, which supplies its updates. To install it from %3$s, uninstall "
                     "%1$s first."),
                   name, installed->repo, req->repo);
      return FALSE;
    case FDROID_UPDATE_NOT_NEWER:
    default:
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_FAILED, _("This version of %s is not newer than the installed one"),
                   name);
      return FALSE;
    }
}

/* Hash and signer of the file at @apk against the catalogue: the authenticity
 * check, then the consistency check on top of it. */
static gboolean
verify_apk (const FdroidInstallRequest *req, const char *apk, GCancellable *cancellable, GError **error)
{
  g_autofree char *actual = file_sha256 (apk, cancellable, error);
  g_autofree char *signer = NULL;
  g_autoptr(GError) local = NULL;

  if (actual == NULL)
    return FALSE;
  if (g_ascii_strcasecmp (actual, req->apk_sha256) != 0)
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_BAD_DIGEST,
                   _("The download of %s does not match the checksum in the signed catalogue and was discarded"),
                   req->display_name);
      return FALSE;
    }
  signer = fdroid_apk_signer_sha256 (apk, &local);
  if (signer == NULL)
    {
      g_propagate_prefixed_error (error, g_steal_pointer (&local), _("Cannot read the signature of %s: "),
                                  req->display_name);
      return FALSE;
    }
  if (!list_has (req->signers, signer))
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_SIGNER_MISMATCH,
                   _("%s is signed by a key that the catalogue does not list for it"), req->display_name);
      return FALSE;
    }
  return TRUE;
}

/* Steps 2 to 4: the download, which is only trusted once it has the size the
 * signed index states; then the hash (authenticity) comes first and the file
 * gets its final name only after it. */
static gboolean
download_part (const FdroidInstallContext *ctx, const FdroidInstallRequest *req, const char *part,
               FdroidProgressFunc progress, gpointer progress_data, GCancellable *cancellable, GError **error)
{
  guint64 limit = req->apk_size > 0 ? req->apk_size : FDROID_APK_MAX_BYTES;
  GStatBuf st;

  if (limit > FDROID_APK_MAX_BYTES)
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_BAD_SIZE,
                   _("%s is announced as larger than the %" G_GUINT64_FORMAT " bytes an APK may have"),
                   req->display_name, (guint64) FDROID_APK_MAX_BYTES);
      return FALSE;
    }
  discard (part);
  if (!ctx->download (req->apk_url, part, limit, progress, progress_data, cancellable, error))
    return FALSE;
  /* a cancellation that the downloader did not notice is still a cancellation */
  if (g_cancellable_set_error_if_cancelled (cancellable, error))
    return FALSE;
  if (g_lstat (part, &st) != 0 || !S_ISREG (st.st_mode) || (guint64) st.st_size > limit ||
      (req->apk_size > 0 && (guint64) st.st_size != req->apk_size))
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_BAD_SIZE,
                   _("The download of %s does not have the size the signed catalogue states and was discarded"),
                   req->display_name);
      return FALSE;
    }
  return TRUE;
}

/* Steps 2 to 5 for @phase: the APK at @apk, whose name is final, is the one the
 * signed catalogue describes and carries one of its signers. */
static gboolean
fetch_and_verify (const FdroidInstallContext *ctx, const FdroidInstallRequest *req, const char *part,
                  const char *apk, FdroidProgressFunc progress, gpointer progress_data, GCancellable *cancellable,
                  GError **error)
{
  if (req->phase == FDROID_PHASE_APPLY)
    {
      if (!g_file_test (apk, G_FILE_TEST_IS_REGULAR))
        {
          g_set_error (error, FDROID_ERROR, FDROID_ERROR_FAILED, _("%s has not been downloaded yet"),
                       req->display_name);
          return FALSE;
        }
      return verify_apk (req, apk, cancellable, error);
    }
  /* a download already done and still good is not repeated */
  if (req->phase == FDROID_PHASE_DOWNLOAD && g_file_test (apk, G_FILE_TEST_IS_REGULAR))
    {
      g_autoptr(GError) stale = NULL;

      if (verify_apk (req, apk, cancellable, &stale))
        return TRUE;
      if (g_error_matches (stale, G_IO_ERROR, G_IO_ERROR_CANCELLED))
        {
          g_propagate_error (error, g_steal_pointer (&stale));
          return FALSE;
        }
      discard (apk);
    }
  if (!download_part (ctx, req, part, progress, progress_data, cancellable, error))
    return FALSE;
  /* authenticity first: the hash of the part, before it has its final name */
  {
    g_autofree char *actual = file_sha256 (part, cancellable, error);

    if (actual == NULL)
      return FALSE;
    if (g_ascii_strcasecmp (actual, req->apk_sha256) != 0)
      {
        g_set_error (error, FDROID_ERROR, FDROID_ERROR_BAD_DIGEST,
                     _("The download of %s does not match the checksum in the signed catalogue and was discarded"),
                     req->display_name);
        return FALSE;
      }
  }
  if (g_rename (part, apk) != 0)
    {
      int saved = errno;

      g_set_error (error, FDROID_ERROR, FDROID_ERROR_FAILED, _("Cannot rename %s: %s"), part, g_strerror (saved));
      return FALSE;
    }
  /* the signer of that same file */
  return verify_apk (req, apk, cancellable, error);
}

/* Steps 6 and 7. */
static gboolean
apply_and_record (const FdroidInstallContext *ctx, const FdroidInstallRequest *req, const char *apk,
                  GCancellable *cancellable, GError **error)
{
  g_autofree char *signer = fdroid_apk_signer_sha256 (apk, NULL);
  g_auto(GStrv) permissions = req->permissions != NULL ? g_strdupv ((char **) req->permissions) : NULL;
  g_auto(GStrv) anti_features = req->anti_features != NULL ? g_strdupv ((char **) req->anti_features) : NULL;
  FdroidInstalled entry = { (char *) req->package, (char *) req->repo, req->version_code, (char *) req->version,
                            NULL, permissions, anti_features };
  g_autoptr(GError) local = NULL;

  /* the signer was verified a moment ago, on the same private file */
  if (signer == NULL)
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_APK_MALFORMED, _("Cannot read the signature of %s"),
                   req->display_name);
      return FALSE;
    }
  entry.signer = signer;
  if (g_cancellable_set_error_if_cancelled (cancellable, error))
    return FALSE;
  /* Not interruptible from here: killing ATL would leave a half-installed app. */
  if (!fdroid_atl_install (ctx->atl, apk, req->categories, NULL, &local))
    {
      g_propagate_prefixed_error (error, g_steal_pointer (&local), _("Could not install %s: "), req->display_name);
      return FALSE;
    }
  if (!fdroid_state_record (ctx->state_path, &entry, &local))
    {
      g_propagate_prefixed_error (error, g_steal_pointer (&local),
                                  _("%s was installed but its state could not be recorded: "), req->display_name);
      return FALSE;
    }
  return TRUE;
}

gboolean
fdroid_install_apk (const FdroidInstallContext *ctx, const FdroidInstallRequest *req, const FdroidInstalled *installed,
                    FdroidProgressFunc progress, gpointer progress_data, GCancellable *cancellable, GError **error)
{
  g_autofree char *base = NULL;
  g_autofree char *part = NULL;
  g_autofree char *apk = NULL;
  gboolean ok;

  if (!fdroid_package_name_is_valid (req->package) || req->version_code <= 0 || req->apk_url == NULL ||
      !is_sha256_hex (req->apk_sha256) || req->signers == NULL || req->signers[0] == NULL)
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_ENTRY,
                   _("The catalogue entry of %s is incomplete: it needs a package name, a version code, an APK URL, "
                     "a SHA-256 and a signer"), req->display_name);
      return FALSE;
    }
  if (installed != NULL && !check_update (req, installed, error))
    return FALSE;
  if (!prepare_apk_dir (ctx->apk_dir, error))
    return FALSE;

  base = g_strdup_printf ("%s-%" G_GINT64_FORMAT ".apk", req->package, req->version_code);
  apk = g_build_filename (ctx->apk_dir, base, NULL);
  part = g_strconcat (apk, ".part", NULL);

  ok = fetch_and_verify (ctx, req, part, apk, progress, progress_data, cancellable, error);
  if (ok && req->phase != FDROID_PHASE_DOWNLOAD)
    ok = apply_and_record (ctx, req, apk, cancellable, error);
  /* a failure leaves nothing in the cache; so does an install. Only a finished
   * download phase keeps the verified APK, in the private directory, for the apply. */
  discard (part);
  if (!ok || req->phase != FDROID_PHASE_DOWNLOAD)
    discard (apk);
  return ok;
}

gboolean
fdroid_uninstall_package (const FdroidInstallContext *ctx, const char *package, const char *display_name,
                          GCancellable *cancellable, GError **error)
{
  g_autofree char *file = NULL;
  g_autofree char *apk = NULL;
  g_autoptr(GError) local = NULL;

  if (!fdroid_package_name_is_valid (package))
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_ENTRY, _("%s is not an Android package name"), package);
      return FALSE;
    }
  file = g_strconcat (package, ".apk", NULL);
  apk = g_build_filename (ctx->atl_data_base, "_installed_apks_", file, NULL);
  /* ATL's own record decides: after an outside removal only the stale state entry is left */
  if (g_file_test (apk, G_FILE_TEST_EXISTS) &&
      !fdroid_atl_uninstall (ctx->atl, package, cancellable, &local))
    {
      g_propagate_prefixed_error (error, g_steal_pointer (&local), _("Could not remove %s: "), display_name);
      return FALSE;
    }
  if (!fdroid_state_forget (ctx->state_path, package, &local))
    {
      g_propagate_prefixed_error (error, g_steal_pointer (&local), _("%s was removed but its state could not be updated: "),
                                  display_name);
      return FALSE;
    }
  return TRUE;
}

gboolean
fdroid_launch_package (const char *package, const char *display_name, GError **error)
{
  g_autofree char *desktop_id = NULL;
  g_autoptr(GDesktopAppInfo) info = NULL;
  g_autoptr(GError) local = NULL;

  if (!fdroid_package_name_is_valid (package))
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_ENTRY, _("%s is not an Android package name"), package);
      return FALSE;
    }
  desktop_id = g_strconcat (package, ".desktop", NULL);
  info = g_desktop_app_info_new (desktop_id);
  if (info == NULL)
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_FAILED, _("Cannot start %s: its launcher %s is not installed"),
                   display_name, desktop_id);
      return FALSE;
    }
  if (!g_app_info_launch (G_APP_INFO (info), NULL, NULL, &local))
    {
      g_propagate_prefixed_error (error, g_steal_pointer (&local), _("Cannot start %s: "), display_name);
      return FALSE;
    }
  return TRUE;
}
