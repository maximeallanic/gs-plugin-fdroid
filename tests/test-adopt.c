/* Hand-installed APKs adopted when they are a catalogue release. */
#include <glib/gstdio.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <gnome-software.h>

#include "gs-fdroid-adopt.h"

#define DIARY "org.billthefarmer.diary"
#define DIARY_SIGNER "48277c5c97d05c8caa4adc8dd796dacedcbb88d42db9c9b44a6dba8ca96d002b"

typedef struct {
  char *dir;
  char *atl_base;
  char *state;
  char *apk_sha256;
} Env;

static void
env_init (Env *env)
{
  g_autofree char *tmpl = NULL;
  g_autofree char *apks = NULL;
  g_autofree char *fixture = g_build_filename (g_getenv ("FDROID_TEST_DATA"), "apk-v3-diary.apk", NULL);
  g_autofree char *installed = NULL;
  g_autofree char *contents = NULL;
  gsize length;

  g_assert_cmpint (g_mkdir_with_parents (g_getenv ("FDROID_TEST_TMP"), 0700), ==, 0);
  tmpl = g_build_filename (g_getenv ("FDROID_TEST_TMP"), "adopt-XXXXXX", NULL);
  env->dir = g_strdup (g_mkdtemp (tmpl));
  g_assert_nonnull (env->dir);
  env->atl_base = g_build_filename (env->dir, "atl", NULL);
  env->state = g_build_filename (env->dir, "state.conf", NULL);
  apks = g_build_filename (env->atl_base, "_installed_apks_", NULL);
  g_assert_cmpint (g_mkdir_with_parents (apks, 0700), ==, 0);
  g_assert_true (g_file_get_contents (fixture, &contents, &length, NULL));
  installed = g_build_filename (apks, DIARY ".apk", NULL);
  g_assert_true (g_file_set_contents (installed, contents, length, NULL));
  env->apk_sha256 = g_compute_checksum_for_data (G_CHECKSUM_SHA256, (const guchar *) contents, length);
}

static void
env_clear (Env *env)
{
  g_autofree char *apk = g_build_filename (env->atl_base, "_installed_apks_", DIARY ".apk", NULL);
  g_autofree char *apks = g_path_get_dirname (apk);

  g_unlink (apk);
  g_rmdir (apks);
  g_rmdir (env->atl_base);
  g_unlink (env->state);
  g_rmdir (env->dir);
  g_free (env->dir);
  g_free (env->atl_base);
  g_free (env->state);
  g_free (env->apk_sha256);
}

/* A catalogue "Fixture" with one release of DIARY whose APK has @sha256. */
static XbSilo *
silo_with_release (const char *sha256)
{
  g_autofree char *xml = g_strdup_printf (
    "<components origin='Fixture'><component type='desktop-application'><id>" DIARY "</id>"
    "<name>Diary</name><releases><release version='1.2'/></releases><custom>"
    "<value key='fdroid::apk-sha256'>%s</value><value key='fdroid::version-code'>120</value>"
    "<value key='fdroid::signer'>" DIARY_SIGNER "</value>"
    "<value key='fdroid::permissions'>android.permission.INTERNET</value>"
    "<value key='fdroid::anti-features'></value></custom></component></components>", sha256);
  g_autoptr(XbBuilder) builder = xb_builder_new ();
  g_autoptr(XbBuilderSource) source = xb_builder_source_new ();
  g_autoptr(GError) error = NULL;
  XbSilo *silo;

  g_assert_true (xb_builder_source_load_xml (source, xml, XB_BUILDER_SOURCE_FLAG_NONE, &error));
  g_assert_no_error (error);
  xb_builder_import_source (builder, source);
  silo = xb_builder_compile (builder, XB_BUILDER_COMPILE_FLAG_NONE, NULL, &error);
  g_assert_no_error (error);
  return silo;
}

static void
test_adopts_the_catalogue_release (void)
{
  Env env = { 0 };
  g_autoptr(XbSilo) silo = NULL;
  g_autoptr(GHashTable) installed = NULL;
  g_autoptr(GHashTable) rescanned = NULL;
  g_autoptr(GError) error = NULL;
  const FdroidInstalled *entry;

  env_init (&env);
  silo = silo_with_release (env.apk_sha256);
  installed = fdroid_state_scan (env.atl_base, env.state, &error);
  g_assert_no_error (error);
  g_assert_cmpstr (((FdroidInstalled *) g_hash_table_lookup (installed, DIARY))->repo, ==, FDROID_REPO_LOCAL);

  g_assert_true (gs_fdroid_adopt_hand_installed (silo, env.atl_base, env.state, installed, &error));
  g_assert_no_error (error);
  entry = g_hash_table_lookup (installed, DIARY);
  g_assert_cmpstr (entry->repo, ==, "Fixture");
  g_assert_cmpint (entry->version_code, ==, 120);
  g_assert_cmpstr (entry->version, ==, "1.2");
  g_assert_cmpstr (entry->signer, ==, DIARY_SIGNER);
  g_assert_cmpstr (entry->permissions[0], ==, "android.permission.INTERNET");

  /* recorded: the next scan knows it without the catalogue */
  rescanned = fdroid_state_scan (env.atl_base, env.state, &error);
  g_assert_no_error (error);
  entry = g_hash_table_lookup (rescanned, DIARY);
  g_assert_cmpstr (entry->repo, ==, "Fixture");
  g_assert_cmpint (entry->version_code, ==, 120);
  env_clear (&env);
}

static void
test_other_build_stays_hand_installed (void)
{
  Env env = { 0 };
  g_autoptr(XbSilo) silo = silo_with_release ("00000000000000000000000000000000000000000000000000000000000000ff");
  g_autoptr(GHashTable) installed = NULL;
  g_autoptr(GError) error = NULL;

  env_init (&env);
  installed = fdroid_state_scan (env.atl_base, env.state, &error);
  g_assert_no_error (error);
  g_assert_true (gs_fdroid_adopt_hand_installed (silo, env.atl_base, env.state, installed, &error));
  g_assert_no_error (error);
  g_assert_cmpstr (((FdroidInstalled *) g_hash_table_lookup (installed, DIARY))->repo, ==, FDROID_REPO_LOCAL);
  g_assert_false (g_file_test (env.state, G_FILE_TEST_EXISTS));
  env_clear (&env);
}

/* The state file cannot be written: the scan still succeeds and the app stays what it was. */
static void
test_unwritable_state_does_not_fail_the_scan (void)
{
  Env env = { 0 };
  g_autoptr(XbSilo) silo = NULL;
  g_autoptr(GHashTable) installed = NULL;
  g_autoptr(GError) error = NULL;
  g_autofree char *unwritable = NULL;

  env_init (&env);
  /* a path below a regular file: neither the directory nor the file can be created */
  unwritable = g_build_filename (env.atl_base, "_installed_apks_", DIARY ".apk", "state.conf", NULL);
  silo = silo_with_release (env.apk_sha256);
  installed = fdroid_state_scan (env.atl_base, env.state, &error);
  g_assert_no_error (error);
  g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*Cannot record " DIARY "*");
  g_assert_true (gs_fdroid_adopt_hand_installed (silo, env.atl_base, unwritable, installed, &error));
  g_test_assert_expected_messages ();
  g_assert_no_error (error);
  g_assert_cmpstr (((FdroidInstalled *) g_hash_table_lookup (installed, DIARY))->repo, ==, FDROID_REPO_LOCAL);
  env_clear (&env);
}

/* A rewrite in place that keeps the size and puts the modification time back must not be read from the memo. */
static void
test_rewritten_apk_is_hashed_again (void)
{
  Env env = { 0 };
  g_autoptr(XbSilo) other = silo_with_release ("00000000000000000000000000000000000000000000000000000000000000ff");
  g_autoptr(XbSilo) silo = NULL;
  g_autoptr(GHashTable) installed = NULL;
  g_autoptr(GHashTable) rescanned = NULL;
  g_autoptr(GError) error = NULL;
  g_autofree char *apk = NULL;
  g_autofree char *rewritten_sha256 = NULL;
  g_autofree char *contents = NULL;
  struct stat st;
  struct timespec times[2];
  gsize length;
  FILE *file;

  env_init (&env);
  apk = g_build_filename (env.atl_base, "_installed_apks_", DIARY ".apk", NULL);
  /* first scan: no release matches, the hash of the original is memoised */
  installed = fdroid_state_scan (env.atl_base, env.state, &error);
  g_assert_no_error (error);
  g_assert_true (gs_fdroid_adopt_hand_installed (other, env.atl_base, env.state, installed, &error));
  g_assert_cmpstr (((FdroidInstalled *) g_hash_table_lookup (installed, DIARY))->repo, ==, FDROID_REPO_LOCAL);

  /* change one byte of the local entries (the signing block is untouched), same inode, same size, same mtime */
  g_assert_cmpint (stat (apk, &st), ==, 0);
  g_assert_true (g_file_get_contents (apk, &contents, &length, NULL));
  contents[64] ^= 0x5a;
  file = fopen (apk, "r+b");
  g_assert_nonnull (file);
  g_assert_cmpint (fwrite (contents, 1, length, file), ==, length);
  g_assert_cmpint (fclose (file), ==, 0);
  times[0] = st.st_atim;
  times[1] = st.st_mtim;
  g_assert_cmpint (utimensat (AT_FDCWD, apk, times, 0), ==, 0);
  rewritten_sha256 = g_compute_checksum_for_data (G_CHECKSUM_SHA256, (const guchar *) contents, length);
  g_assert_cmpstr (rewritten_sha256, !=, env.apk_sha256);

  silo = silo_with_release (rewritten_sha256);
  rescanned = fdroid_state_scan (env.atl_base, env.state, &error);
  g_assert_no_error (error);
  g_assert_true (gs_fdroid_adopt_hand_installed (silo, env.atl_base, env.state, rescanned, &error));
  g_assert_no_error (error);
  g_assert_cmpstr (((FdroidInstalled *) g_hash_table_lookup (rescanned, DIARY))->repo, ==, "Fixture");
  env_clear (&env);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/adopt/catalogue-release", test_adopts_the_catalogue_release);
  g_test_add_func ("/adopt/other-build", test_other_build_stays_hand_installed);
  g_test_add_func ("/adopt/unwritable-state", test_unwritable_state_does_not_fail_the_scan);
  g_test_add_func ("/adopt/rewritten-apk", test_rewritten_apk_is_hashed_again);
  return g_test_run ();
}
