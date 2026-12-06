#pragma once

/* Shared by the converter tests: scratch directories, running gs-fdroid-convert
 * and reading back the catalogue it wrote. */
#include <glib.h>
#include <glib/gstdio.h>
#include <gio/gio.h>
#include <json-glib/json-glib.h>
#include <string.h>
#include <sys/wait.h>
#include "fdroid-error.h"

#define X86_ID "net.satka.bleManager"
#define ARM_ID "nodomain.hoopdraw"
#define NONE_ID "org.basic.lg"
#define NSFW_ID "com.starapps.tools.tnefextractor"
#define PARTIAL_ID "eu.quelltext.gita"
#define REPO_URL "https://f-droid.org/repo/"

static inline char *
data_path (const char *name)
{
  const char *dir = g_getenv ("FDROID_TEST_DATA");
  g_assert_nonnull (dir);
  return g_build_filename (dir, name, NULL);
}

/* Scratch directories live under the meson build directory, never in /tmp (RAM). */
static inline char *
make_scratch_dir (void)
{
  const char *base = g_getenv ("FDROID_TEST_TMP");
  g_assert_nonnull (base);
  g_assert_cmpint (g_mkdir_with_parents (base, 0700), ==, 0);
  g_autofree char *tmpl = g_build_filename (base, "convert-XXXXXX", NULL);
  char *dir = g_mkdtemp (tmpl);
  g_assert_nonnull (dir);
  return g_strdup (dir);
}

/* Runs gs-fdroid-convert; returns its exit status. @extra is NULL-terminated. */
static inline int
run_convert (const char *index, const char *out_xml, const char *const *extra, char **stderr_text)
{
  const char *exe = g_getenv ("FDROID_CONVERT");
  g_autoptr(GPtrArray) argv = g_ptr_array_new ();
  g_autoptr(GError) error = NULL;
  int status = -1;

  g_assert_nonnull (exe);
  g_ptr_array_add (argv, (gpointer) exe);
  g_ptr_array_add (argv, "--repo-name");
  g_ptr_array_add (argv, "F-Droid");
  g_ptr_array_add (argv, "--repo-url");
  g_ptr_array_add (argv, REPO_URL);
  g_ptr_array_add (argv, "--index");
  g_ptr_array_add (argv, (gpointer) index);
  g_ptr_array_add (argv, "--out-xml");
  g_ptr_array_add (argv, (gpointer) out_xml);
  for (gsize i = 0; extra != NULL && extra[i] != NULL; i++)
    g_ptr_array_add (argv, (gpointer) extra[i]);
  g_ptr_array_add (argv, NULL);
  g_spawn_sync (NULL, (char **) argv->pdata, NULL, G_SPAWN_DEFAULT, NULL, NULL, NULL,
                stderr_text, &status, &error);
  g_assert_no_error (error);
  return g_spawn_check_wait_status (status, NULL) ? 0 : (WIFEXITED (status) ? WEXITSTATUS (status) : -1);
}

/* Unzips the catalogue and checks that it is well-formed XML. */
static inline char *
read_catalogue (const char *path)
{
  g_autoptr(GError) error = NULL;
  g_autoptr(GFile) file = g_file_new_for_path (path);
  g_autoptr(GFileInputStream) in = g_file_read (file, NULL, &error);
  g_assert_no_error (error);
  g_autoptr(GZlibDecompressor) gz = g_zlib_decompressor_new (G_ZLIB_COMPRESSOR_FORMAT_GZIP);
  g_autoptr(GInputStream) plain = g_converter_input_stream_new (G_INPUT_STREAM (in), G_CONVERTER (gz));
  g_autoptr(GString) text = g_string_new (NULL);
  char buf[4096];
  gssize n;

  while ((n = g_input_stream_read (plain, buf, sizeof buf, NULL, &error)) > 0)
    g_string_append_len (text, buf, n);
  g_assert_no_error (error);

  GMarkupParser parser = { 0 };
  g_autoptr(GMarkupParseContext) ctx = g_markup_parse_context_new (&parser, 0, NULL, NULL);
  g_assert_true (g_markup_parse_context_parse (ctx, text->str, text->len, &error));
  g_assert_no_error (error);
  g_assert_true (g_markup_parse_context_end_parse (ctx, &error));
  g_assert_no_error (error);
  return g_string_free (g_steal_pointer (&text), FALSE);
}

/* The <component> of one id, or NULL. */
static inline char *
component_of (const char *xml, const char *id)
{
  g_autofree char *needle = g_strdup_printf ("<id>%s</id>", id);
  const char *at = strstr (xml, needle);
  if (at == NULL)
    return NULL;
  const char *start = g_strrstr_len (xml, at - xml, "<component ");
  const char *end = strstr (at, "</component>");
  g_assert_nonnull (start);
  g_assert_nonnull (end);
  return g_strndup (start, end + strlen ("</component>") - start);
}

static inline void
assert_has (const char *haystack, const char *needle)
{
  if (strstr (haystack, needle) == NULL)
    g_error ("expected \"%s\" in:\n%s", needle, haystack);
}

static inline void
assert_lacks (const char *haystack, const char *needle)
{
  if (strstr (haystack, needle) != NULL)
    g_error ("unexpected \"%s\" in:\n%s", needle, haystack);
}

static inline char *
convert_small (const char *dir, const char *const *extra)
{
  g_autofree char *index = data_path ("index-small.json");
  g_autofree char *out = g_build_filename (dir, "out.xml.gz", NULL);
  g_autofree char *err = NULL;

  g_assert_cmpint (run_convert (index, out, extra, &err), ==, 0);
  g_assert_cmpstr (err, ==, "");
  return read_catalogue (out);
}

static inline char *
convert_inline (const char *json, const char *id)
{
  g_autofree char *dir = make_scratch_dir ();
  g_autofree char *index = g_build_filename (dir, "index.json", NULL);
  g_autofree char *out = g_build_filename (dir, "out.xml.gz", NULL);
  g_autofree char *err = NULL;

  g_assert_true (g_file_set_contents (index, json, -1, NULL));
  g_assert_cmpint (run_convert (index, out, NULL, &err), ==, 0);
  g_autofree char *xml = read_catalogue (out);
  char *c = component_of (xml, id);
  g_unlink (index);
  g_unlink (out);
  g_rmdir (dir);
  return c;
}

