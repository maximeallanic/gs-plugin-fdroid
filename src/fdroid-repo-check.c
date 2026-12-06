/* What a repository may be called and which repositories may coexist. */
#include "fdroid-repos.h"

#include <glib/gi18n-lib.h>
#include <string.h>

/* LRM, RLM, ALM, the embeddings and overrides, and the isolates. */
static gboolean
is_bidi_control (gunichar c)
{
  return c == 0x200E || c == 0x200F || c == 0x061C || (c >= 0x202A && c <= 0x202E) || (c >= 0x2066 && c <= 0x2069);
}

gboolean
fdroid_repo_name_is_valid (const char *name, GError **error)
{
  gboolean has_visible = FALSE;

  if (name == NULL || name[0] == '\0')
    {
      g_set_error_literal (error, FDROID_ERROR, FDROID_ERROR_INVALID_NAME, _("A repository needs a name"));
      return FALSE;
    }
  if (!g_utf8_validate (name, -1, NULL))
    {
      g_set_error_literal (error, FDROID_ERROR, FDROID_ERROR_INVALID_NAME,
                           _("The repository name is not valid text"));
      return FALSE;
    }
  if (g_utf8_strlen (name, -1) > FDROID_REPO_NAME_MAX_CHARS)
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_NAME,
                   _("The repository name is longer than %d characters"), FDROID_REPO_NAME_MAX_CHARS);
      return FALSE;
    }
  for (const char *p = name; *p != '\0'; p = g_utf8_next_char (p))
    {
      gunichar c = g_utf8_get_char (p);
      GUnicodeType type = g_unichar_type (c);

      /* General categories only: they say nothing about any language. */
      if (type == G_UNICODE_CONTROL || type == G_UNICODE_LINE_SEPARATOR || type == G_UNICODE_PARAGRAPH_SEPARATOR)
        {
          g_set_error_literal (error, FDROID_ERROR, FDROID_ERROR_INVALID_NAME,
                               _("The repository name contains a control or line separator character"));
          return FALSE;
        }
      /* Unassigned code points and the bidirectional controls can make a name
       * read as another one; ZWJ and ZWNJ, which Indic and Persian words need,
       * are not among them. */
      if (type == G_UNICODE_UNASSIGNED || is_bidi_control (c))
        {
          g_set_error_literal (error, FDROID_ERROR, FDROID_ERROR_INVALID_NAME,
                               _("The repository name contains an unassigned or text direction control character"));
          return FALSE;
        }
      if (!g_unichar_isspace (c))
        has_visible = TRUE;
    }
  if (g_unichar_isspace (g_utf8_get_char (name)) ||
      g_unichar_isspace (g_utf8_get_char (g_utf8_prev_char (name + strlen (name)))))
    {
      g_set_error_literal (error, FDROID_ERROR, FDROID_ERROR_INVALID_NAME,
                           _("The repository name cannot start or end with white space"));
      return FALSE;
    }
  if (!has_visible)
    {
      g_set_error_literal (error, FDROID_ERROR, FDROID_ERROR_INVALID_NAME,
                           _("The repository name has nothing but white space"));
      return FALSE;
    }
  if (g_str_equal (name, FDROID_REPO_NAME_LOCAL))
    {
      g_set_error (error, FDROID_ERROR, FDROID_ERROR_INVALID_NAME,
                   _("A repository cannot be named \"%s\": that name marks apps installed by hand"),
                   FDROID_REPO_NAME_LOCAL);
      return FALSE;
    }
  return TRUE;
}

gboolean
fdroid_fingerprint_is_valid (const char *s)
{
  if (s == NULL || strlen (s) != 64)
    return FALSE;
  for (const char *p = s; *p; p++)
    if (!g_ascii_isxdigit (*p))
      return FALSE;
  return TRUE;
}

FdroidRepo *
fdroid_repo_new (const char *name, const char *url, const char *fingerprint, GError **error)
{
  g_autofree char *clean_url = NULL;
  FdroidRepo *repo;
  gsize len;

  if (!fdroid_repo_name_is_valid (name, error))
    return NULL;
  if (url == NULL || !g_str_has_prefix (url, "https://") || url[strlen ("https://")] == '\0')
    {
      g_set_error_literal (error, FDROID_ERROR, FDROID_ERROR_INVALID_LINK,
                           _("A repository address must start with https://"));
      return NULL;
    }
  if (!fdroid_fingerprint_is_valid (fingerprint))
    {
      g_set_error_literal (error, FDROID_ERROR, FDROID_ERROR_INVALID_LINK,
                           _("Repository fingerprint must be 64 hexadecimal digits"));
      return NULL;
    }
  clean_url = g_strdup (url);
  len = strlen (clean_url);
  while (len > 0 && clean_url[len - 1] == '/')
    clean_url[--len] = '\0';

  repo = g_new0 (FdroidRepo, 1);
  repo->name = g_strdup (name);
  repo->url = g_steal_pointer (&clean_url);
  repo->fingerprint = g_ascii_strup (fingerprint, -1);
  repo->enabled = TRUE;
  repo->removable = TRUE;
  return repo;
}

FdroidRepo *
fdroid_repo_copy (const FdroidRepo *repo)
{
  FdroidRepo *copy = g_new0 (FdroidRepo, 1);

  copy->name = g_strdup (repo->name);
  copy->url = g_strdup (repo->url);
  copy->fingerprint = g_strdup (repo->fingerprint);
  copy->enabled = repo->enabled;
  copy->removable = repo->removable;
  copy->source_group = g_strdup (repo->source_group);
  return copy;
}

GPtrArray *
fdroid_repos_copy (GPtrArray *repos)
{
  GPtrArray *copy = g_ptr_array_new_with_free_func ((GDestroyNotify) fdroid_repo_free);

  for (guint i = 0; i < repos->len; i++)
    g_ptr_array_add (copy, fdroid_repo_copy (g_ptr_array_index (repos, i)));
  return copy;
}

/* scheme://host:port/path with the case-insensitive parts folded and no
 * trailing slash; the text itself when it does not parse. */
static char *
url_key (const char *url)
{
  g_autoptr(GUri) uri = g_uri_parse (url, G_URI_FLAGS_PARSE_RELAXED, NULL);
  g_autofree char *host = NULL;
  g_autofree char *path = NULL;
  gsize len;

  if (uri == NULL || g_uri_get_host (uri) == NULL)
    return g_strdup (url);
  host = g_ascii_strdown (g_uri_get_host (uri), -1);
  path = g_strdup (g_uri_get_path (uri));
  len = strlen (path);
  while (len > 0 && path[len - 1] == '/')
    path[--len] = '\0';
  return g_strdup_printf ("%s://%s:%d%s", g_uri_get_scheme (uri), host, g_uri_get_port (uri), path);
}

gboolean
fdroid_repo_urls_equal (const char *a, const char *b)
{
  g_autofree char *ka = url_key (a);
  g_autofree char *kb = url_key (b);

  return g_str_equal (ka, kb);
}

const FdroidRepo *
fdroid_repos_find_by_url (GPtrArray *repos, const char *url)
{
  for (guint i = 0; i < repos->len; i++)
    {
      const FdroidRepo *r = g_ptr_array_index (repos, i);

      if (fdroid_repo_urls_equal (r->url, url))
        return r;
    }
  return NULL;
}

const FdroidRepo *
fdroid_repos_find_conflict (GPtrArray *repos, const FdroidRepo *candidate)
{
  for (guint i = 0; i < repos->len; i++)
    {
      const FdroidRepo *r = g_ptr_array_index (repos, i);

      if (g_str_equal (r->name, candidate->name) || fdroid_repo_urls_equal (r->url, candidate->url))
        return r;
    }
  return NULL;
}
