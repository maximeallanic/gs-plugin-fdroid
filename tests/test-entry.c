#include <glib.h>
#include <gnutls/gnutls.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>
#include "fdroid-entry.h"

#define DEFAULT_FPR "43238D512C1E5EB2D6569F4A3AFBF5523418B82E0A3ED1552770ABB9A9C9CCAB"
#define WRONG_FPR "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"

static GBytes *
load_fixture (const char *name)
{
  const char *dir = g_getenv ("FDROID_TEST_DATA");
  g_assert_nonnull (dir);
  g_autofree char *path = g_build_filename (dir, name, NULL);
  g_autoptr(GError) error = NULL;
  g_autoptr(GMappedFile) map = g_mapped_file_new (path, FALSE, &error);
  g_assert_no_error (error);
  return g_mapped_file_get_bytes (map);
}

static void
test_entry_real_fdroid (void)
{
  g_autoptr(GBytes) jar = load_fixture ("entry-fdroid.jar");
  g_autoptr(GError) error = NULL;
  FdroidEntry *e = fdroid_entry_verify (jar, DEFAULT_FPR, &error);
  g_assert_no_error (error);
  g_assert_nonnull (e);
  g_assert_cmpstr (e->index_name, ==, "/index-v2.json");
  g_assert_cmpuint (strlen (e->index_sha256), ==, 64);
  g_assert_cmpuint (e->index_size, >, 0);
  g_assert_cmpint (e->timestamp, >, 0);
  g_assert_cmpuint (g_hash_table_size (e->diffs), >=, 1);

  GHashTableIter it;
  gpointer k, v;
  g_hash_table_iter_init (&it, e->diffs);
  while (g_hash_table_iter_next (&it, &k, &v))
    {
      FdroidFileRef *ref = v;
      g_assert_true (g_str_has_prefix (ref->name, "/diff/"));
      g_assert_cmpuint (strlen (ref->sha256), ==, 64);
    }

  /* The fingerprint comparison is case-insensitive. */
  g_autofree char *lower = g_ascii_strdown (DEFAULT_FPR, -1);
  FdroidEntry *e2 = fdroid_entry_verify (jar, lower, &error);
  g_assert_no_error (error);
  g_assert_nonnull (e2);
  fdroid_entry_free (e2);
  fdroid_entry_free (e);
}

static void
test_entry_wrong_fingerprint (void)
{
  g_autoptr(GBytes) jar = load_fixture ("entry-fdroid.jar");
  g_autoptr(GError) error = NULL;
  FdroidEntry *e = fdroid_entry_verify (jar, WRONG_FPR, &error);
  g_assert_null (e);
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_BAD_FINGERPRINT);
}

static void
test_entry_tampered (void)
{
  g_autoptr(GBytes) jar = load_fixture ("entry-tampered.jar");
  g_autoptr(GError) error = NULL;
  FdroidEntry *e = fdroid_entry_verify (jar, DEFAULT_FPR, &error);
  g_assert_null (e);
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_BAD_DIGEST);
}

static void
test_entry_garbage (void)
{
  g_autoptr(GBytes) junk = g_bytes_new_static ("not a jar", 9);
  g_autoptr(GError) error = NULL;
  FdroidEntry *e = fdroid_entry_verify (junk, DEFAULT_FPR, &error);
  g_assert_null (e);
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_ENTRY);
}

static void
test_entry_bad_manifest_digest (void)
{
  /* entry.json and its MANIFEST.MF digest changed; the signed .SF still holds
   * the digest of the original manifest. */
  g_autoptr(GBytes) jar = load_fixture ("entry-bad-manifest.jar");
  g_autoptr(GError) error = NULL;
  FdroidEntry *e = fdroid_entry_verify (jar, DEFAULT_FPR, &error);
  g_assert_null (e);
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_BAD_DIGEST);
}

static void
test_entry_bad_signature (void)
{
  /* The .SF was rewritten to match the forged manifest; the original PKCS#7
   * block no longer signs it. */
  g_autoptr(GBytes) jar = load_fixture ("entry-bad-signature.jar");
  g_autoptr(GError) error = NULL;
  FdroidEntry *e = fdroid_entry_verify (jar, DEFAULT_FPR, &error);
  g_assert_null (e);
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_BAD_SIGNATURE);
}

static void
test_entry_many_large_members (void)
{
  /* 100 unrelated 3 MiB members (300 MiB inflated). Cap the address space at
   * the current size plus 256 MiB: keeping them all would abort. */
  g_autoptr(GBytes) jar = load_fixture ("entry-bomb.jar");
  g_autoptr(GError) error = NULL;
  struct rlimit old, lim;
  g_autofree char *statm = NULL;
  g_assert_true (g_file_get_contents ("/proc/self/statm", &statm, NULL, NULL));
  guint64 pages = g_ascii_strtoull (statm, NULL, 10);

  g_assert_cmpint (getrlimit (RLIMIT_AS, &old), ==, 0);
  lim = old;
  lim.rlim_cur = pages * (guint64) sysconf (_SC_PAGESIZE) + 256 * 1024 * 1024;
  g_assert_cmpint (setrlimit (RLIMIT_AS, &lim), ==, 0);
  FdroidEntry *e = fdroid_entry_verify (jar, DEFAULT_FPR, &error);
  g_assert_cmpint (setrlimit (RLIMIT_AS, &old), ==, 0);

  g_assert_no_error (error);
  g_assert_nonnull (e);
  fdroid_entry_free (e);
}

static time_t
fake_time_2040 (time_t *t)
{
  time_t now = 2240000000; /* 2040-12, after the signer certificate's notAfter */
  if (t != NULL)
    *t = now;
  return now;
}

static void
test_entry_expired_signer_still_verifies (void)
{
  g_autoptr(GBytes) jar = load_fixture ("entry-fdroid.jar");
  g_autoptr(GError) error = NULL;
  gnutls_global_set_time_function (fake_time_2040);
  FdroidEntry *e = fdroid_entry_verify (jar, DEFAULT_FPR, &error);
  gnutls_global_set_time_function (time);
  g_assert_no_error (error);
  g_assert_nonnull (e);
  fdroid_entry_free (e);
}

static void
test_entry_bad_fingerprint_argument (void)
{
  g_autoptr(GBytes) jar = load_fixture ("entry-fdroid.jar");
  g_autoptr(GError) error = NULL;
  FdroidEntry *e = fdroid_entry_verify (jar, "4323", &error);
  g_assert_null (e);
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_BAD_FINGERPRINT);
}

static void
parse_expect (const char *json, gboolean ok)
{
  g_autoptr(GBytes) b = g_bytes_new_static (json, strlen (json));
  g_autoptr(GError) error = NULL;
  FdroidEntry *e = fdroid_entry_parse_json (b, &error);
  if (ok)
    {
      g_assert_no_error (error);
      g_assert_nonnull (e);
    }
  else
    {
      g_assert_null (e);
      g_assert_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_ENTRY);
    }
  fdroid_entry_free (e);
}

#define H64 "ABCDEF0123456789abcdef0123456789ABCDEF0123456789abcdef0123456789"

static void
test_entry_parse_validation (void)
{
  g_autoptr(GBytes) b = g_bytes_new_static (
    "{\"timestamp\":5,\"index\":{\"name\":\"/i\",\"sha256\":\"" H64 "\",\"size\":7}}", 
    strlen ("{\"timestamp\":5,\"index\":{\"name\":\"/i\",\"sha256\":\"" H64 "\",\"size\":7}}"));
  g_autoptr(GError) error = NULL;
  FdroidEntry *e = fdroid_entry_parse_json (b, &error);
  g_assert_no_error (error);
  g_assert_nonnull (e);
  g_assert_cmpstr (e->index_sha256, ==, "abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789");
  g_assert_cmpuint (e->index_size, ==, 7);
  fdroid_entry_free (e);

  /* non-hex digest */
  parse_expect ("{\"timestamp\":5,\"index\":{\"name\":\"/i\",\"sha256\":\"ZZZZZZ0123456789abcdef0123456789abcdef0123456789abcdef0123456789\",\"size\":7}}", FALSE);
  /* negative size */
  parse_expect ("{\"timestamp\":5,\"index\":{\"name\":\"/i\",\"sha256\":\"" H64 "\",\"size\":-1}}", FALSE);
  /* size as a string, as a float */
  parse_expect ("{\"timestamp\":5,\"index\":{\"name\":\"/i\",\"sha256\":\"" H64 "\",\"size\":\"7\"}}", FALSE);
  parse_expect ("{\"timestamp\":5,\"index\":{\"name\":\"/i\",\"sha256\":\"" H64 "\",\"size\":7.5}}", FALSE);
  /* name not a string */
  parse_expect ("{\"timestamp\":5,\"index\":{\"name\":3,\"sha256\":\"" H64 "\",\"size\":7}}", FALSE);
  /* timestamp not an integer */
  parse_expect ("{\"timestamp\":\"5\",\"index\":{\"name\":\"/i\",\"sha256\":\"" H64 "\",\"size\":7}}", FALSE);
  /* bad diff entry */
  parse_expect ("{\"timestamp\":5,\"index\":{\"name\":\"/i\",\"sha256\":\"" H64 "\",\"size\":7},\"diffs\":{\"1\":{\"name\":\"/d\",\"sha256\":\"xyz\",\"size\":1}}}", FALSE);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/entry/real_fdroid", test_entry_real_fdroid);
  g_test_add_func ("/entry/wrong_fingerprint", test_entry_wrong_fingerprint);
  g_test_add_func ("/entry/tampered", test_entry_tampered);
  g_test_add_func ("/entry/garbage", test_entry_garbage);
  g_test_add_func ("/entry/bad_manifest_digest", test_entry_bad_manifest_digest);
  g_test_add_func ("/entry/bad_signature", test_entry_bad_signature);
  g_test_add_func ("/entry/many_large_members", test_entry_many_large_members);
  g_test_add_func ("/entry/expired_signer_still_verifies", test_entry_expired_signer_still_verifies);
  g_test_add_func ("/entry/bad_fingerprint_argument", test_entry_bad_fingerprint_argument);
  g_test_add_func ("/entry/parse_validation", test_entry_parse_validation);
  return g_test_run ();
}
