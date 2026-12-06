/* Refines a GsApp against a silo built from a catalogue the real converter
 * wrote from the fixture index. No GNOME Software process is involved. */
#include <glib/gstdio.h>
#include <gnome-software.h>
#include <string.h>
#include "gs-fdroid-refine.h"

#define X86_ID "net.satka.bleManager"

static XbSilo *
build_silo (char **catalogue_out)
{
  const char *data = g_getenv ("FDROID_TEST_DATA");
  const char *base = g_getenv ("FDROID_TEST_TMP");
  g_autoptr(GError) error = NULL;

  g_assert_cmpint (g_mkdir_with_parents (base, 0700), ==, 0);
  g_autofree char *tmpl = g_build_filename (base, "refine-XXXXXX", NULL);
  char *dir = g_mkdtemp (tmpl);
  g_assert_nonnull (dir);
  g_autofree char *index = g_build_filename (data, "index-small.json", NULL);
  g_autofree char *xml = g_build_filename (dir, "catalogue.xml.gz", NULL);
  const char *argv[] = { g_getenv ("GS_FDROID_CONVERT"), "--repo-name", "Fixture", "--repo-url",
                         "https://fixture.test/repo", "--index", index, "--out-xml", xml, NULL };
  int status = -1;
  g_assert_true (g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_DEFAULT, NULL, NULL, NULL, NULL, &status,
                               &error));
  g_assert_no_error (error);
  g_assert_true (g_spawn_check_wait_status (status, NULL));

  g_autoptr(XbBuilder) builder = xb_builder_new ();
  g_autoptr(XbBuilderSource) source = xb_builder_source_new ();
  g_autoptr(GFile) file = g_file_new_for_path (xml);
  g_assert_true (xb_builder_source_load_file (source, file, XB_BUILDER_SOURCE_FLAG_NONE, NULL, &error));
  g_assert_no_error (error);
  xb_builder_import_source (builder, source);
  XbSilo *silo = xb_builder_compile (builder, XB_BUILDER_COMPILE_FLAG_SINGLE_LANG, NULL, &error);
  g_assert_no_error (error);
  g_assert_nonnull (silo);
  *catalogue_out = g_strdup (xml);
  return silo;
}

static void
test_refine_details (void)
{
  g_autofree char *xml = NULL;
  g_autoptr(XbSilo) silo = build_silo (&xml);
  g_autoptr(GsApp) app = gs_app_new (X86_ID);
  g_autoptr(GError) error = NULL;
  guint64 size = 0;

  g_assert_true (gs_fdroid_refine_app (NULL, app,
                                       GS_PLUGIN_REFINE_REQUIRE_FLAGS_VERSION | GS_PLUGIN_REFINE_REQUIRE_FLAGS_SIZE |
                                       GS_PLUGIN_REFINE_REQUIRE_FLAGS_ORIGIN,
                                       silo, xml, AS_COMPONENT_SCOPE_USER, NULL, NULL, &error));
  g_assert_no_error (error);
  /* version: the <release version> the converter wrote (versionName of the offered build) */
  g_assert_cmpstr (gs_app_get_version (app), ==, "19");
  /* download size: fdroid::apk-size, the offered APK's size from the index */
  g_assert_cmpint (gs_app_get_size_download (app, &size), ==, GS_SIZE_TYPE_VALID);
  g_assert_cmpuint (size, ==, 4760445);
  g_assert_cmpstr (gs_app_get_origin (app), ==, "Fixture");
  g_assert_cmpint (gs_app_get_state (app), ==, GS_APP_STATE_AVAILABLE);
}

static void
test_refine_without_flags_leaves_them (void)
{
  g_autofree char *xml = NULL;
  g_autoptr(XbSilo) silo = build_silo (&xml);
  g_autoptr(GsApp) app = gs_app_new (X86_ID);
  g_autoptr(GError) error = NULL;

  g_assert_true (gs_fdroid_refine_app (NULL, app, GS_PLUGIN_REFINE_REQUIRE_FLAGS_ID, silo, xml,
                                       AS_COMPONENT_SCOPE_USER, NULL, NULL, &error));
  g_assert_no_error (error);
  g_assert_null (gs_app_get_version (app));
  g_assert_cmpint (gs_app_get_size_download (app, NULL), ==, GS_SIZE_TYPE_UNKNOWN);
}

static void
test_refine_unknown_id (void)
{
  g_autofree char *xml = NULL;
  g_autoptr(XbSilo) silo = build_silo (&xml);
  g_autoptr(GsApp) app = gs_app_new ("no.such.app");
  g_autoptr(GError) error = NULL;

  g_assert_true (gs_fdroid_refine_app (NULL, app, GS_PLUGIN_REFINE_REQUIRE_FLAGS_VERSION, silo, xml,
                                       AS_COMPONENT_SCOPE_USER, NULL, NULL, &error));
  g_assert_no_error (error);
  g_assert_null (gs_app_get_version (app));
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/refine/details", test_refine_details);
  g_test_add_func ("/refine/without_flags_leaves_them", test_refine_without_flags_leaves_them);
  g_test_add_func ("/refine/unknown_id", test_refine_unknown_id);
  return g_test_run ();
}
