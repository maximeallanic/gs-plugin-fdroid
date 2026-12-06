/* IzzyOnDroid's real index (a slice cut by tests/data/make-index-izzy-small.py): its packages convert with
 * their own origin and download address, and a package that F-Droid and IzzyOnDroid both carry comes out
 * with two different signers, which is what keeps one repository's update from replacing the other's app. */
#include "convert-env.h"

#define IZZY_URL "https://apt.izzysoft.de/fdroid/repo/"
#define IZZY_ONLY_ID "soko.ekibun.xposed.applocale"
#define SHARED_ID "com.github.mikulash.shareasqr"

static char *
convert_repo (const char *dir, const char *data_file, const char *name, const char *url)
{
  const char *exe = g_getenv ("FDROID_CONVERT");
  g_autofree char *index = data_path (data_file);
  g_autofree char *out = g_build_filename (dir, "out.xml.gz", NULL);
  g_autoptr(GError) error = NULL;
  const char *argv[] = { exe, "--repo-name", name, "--repo-url", url, "--index", index, "--out-xml", out, NULL };
  int status = -1;
  char *xml;

  g_assert_nonnull (exe);
  g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_DEFAULT, NULL, NULL, NULL, NULL, &status, &error);
  g_assert_no_error (error);
  g_assert_true (g_spawn_check_wait_status (status, NULL));
  xml = read_catalogue (out);
  g_unlink (out);
  return xml;
}

static char *
signer_of (const char *component)
{
  const char *key = "<value key=\"fdroid::signer\">";
  const char *at = strstr (component, key);
  const char *end;

  g_assert_nonnull (at);
  at += strlen (key);
  end = strstr (at, "</value>");
  g_assert_nonnull (end);
  g_assert_cmpuint (end - at, >=, 64);
  return g_strndup (at, end - at);
}

static void
test_izzy_slice (void)
{
  g_autofree char *dir = make_scratch_dir ();
  g_autofree char *xml = convert_repo (dir, "index-izzy-small.json", "IzzyOnDroid", IZZY_URL);
  g_autofree char *only = component_of (xml, IZZY_ONLY_ID);

  g_assert_nonnull (only);
  assert_has (xml, "origin=\"IzzyOnDroid\"");
  assert_has (only, "<value key=\"fdroid::repo\">IzzyOnDroid</value>");
  assert_has (only, "<value key=\"fdroid::apk-url\">" IZZY_URL IZZY_ONLY_ID "_16.apk</value>");
  assert_has (only, "<value key=\"fdroid::apk-sha256\">451bc313935f5ab0724aadbd1cdfa70cda9b59f2ba22f7833253aa8446750228</value>");
  g_rmdir (dir);
}

static void
test_shared_package_two_signers (void)
{
  g_autofree char *dir = make_scratch_dir ();
  g_autofree char *izzy = convert_repo (dir, "index-izzy-small.json", "IzzyOnDroid", IZZY_URL);
  g_autofree char *fdroid = convert_repo (dir, "index-izzy-shared-fdroid.json", "F-Droid", REPO_URL);
  g_autofree char *a = component_of (izzy, SHARED_ID);
  g_autofree char *b = component_of (fdroid, SHARED_ID);
  g_autofree char *sa = NULL;
  g_autofree char *sb = NULL;

  g_assert_nonnull (a);
  g_assert_nonnull (b);
  assert_has (a, "<value key=\"fdroid::repo\">IzzyOnDroid</value>");
  assert_has (b, "<value key=\"fdroid::repo\">F-Droid</value>");
  sa = signer_of (a);
  sb = signer_of (b);
  g_assert_cmpstr (sa, !=, sb);
  g_rmdir (dir);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/convert-izzy/slice", test_izzy_slice);
  g_test_add_func ("/convert-izzy/shared-package-two-signers", test_shared_package_two_signers);
  return g_test_run ();
}
