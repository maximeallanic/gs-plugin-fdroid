#pragma once

/* Shared by test-actions.c and test-actions-extra.c: a scratch directory with a
 * fake ATL (a shell script configured through atl.conf), an APK cache, an ATL
 * data base and state.conf. The real ATL, portal, launchers and state are never
 * touched. */
#include <glib/gstdio.h>
#include <string.h>
#include <sys/stat.h>

#include "fdroid-atl.h"
#include "fdroid-install.h"
#include "fdroid-state.h"

#define DIARY "org.billthefarmer.diary"
#define DIARY_SIGNER "48277c5c97d05c8caa4adc8dd796dacedcbb88d42db9c9b44a6dba8ca96d002b"
#define OTHER_SIGNER "0000000000000000000000000000000000000000000000000000000000000001"
#define PERM_NET "android.permission.INTERNET"
#define PERM_CAMERA "android.permission.CAMERA"

typedef struct {
  char *dir;        /* everything below lives in here */
  char *apk_dir;    /* the download cache (does not exist yet) */
  char *atl_base;   /* fake ATL data dir with _installed_apks_ */
  char *state;      /* state.conf */
  char *calls;      /* one line per fake-ATL call */
  char *mode;       /* "ok" or "fail"; read by the fake ATL */
  char *conf;       /* atl.conf */
  char *fixture;    /* the APK that is "served" */
  char *sha256;     /* its SHA-256 */
  guint64 size;     /* its size */
  FdroidAtl *atl;
  FdroidInstallContext ctx;
} Env;

static int downloader_calls;
static guint64 last_max_bytes;

typedef struct {
  FdroidProgressFunc progress;
  gpointer data;
} Bridge;

static void
bridge_cb (goffset done, goffset total, gpointer user_data)
{
  Bridge *bridge = user_data;

  if (bridge->progress != NULL)
    bridge->progress (done, total, bridge->data);
}

/* "Downloads" a file:// URL by copying it, reporting progress. */
static gboolean
copy_downloader (const char *url, const char *dest, guint64 max_bytes, FdroidProgressFunc progress,
                 gpointer progress_data, GCancellable *cancellable, GError **error)
{
  g_autoptr(GFile) src = g_file_new_for_uri (url);
  g_autoptr(GFile) dst = g_file_new_for_path (dest);
  Bridge bridge = { progress, progress_data };

  downloader_calls++;
  last_max_bytes = max_bytes;
  return g_file_copy (src, dst, G_FILE_COPY_OVERWRITE, cancellable, bridge_cb, &bridge, error);
}

static void
write_file (const char *path, const char *content, int mode)
{
  g_autoptr(GError) error = NULL;

  g_assert_true (g_file_set_contents (path, content, -1, &error));
  g_assert_no_error (error);
  g_assert_cmpint (g_chmod (path, mode), ==, 0);
}

static inline void
env_init (Env *env, const char *mode)
{
  const char *base = g_getenv ("FDROID_TEST_TMP");
  g_autofree char *tmpl = NULL;
  g_autofree char *installed_dir = NULL;
  g_autofree char *script = NULL;
  g_autofree char *script_path = NULL;
  g_autofree char *conf = NULL;
  g_autofree char *fixture_data = NULL;
  gsize len;
  g_autoptr(GError) error = NULL;

  g_assert_nonnull (base);
  g_assert_cmpint (g_mkdir_with_parents (base, 0700), ==, 0);
  tmpl = g_build_filename (base, "actions-XXXXXX", NULL);
  env->dir = g_strdup (g_mkdtemp (tmpl));
  g_assert_nonnull (env->dir);
  env->apk_dir = g_build_filename (env->dir, "cache", "apk", NULL);
  env->atl_base = g_build_filename (env->dir, "atl", NULL);
  env->state = g_build_filename (env->dir, "data", "state.conf", NULL);
  env->calls = g_build_filename (env->dir, "calls", NULL);
  env->mode = g_build_filename (env->dir, "mode", NULL);
  env->conf = g_build_filename (env->dir, "atl.conf", NULL);
  installed_dir = g_build_filename (env->atl_base, "_installed_apks_", NULL);
  g_assert_cmpint (g_mkdir_with_parents (installed_dir, 0700), ==, 0);
  write_file (env->mode, mode, 0600);

  /* The package is whatever "pkg" holds; --install copies the APK as <pkg>.apk,
   * --uninstall removes it. */
  script_path = g_build_filename (env->dir, "fake-atl.sh", NULL);
  script = g_strdup_printf (
    "#!/bin/sh\n"
    "echo \"$* LD=$LD_LIBRARY_PATH\" >> '%s'\n"
    "if [ \"$(cat '%s')\" = fail ]; then echo 'error: portal refused' >&2; exit 1; fi\n"
    "case \"$1\" in\n"
    "  --install) for a; do apk=\"$a\"; done; cp \"$apk\" '%s/_installed_apks_/'\"$(cat '%s/pkg')\".apk ;;\n"
    "  --uninstall) rm \"%s/_installed_apks_/$2.apk\" || { echo 'error: not installed' >&2; exit 1; } ;;\n"
    "  *) echo 'error: bad usage' >&2; exit 2 ;;\n"
    "esac\n",
    env->calls, env->mode, env->atl_base, env->dir, env->atl_base);
  write_file (script_path, script, 0700);
  {
    g_autofree char *pkg = g_build_filename (env->dir, "pkg", NULL);

    write_file (pkg, DIARY, 0600);
  }
  conf = g_strdup_printf ("[atl]\nbinary=%s\nlibrary-path=%s/lib\n", script_path, env->dir);
  write_file (env->conf, conf, 0600);

  env->fixture = g_build_filename (g_getenv ("FDROID_TEST_DATA"), "apk-v3-diary.apk", NULL);
  g_assert_true (g_file_get_contents (env->fixture, &fixture_data, &len, &error));
  g_assert_no_error (error);
  env->size = len;
  env->sha256 = g_compute_checksum_for_data (G_CHECKSUM_SHA256, (const guchar *) fixture_data, len);

  env->atl = fdroid_atl_load (env->conf, &error);
  g_assert_no_error (error);
  g_assert_nonnull (env->atl);
  env->ctx = (FdroidInstallContext) { env->atl, env->apk_dir, env->atl_base, env->state, copy_downloader };
  downloader_calls = 0;
}

/* Removes the tree created by env_init (): exact paths, never a glob. */
static void
remove_tree (const char *path)
{
  g_autoptr(GDir) dir = g_dir_open (path, 0, NULL);
  const char *name;

  while (dir != NULL && (name = g_dir_read_name (dir)) != NULL)
    {
      g_autofree char *child = g_build_filename (path, name, NULL);
      GStatBuf st;

      g_assert_cmpint (g_lstat (child, &st), ==, 0);
      if (S_ISDIR (st.st_mode))
        remove_tree (child);
      else
        g_assert_cmpint (g_unlink (child), ==, 0);
    }
  g_assert_cmpint (g_rmdir (path), ==, 0);
}

static inline void
env_clear (Env *env)
{
  remove_tree (env->dir);
  fdroid_atl_free (env->atl);
  g_free (env->dir);
  g_free (env->apk_dir);
  g_free (env->atl_base);
  g_free (env->state);
  g_free (env->calls);
  g_free (env->mode);
  g_free (env->conf);
  g_free (env->fixture);
  g_free (env->sha256);
}

/* The lines the fake ATL logged; NULL when it was never called. */
static inline char *
atl_calls (Env *env)
{
  char *text = NULL;

  if (!g_file_get_contents (env->calls, &text, NULL, NULL))
    return NULL;
  return text;
}

/* Number of entries in the APK cache (0 when it does not exist). */
static inline guint
cache_entries (Env *env)
{
  g_autoptr(GDir) dir = g_dir_open (env->apk_dir, 0, NULL);
  guint n = 0;

  while (dir != NULL && g_dir_read_name (dir) != NULL)
    n++;
  return n;
}

static inline FdroidInstallRequest
diary_request (Env *env, gint64 code)
{
  static const char *const signers[] = { DIARY_SIGNER, NULL };
  static const char *const perms[] = { PERM_NET, NULL };
  static const char *const afs[] = { NULL };
  g_autofree char *url = g_filename_to_uri (env->fixture, NULL, NULL);
  FdroidInstallRequest req = {
    .package = DIARY, .display_name = "Diary", .repo = "F-Droid", .version = "1.9", .version_code = code,
    .apk_url = NULL, .apk_sha256 = env->sha256, .apk_size = env->size, .signers = signers, .permissions = perms, .anti_features = afs,
  };

  /* the URL outlives this call: leaked on purpose in a test binary */
  req.apk_url = g_steal_pointer (&url);
  return req;
}

static inline GHashTable *
scan (Env *env)
{
  g_autoptr(GError) error = NULL;
  GHashTable *t = fdroid_state_scan (env->atl_base, env->state, &error);

  g_assert_no_error (error);
  g_assert_nonnull (t);
  return t;
}

static inline void
record (Env *env, gint64 code, const char *signer, char **perms)
{
  FdroidInstalled e = { .package = (char *) DIARY, .repo = (char *) "F-Droid", .version_code = code,
                        .version = (char *) "1.0", .signer = (char *) signer, .permissions = perms };
  g_autoptr(GError) error = NULL;

  g_assert_true (fdroid_state_record (env->state, &e, &error));
  g_assert_no_error (error);
}

static inline void
put_installed_apk (Env *env)
{
  g_autofree char *dst = g_build_filename (env->atl_base, "_installed_apks_", DIARY ".apk", NULL);

  write_file (dst, "old", 0600);
}

