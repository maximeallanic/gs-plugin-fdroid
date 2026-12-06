#include <appstream.h>
#include <glib/gi18n.h>

#include "fdroid-antifeatures.h"
#include "gs-fdroid-antifeatures.h"

static void
apply_oars (GsApp *app, char **names)
{
  g_autoptr(AsContentRating) rating = gs_app_dup_content_rating (app);
  gboolean changed = FALSE;

  for (guint i = 0; names[i] != NULL; i++)
    {
      const char *id;
      const char *value_name;
      AsContentRatingValue value;

      if (!fdroid_antifeature_oars (names[i], &id, &value_name))
        continue;
      if (rating == NULL)
        {
          rating = as_content_rating_new ();
          as_content_rating_set_kind (rating, "oars-1.1");
        }
      value = as_content_rating_value_from_string (value_name);
      /* only ever raise what the catalogue already says */
      if (as_content_rating_get_value (rating, id) < value)
        {
          as_content_rating_add_attribute (rating, id, value);
          changed = TRUE;
        }
    }
  if (changed)
    gs_app_set_content_rating (app, rating);
}

/* The <fdroid-anti-feature id="@name"> of @component, or NULL. */
static XbNode *
find_texts (XbNode *component, const char *name)
{
  g_autoptr(GPtrArray) children = xb_node_query (component, "fdroid-anti-feature", 0, NULL);

  for (guint i = 0; children != NULL && i < children->len; i++)
    {
      XbNode *child = g_ptr_array_index (children, i);

      if (g_strcmp0 (xb_node_get_attr (child, "id"), name) == 0)
        return g_object_ref (child);
    }
  return NULL;
}

static const char *
non_empty (const char *s)
{
  return s != NULL && s[0] != '\0' ? s : NULL;
}

char *
gs_fdroid_antifeature_markup (XbNode *component, const char *name)
{
  g_autoptr(XbNode) texts = find_texts (component, name);
  const char *title = texts != NULL ? non_empty (xb_node_query_text (texts, "name", NULL)) : NULL;
  const char *detail = NULL;
  g_autofree char *title_markup = NULL;

  if (texts != NULL)
    {
      detail = non_empty (xb_node_query_text (texts, "reason", NULL));
      if (detail == NULL)
        detail = non_empty (xb_node_query_text (texts, "description", NULL));
    }
  title_markup = g_markup_escape_text (title != NULL ? title : fdroid_antifeature_label (name), -1);
  if (detail == NULL)
    return g_steal_pointer (&title_markup);
  {
    g_autofree char *detail_markup = g_markup_escape_text (detail, -1);

    return g_strdup_printf ("%s: %s", title_markup, detail_markup);
  }
}

static void
append_to_description (GsApp *app, XbNode *component, char **names)
{
  const char *description = gs_app_get_description (app);
  g_autoptr(GString) text = g_string_new (description != NULL ? description : "");
  g_autoptr(GString) section = g_string_new (NULL);

  g_string_append (section, _("Anti-features:"));
  for (guint i = 0; names[i] != NULL; i++)
    {
      g_autofree char *line = gs_fdroid_antifeature_markup (component, names[i]);

      g_string_append_printf (section, "\n• %s", line);
    }
  /* a second refine of the same app must not repeat the section */
  if (g_str_has_suffix (text->str, section->str))
    return;
  if (text->len > 0)
    g_string_append (text, "\n\n");
  g_string_append (text, section->str);
  gs_app_set_description (app, GS_APP_QUALITY_HIGHEST, text->str);
}

void
gs_fdroid_antifeatures_apply (GsApp *app, XbNode *component, GsPluginRefineRequireFlags require_flags)
{
  const char *value = xb_node_query_text (component, "custom/value[@key='fdroid::anti-features']", NULL);
  g_auto(GStrv) names = g_strsplit (value != NULL ? value : "", ";", -1);
  guint n = 0;

  /* "" splits into one empty string */
  for (guint i = 0; names[i] != NULL; i++)
    {
      if (names[i][0] == '\0')
        g_free (names[i]);
      else
        names[n++] = names[i];
    }
  names[n] = NULL;
  if (n == 0)
    return;
  apply_oars (app, names);
  if ((require_flags & GS_PLUGIN_REFINE_REQUIRE_FLAGS_DESCRIPTION) != 0)
    append_to_description (app, component, names);
}
