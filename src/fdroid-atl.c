#include <glib/gi18n.h>
#include <string.h>

#include "fdroid-atl.h"
#include "fdroid-error.h"

/* looked up in PATH; no extra library path unless atl.conf sets one */
#define DEFAULT_BINARY "android-translation-layer"

char *
fdroid_atl_default_conf_path (void)
{
  return g_build_filename (g_get_user_config_dir (), "gnome-software-fdroid", "atl.conf", NULL);
}

void
fdroid_atl_free (FdroidAtl *atl)
{
  if (atl == NULL)
    return;
  g_free (atl->binary);
  g_free (atl->library_path);
  g_free (atl);
}

FdroidAtl *
fdroid_atl_load (const char *conf_path, GError **error)
{
  g_autoptr(GKeyFile) kf = g_key_file_new ();
  g_autoptr(GError) local = NULL;
  g_autoptr(FdroidAtl) atl = g_new0 (FdroidAtl, 1);

  if (!g_key_file_load_from_file (kf, conf_path, G_KEY_FILE_NONE, &local) &&
      !g_error_matches (local, G_FILE_ERROR, G_FILE_ERROR_NOENT))
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_CONFIG, _("Cannot read %s: %s"), conf_path,
                   local->message);
      return NULL;
    }
  /* a missing file (or key) means the defaults */
  atl->binary = g_key_file_get_string (kf, "atl", "binary", NULL);
  atl->library_path = g_key_file_get_string (kf, "atl", "library-path", NULL);
  if (atl->binary == NULL || atl->binary[0] == '\0')
    {
      g_free (atl->binary);
      atl->binary = g_strdup (DEFAULT_BINARY);
    }
  if (atl->library_path != NULL && atl->library_path[0] == '\0')
    g_clear_pointer (&atl->library_path, g_free);
  return g_steal_pointer (&atl);
}

gboolean
fdroid_package_name_is_valid (const char *package)
{
  guint segments = 0;
  gboolean segment_start = TRUE;

  if (package == NULL)
    return FALSE;
  for (const char *p = package; *p != '\0'; p++)
    {
      if (segment_start)
        {
          if (!g_ascii_isalpha (*p))
            return FALSE;
          segment_start = FALSE;
          segments++;
        }
      else if (*p == '.')
        segment_start = TRUE;
      else if (!g_ascii_isalnum (*p) && *p != '_')
        return FALSE;
    }
  return segments >= 2 && !segment_start;
}

/* The detail of the last "error:" line of @stderr_text, or NULL. */
static char *
error_detail (const char *stderr_text)
{
  g_auto(GStrv) lines = g_strsplit (stderr_text, "\n", -1);
  char *detail = NULL;

  for (guint i = 0; lines[i] != NULL; i++)
    {
      const char *line = g_strstrip (lines[i]);

      if (g_str_has_prefix (line, "error:"))
        {
          g_free (detail);
          detail = g_strstrip (g_strdup (line + strlen ("error:")));
        }
    }
  if (detail != NULL && detail[0] == '\0')
    g_clear_pointer (&detail, g_free);
  return detail;
}

/*
 * Runs ATL with @argv (after the binary). The exit status decides; stderr is only
 * read to explain a failure. ATL's own messages are English-only, so they are
 * relayed verbatim after the (translated) sentence the caller prefixes.
 */
static gboolean
run_atl (const FdroidAtl *atl, const char *const *args, GCancellable *cancellable, GError **error)
{
  g_autoptr(GSubprocessLauncher) launcher = g_subprocess_launcher_new (G_SUBPROCESS_FLAGS_STDERR_PIPE |
                                                                       G_SUBPROCESS_FLAGS_STDOUT_SILENCE);
  g_autoptr(GPtrArray) argv = g_ptr_array_new ();
  g_autoptr(GSubprocess) process = NULL;
  g_autoptr(GBytes) err_bytes = NULL;
  g_autoptr(GError) local = NULL;
  const char *old_path = g_getenv ("LD_LIBRARY_PATH");
  g_autofree char *ld_path = NULL;
  g_autofree char *stderr_text = NULL;
  g_autofree char *detail = NULL;
  gsize len = 0;
  const guchar *data;

  if (atl->library_path != NULL)
    {
      ld_path = (old_path != NULL && old_path[0] != '\0')
                  ? g_strconcat (atl->library_path, ":", old_path, NULL) : g_strdup (atl->library_path);
      g_subprocess_launcher_setenv (launcher, "LD_LIBRARY_PATH", ld_path, TRUE);
    }
  g_ptr_array_add (argv, (gpointer) atl->binary);
  for (guint i = 0; args[i] != NULL; i++)
    g_ptr_array_add (argv, (gpointer) args[i]);
  g_ptr_array_add (argv, NULL);

  if (g_cancellable_set_error_if_cancelled (cancellable, error))
    return FALSE;
  process = g_subprocess_launcher_spawnv (launcher, (const char *const *) argv->pdata, &local);
  if (process == NULL)
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_ATL, _("Cannot run %s: %s"), atl->binary, local->message);
      return FALSE;
    }
  if (!g_subprocess_communicate (process, NULL, cancellable, NULL, &err_bytes, &local))
    {
      /* only reached by a cancellation or an I/O error: do not leave ATL running */
      g_subprocess_force_exit (process);
      g_subprocess_wait (process, NULL, NULL);
      g_propagate_error (error, g_steal_pointer (&local));
      return FALSE;
    }
  if (g_subprocess_get_if_exited (process) && g_subprocess_get_exit_status (process) == 0)
    return TRUE;

  data = err_bytes != NULL ? g_bytes_get_data (err_bytes, &len) : NULL;
  stderr_text = data != NULL ? g_utf8_make_valid ((const char *) data, len) : g_strdup ("");
  detail = error_detail (stderr_text);
  if (detail != NULL)
    g_set_error_literal (error, FDROID_ERROR, FDROID_ERROR_ATL, detail);
  else if (g_subprocess_get_if_exited (process))
    g_set_error (error, FDROID_ERROR, FDROID_ERROR_ATL, _("exit status %d, no error message"),
                 g_subprocess_get_exit_status (process));
  else
    g_set_error (error, FDROID_ERROR, FDROID_ERROR_ATL, _("terminated by signal %d"),
                 g_subprocess_get_term_sig (process));
  return FALSE;
}

/* One freedesktop category name: ASCII letters, digits and '-', never empty. */
static gboolean
category_is_valid (const char *category)
{
  if (category == NULL || category[0] == '\0')
    return FALSE;
  for (const char *p = category; *p != '\0'; p++)
    if (!g_ascii_isalnum (*p) && *p != '-')
      return FALSE;
  return TRUE;
}

gboolean
fdroid_atl_install (const FdroidAtl *atl, const char *apk_path, const char *const *categories,
                    GCancellable *cancellable, GError **error)
{
  g_autoptr(GString) option = g_string_new ("--categories=");
  const char *args[5] = { "--install", "--non-interactive", NULL, NULL, NULL };
  guint n = 2;

  if (!g_path_is_absolute (apk_path))
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_ENTRY, _("%s is not an absolute path"), apk_path);
      return FALSE;
    }
  for (guint i = 0; categories != NULL && categories[i] != NULL; i++)
    {
      if (!category_is_valid (categories[i]))
        {
          g_set_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_ENTRY, _("%s is not a valid launcher category"),
                       categories[i]);
          return FALSE;
        }
      g_string_append_printf (option, "%s;", categories[i]);
    }
  if (categories != NULL && categories[0] != NULL)
    args[n++] = option->str;
  args[n++] = apk_path;
  return run_atl (atl, args, cancellable, error);
}

gboolean
fdroid_atl_uninstall (const FdroidAtl *atl, const char *package, GCancellable *cancellable, GError **error)
{
  const char *args[] = { "--uninstall", package, NULL };

  if (!fdroid_package_name_is_valid (package))
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_ENTRY, _("%s is not an Android package name"), package);
      return FALSE;
    }
  return run_atl (atl, args, cancellable, error);
}
