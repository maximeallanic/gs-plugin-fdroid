/* The built plugin must load the way GNOME Software loads it: every symbol
 * resolved up front (no lazy binding, so a missing one fails here and not in
 * the shell) and gs_plugin_query_type () returning a GsPlugin subclass. */
#include <gmodule.h>
#include <gnome-software.h>

static void
test_module_loads (void)
{
  const char *path = g_getenv ("FDROID_PLUGIN_MODULE");
  GType (*query_type) (void) = NULL;
  GType type;

  g_assert_nonnull (path);
  GModule *module = g_module_open (path, 0);
  if (module == NULL)
    g_error ("cannot load %s: %s", path, g_module_error ());
  g_assert_true (g_module_symbol (module, "gs_plugin_query_type", (gpointer *) &query_type));
  g_assert_nonnull (query_type);

  type = query_type ();
  g_assert_true (g_type_is_a (type, GS_TYPE_PLUGIN));
  g_assert_cmpstr (g_type_name (type), ==, "GsPluginFdroid");
  g_module_close (module);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/plugin/module_loads", test_module_loads);
  return g_test_run ();
}
