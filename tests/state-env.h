#pragma once

/* Shared by test-state.c and test-antifeatures.c: a scratch ATL data base and
 * state.conf, and a catalogue silo written by hand. Nothing real is touched. */
#include <appstream.h>
#include <glib/gstdio.h>
#include <gnome-software.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "fdroid-state.h"
#include "gs-fdroid-refine.h"

#define DIARY_SHA256 "48277c5c97d05c8caa4adc8dd796dacedcbb88d42db9c9b44a6dba8ca96d002b"
#define OTHER_SHA256 "0000000000000000000000000000000000000000000000000000000000000001"
#define ID "org.example.app"
#define PERM_NET "android.permission.INTERNET"
#define PERM_CAMERA "android.permission.CAMERA"

typedef struct {
  char *dir;
  char *atl;
  char *state;
} Env;

static inline void
env_init (Env *env)
{
  const char *base = g_getenv ("FDROID_TEST_TMP");
  g_autofree char *tmpl = NULL;
  g_autofree char *apks = NULL;

  g_assert_nonnull (base);
  g_assert_cmpint (g_mkdir_with_parents (base, 0700), ==, 0);
  tmpl = g_build_filename (base, "state-XXXXXX", NULL);
  env->dir = g_strdup (g_mkdtemp (tmpl));
  g_assert_nonnull (env->dir);
  env->atl = g_build_filename (env->dir, "atl", NULL);
  env->state = g_build_filename (env->dir, "data", "gnome-software-fdroid", "state.conf", NULL);
  apks = g_build_filename (env->atl, "_installed_apks_", NULL);
  g_assert_cmpint (g_mkdir_with_parents (apks, 0700), ==, 0);
}

static inline void
env_clear (Env *env)
{
  /* exact paths only, never a glob */
  g_autofree char *apks = g_build_filename (env->atl, "_installed_apks_", NULL);
  g_autofree char *state_dir = g_path_get_dirname (env->state);
  g_autofree char *data_dir = g_path_get_dirname (state_dir);
  g_autoptr(GDir) d = g_dir_open (apks, 0, NULL);
  const char *name;

  while (d != NULL && (name = g_dir_read_name (d)) != NULL)
    {
      g_autofree char *p = g_build_filename (apks, name, NULL);
      g_assert_cmpint (g_remove (p), ==, 0);
    }
  g_rmdir (apks);
  g_rmdir (env->atl);
  g_unlink (env->state);
  g_rmdir (state_dir);
  g_rmdir (data_dir);
  g_assert_cmpint (g_rmdir (env->dir), ==, 0);
  g_free (env->dir);
  g_free (env->atl);
  g_free (env->state);
}

static inline char *
apk_path (Env *env, const char *package)
{
  g_autofree char *file = g_strconcat (package, ".apk", NULL);
  return g_build_filename (env->atl, "_installed_apks_", file, NULL);
}

static inline void
install_fixture_apk (Env *env, const char *package)
{
  g_autofree char *src = g_build_filename (g_getenv ("FDROID_TEST_DATA"), "apk-v3-diary.apk", NULL);
  g_autofree char *dst = apk_path (env, package);
  g_autofree char *data = NULL;
  gsize len;
  g_autoptr(GError) error = NULL;

  g_assert_true (g_file_get_contents (src, &data, &len, &error));
  g_assert_true (g_file_set_contents (dst, data, len, &error));
  g_assert_no_error (error);
}

static inline void
install_bytes (Env *env, const char *package, const char *data, gsize len)
{
  g_autofree char *dst = apk_path (env, package);
  g_autoptr(GError) error = NULL;

  g_assert_true (g_file_set_contents (dst, data, len, &error));
  g_assert_no_error (error);
}

static inline void
record (Env *env, const char *repo, gint64 code, const char *signer, char **perms, char **afs)
{
  FdroidInstalled e = { .package = (char *) ID, .repo = (char *) repo, .version_code = code, .version = (char *) "1.0",
                        .signer = (char *) signer, .permissions = perms, .anti_features = afs };
  g_autoptr(GError) error = NULL;

  g_assert_true (fdroid_state_record (env->state, &e, &error));
  g_assert_no_error (error);
}

static inline GHashTable *
scan (Env *env)
{
  g_autoptr(GError) error = NULL;
  GHashTable *t = fdroid_state_scan (env->atl, env->state, &error);

  g_assert_no_error (error);
  g_assert_nonnull (t);
  return t;
}

/* ---- the catalogue ------------------------------------------------------ */

static inline char *
component (const char *id, gint64 code, const char *version, const char *signers, const char *perms, const char *afs,
           const char *repo)
{
  return g_strdup_printf ("<component type=\"desktop-application\"><id>%s</id><name>App</name><summary>s</summary>"
                          "<description><p>Does things.</p></description>"
                          "<releases><release version=\"%s\" timestamp=\"1\"/></releases><custom>"
                          "<value key=\"fdroid::version-code\">%" G_GINT64_FORMAT "</value>"
                          "<value key=\"fdroid::signer\">%s</value><value key=\"fdroid::permissions\">%s</value>"
                          "<value key=\"fdroid::anti-features\">%s</value><value key=\"fdroid::repo\">%s</value>"
                          "</custom></component>",
                          id, version, code, signers, perms, afs, repo);
}

/* A plugin object that does nothing, for gs_appstream_search () and
 * gs_appstream_create_app (), which want one (for its app cache). */
typedef struct { GsPlugin parent; } TestPlugin;
typedef struct { GsPluginClass parent; } TestPluginClass;
G_DEFINE_TYPE (TestPlugin, test_plugin, GS_TYPE_PLUGIN)
static void test_plugin_class_init (TestPluginClass *klass) {}
static void test_plugin_init (TestPlugin *self) {}

/* A TestPlugin on a private message bus (GsPlugin asserts it has two connections). */
static inline GsPlugin *
make_test_plugin (void)
{
  static GTestDBus *bus = NULL;
  g_autoptr(GDBusConnection) session = NULL;
  g_autoptr(GDBusConnection) system = NULL;
  g_autoptr(GError) error = NULL;
  const GDBusConnectionFlags flags = G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
                                     G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION;

  if (bus == NULL)
    {
      bus = g_test_dbus_new (G_TEST_DBUS_NONE);
      g_test_dbus_up (bus);
    }
  session = g_dbus_connection_new_for_address_sync (g_test_dbus_get_bus_address (bus), flags, NULL, NULL, &error);
  g_assert_no_error (error);
  system = g_dbus_connection_new_for_address_sync (g_test_dbus_get_bus_address (bus), flags, NULL, NULL, &error);
  g_assert_no_error (error);
  return g_object_new (test_plugin_get_type (), "name", "test", "session-bus-connection", session,
                       "system-bus-connection", system, NULL);
}

/* Search matches tokenized text, as in gs-fdroid-silo.c. */
static inline gboolean
tokenize_cb (XbBuilderFixup *fixup, XbBuilderNode *bn, gpointer user_data, GError **error)
{
  const char *element = xb_builder_node_get_element (bn);

  if (g_strcmp0 (element, "id") == 0 || g_strcmp0 (element, "name") == 0 || g_strcmp0 (element, "summary") == 0)
    xb_builder_node_tokenize_text (bn);
  return TRUE;
}

/* Each argument is the inner XML of one repository: NULL for none. @locale
 * (nullable) is the user's, as gs_appstream_add_current_locales () would add. */
static inline XbSilo *
build_silo_for (const char *repo_a, const char *repo_b, const char *locale)
{
  g_autoptr(XbBuilder) builder = xb_builder_new ();
  g_autoptr(GError) error = NULL;
  const char *names[] = { "A", "B" };
  const char *contents[] = { repo_a, repo_b };
  XbSilo *silo;

  if (locale != NULL)
    xb_builder_add_locale (builder, locale);
  for (guint i = 0; i < 2; i++)
    {
      g_autoptr(XbBuilderSource) source = xb_builder_source_new ();
      g_autofree char *xml = g_strdup_printf ("<components origin=\"%s\" version=\"0.9\">%s</components>", names[i],
                                              contents[i] != NULL ? contents[i] : "");

      g_autoptr(XbBuilderFixup) tokens = xb_builder_fixup_new ("TextTokenize", tokenize_cb, NULL, NULL);

      g_assert_true (xb_builder_source_load_xml (source, xml, XB_BUILDER_SOURCE_FLAG_NONE, &error));
      g_assert_no_error (error);
      xb_builder_fixup_set_max_depth (tokens, 2);
      xb_builder_source_add_fixup (source, tokens);
      xb_builder_import_source (builder, source);
    }
  silo = xb_builder_compile (builder, XB_BUILDER_COMPILE_FLAG_SINGLE_LANG, NULL, &error);
  g_assert_no_error (error);
  g_assert_nonnull (silo);
  return silo;
}

static inline XbSilo *
build_silo (const char *repo_a, const char *repo_b)
{
  return build_silo_for (repo_a, repo_b, NULL);
}

static inline GsApp *
refine (XbSilo *silo, GHashTable *installed, GsPluginRefineRequireFlags flags)
{
  GsApp *app = gs_app_new (ID);
  g_autoptr(GError) error = NULL;

  g_assert_true (gs_fdroid_refine_app (NULL, app, flags, silo, "", AS_COMPONENT_SCOPE_USER, NULL, installed, &error));
  g_assert_no_error (error);
  return app;
}

