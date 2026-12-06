#include <appstream.h>
#include <glib/gi18n.h>

#include "gs-fdroid-create.h"
#include "gs-fdroid-search.h"

typedef struct {
  guint16 weight;
  XbQuery *query; /* (owned) */
} WeightedQuery;

static void
weighted_query_free (WeightedQuery *wq)
{
  g_object_unref (wq->query);
  g_free (wq);
}

/* The queries of gs_appstream_search () that mean something for this catalogue. */
static GPtrArray *
build_queries (XbSilo *silo)
{
  const guint16 name_weight = as_utils_get_tag_search_weight ("name");
  const guint16 id_weight = as_utils_get_tag_search_weight ("id");
  const struct { guint16 weight; const char *xpath; } defs[] = {
    { as_utils_get_tag_search_weight ("summary"), "summary[text()~=stem(?)]" },
    { name_weight, "name[text()~=stem(?)]" },
    { name_weight / 2, "name[contains(text(),stem(?))]" },
    { as_utils_get_tag_search_weight ("keyword"), "keywords/keyword[text()~=stem(?)]" },
    { id_weight, "id[text()~=stem(?)]" },
    { id_weight, "launchable[text()~=stem(?)]" },
    { as_utils_get_tag_search_weight ("origin"), "../components[@origin~=stem(?)]" },
  };
  GPtrArray *queries = g_ptr_array_new_with_free_func ((GDestroyNotify) weighted_query_free);

  for (gsize i = 0; i < G_N_ELEMENTS (defs); i++)
    {
      g_autoptr(GError) error = NULL;
      g_autoptr(XbQuery) query = xb_query_new (silo, defs[i].xpath, &error);
      WeightedQuery *wq;

      if (query == NULL)
        {
          g_debug ("ignoring search query: %s", error->message);
          continue;
        }
      wq = g_new0 (WeightedQuery, 1);
      wq->weight = defs[i].weight;
      wq->query = g_steal_pointer (&query);
      g_ptr_array_add (queries, wq);
    }
  return queries;
}

static guint16
match_one (GPtrArray *queries, XbNode *component, const char *keyword)
{
  guint16 match = 0;

  for (guint i = 0; i < queries->len; i++)
    {
      WeightedQuery *wq = g_ptr_array_index (queries, i);
      g_auto(XbQueryContext) context = XB_QUERY_CONTEXT_INIT ();
      g_autoptr(GPtrArray) found = NULL;

      xb_value_bindings_bind_str (xb_query_context_get_bindings (&context), 0, keyword, NULL);
      found = xb_node_query_with_context (component, wq->query, &context, NULL);
      if (found != NULL)
        match |= wq->weight;
    }
  return match;
}

/* Every keyword must match; 0 when one does not. */
static guint16
match_all (GPtrArray *queries, XbNode *component, const char *const *keywords)
{
  guint16 sum = 0;

  for (guint i = 0; keywords[i] != NULL; i++)
    {
      guint16 m = match_one (queries, component, keywords[i]);

      if (m == 0)
        return 0;
      sum |= m;
    }
  return sum;
}

/* The catalogue lists repositories in the order of the configuration, F-Droid first. A package that an
 * earlier repository already gave to this list is not offered again by a later one: the same app twice in
 * a result is noise, and the repository the user trusts most wins. Installing from the other one stays
 * possible by its address, and an installed app is listed from the repository that installed it. */
static gboolean
offered_before (GHashTable *offered, XbNode *component)
{
  const char *id = xb_node_query_text (component, "id", NULL);

  return id != NULL && !g_hash_table_add (offered, g_strdup (id));
}

gboolean
gs_fdroid_search (GsPlugin *plugin, XbSilo *silo, const char *const *keywords, GsAppList *list,
                  GCancellable *cancellable, GError **error)
{
  g_autoptr(GPtrArray) queries = build_queries (silo);
  g_autoptr(GPtrArray) components = NULL;
  g_autoptr(GError) local = NULL;
  const guint16 id_weight = as_utils_get_tag_search_weight ("id");
  g_autoptr(GHashTable) offered = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);

  components = xb_silo_query (silo, "components/component", 0, &local);
  if (components == NULL)
    {
      if (g_error_matches (local, G_IO_ERROR, G_IO_ERROR_NOT_FOUND))
        return TRUE;
      g_propagate_error (error, g_steal_pointer (&local));
      return FALSE;
    }
  for (guint i = 0; i < components->len; i++)
    {
      XbNode *component = g_ptr_array_index (components, i);
      guint16 match = match_all (queries, component, keywords);
      g_autoptr(GsApp) app = NULL;

      if (match != 0 && !offered_before (offered, component))
        {
          app = gs_fdroid_create_app (plugin, silo, component, error);
          if (app == NULL)
            return FALSE;
          /* the id token is not visible to the user: leave it out of the ordering, as GNOME Software does */
          gs_app_set_match_value (app, match & (~id_weight));
          gs_app_list_add (list, app);
        }
      if (g_cancellable_set_error_if_cancelled (cancellable, error))
        return FALSE;
    }
  return TRUE;
}

gboolean
gs_fdroid_add_category_apps (GsPlugin *plugin, XbSilo *silo, GsCategory *category, GsAppList *list,
                             GCancellable *cancellable, GError **error)
{
  GPtrArray *groups = gs_category_get_desktop_groups (category);
  g_autoptr(GHashTable) offered = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);

  for (guint j = 0; j < groups->len; j++)
    {
      g_auto(GStrv) split = g_strsplit (g_ptr_array_index (groups, j), "::", -1);
      g_autoptr(GPtrArray) components = NULL;
      g_autoptr(GError) local = NULL;
      g_autoptr(XbQuery) query = NULL;
      g_auto(XbQueryContext) context = XB_QUERY_CONTEXT_INIT ();
      guint n = g_strv_length (split);

      /* the category names are bound, never spliced into the query */
      if (n == 1)
        query = xb_query_new (silo, "components/component[not(@merge)]/categories/category[text()=?]/../..", error);
      else if (n == 2)
        query = xb_query_new (silo, "components/component[not(@merge)]/categories/category[text()=?]/../"
                                    "category[text()=?]/../..", error);
      else
        continue;
      if (query == NULL)
        return FALSE;
      for (guint k = 0; k < n; k++)
        xb_value_bindings_bind_str (xb_query_context_get_bindings (&context), k, split[k], NULL);
      components = xb_silo_query_with_context (silo, query, &context, &local);
      if (components == NULL)
        {
          if (g_error_matches (local, G_IO_ERROR, G_IO_ERROR_NOT_FOUND))
            continue;
          g_propagate_error (error, g_steal_pointer (&local));
          return FALSE;
        }
      for (guint i = 0; i < components->len; i++)
        {
          XbNode *component = g_ptr_array_index (components, i);
          g_autoptr(GsApp) app = NULL;

          if (offered_before (offered, component))
            continue;
          app = gs_fdroid_create_app (plugin, silo, component, error);
          if (app == NULL)
            return FALSE;
          gs_app_list_add (list, app);
          if (g_cancellable_set_error_if_cancelled (cancellable, error))
            return FALSE;
        }
    }
  return TRUE;
}
