/* Installed state, updates and the consent an update may need. */

#include <glib/gi18n.h>
#include <string.h>

#include "gs-fdroid-antifeatures.h"
#include "fdroid-update.h"
#include "gs-fdroid-installed.h"

typedef struct {
  const char *suffix;               /* after "android.permission." */
  GsAppPermissionsFlags flags;
} PermissionMapping;

/*
 * GNOME Software describes sandbox permissions, Android permissions are
 * runtime grants: only those that mean the same thing are mapped.
 *  network                         NETWORK
 *  camera, bluetooth, NFC, USB,
 *  location (GPS receiver)         DEVICES
 *  microphone                      AUDIO_DEVICES
 *  shared storage (photos, music,
 *  documents) read / write         HOME_READ / HOME_FULL
 *  all files access                FILESYSTEM_FULL
 *  draw over other apps            SCREEN
 * Contacts, calendar, SMS, call log and phone state have no GNOME Software
 * counterpart: they only appear in the update description.
 */
static const PermissionMapping permission_map[] = {
  { "INTERNET", GS_APP_PERMISSIONS_FLAGS_NETWORK },
  { "ACCESS_NETWORK_STATE", GS_APP_PERMISSIONS_FLAGS_NETWORK },
  { "ACCESS_WIFI_STATE", GS_APP_PERMISSIONS_FLAGS_NETWORK },
  { "CHANGE_NETWORK_STATE", GS_APP_PERMISSIONS_FLAGS_NETWORK },
  { "CAMERA", GS_APP_PERMISSIONS_FLAGS_DEVICES },
  { "BLUETOOTH", GS_APP_PERMISSIONS_FLAGS_DEVICES },
  { "BLUETOOTH_ADMIN", GS_APP_PERMISSIONS_FLAGS_DEVICES },
  { "BLUETOOTH_SCAN", GS_APP_PERMISSIONS_FLAGS_DEVICES },
  { "BLUETOOTH_CONNECT", GS_APP_PERMISSIONS_FLAGS_DEVICES },
  { "BLUETOOTH_ADVERTISE", GS_APP_PERMISSIONS_FLAGS_DEVICES },
  { "NFC", GS_APP_PERMISSIONS_FLAGS_DEVICES },
  { "ACCESS_FINE_LOCATION", GS_APP_PERMISSIONS_FLAGS_DEVICES },
  { "ACCESS_COARSE_LOCATION", GS_APP_PERMISSIONS_FLAGS_DEVICES },
  { "ACCESS_BACKGROUND_LOCATION", GS_APP_PERMISSIONS_FLAGS_DEVICES },
  { "RECORD_AUDIO", GS_APP_PERMISSIONS_FLAGS_AUDIO_DEVICES },
  { "READ_EXTERNAL_STORAGE", GS_APP_PERMISSIONS_FLAGS_HOME_READ },
  { "READ_MEDIA_IMAGES", GS_APP_PERMISSIONS_FLAGS_HOME_READ },
  { "READ_MEDIA_VIDEO", GS_APP_PERMISSIONS_FLAGS_HOME_READ },
  { "READ_MEDIA_AUDIO", GS_APP_PERMISSIONS_FLAGS_HOME_READ },
  { "WRITE_EXTERNAL_STORAGE", GS_APP_PERMISSIONS_FLAGS_HOME_FULL },
  { "MANAGE_EXTERNAL_STORAGE", GS_APP_PERMISSIONS_FLAGS_FILESYSTEM_FULL },
  { "SYSTEM_ALERT_WINDOW", GS_APP_PERMISSIONS_FLAGS_SCREEN },
};

GsAppPermissionsFlags
gs_fdroid_android_permission_flags (const char *permission)
{
  const char *suffix = g_str_has_prefix (permission, "android.permission.")
                         ? permission + strlen ("android.permission.") : NULL;

  for (gsize i = 0; suffix != NULL && i < G_N_ELEMENTS (permission_map); i++)
    if (g_str_equal (permission_map[i].suffix, suffix))
      return permission_map[i].flags;
  return GS_APP_PERMISSIONS_FLAGS_NONE;
}

/* An <id> whose value is empty makes g_strsplit return one empty string. */
static void
drop_empty (char **list)
{
  guint out = 0;

  for (guint i = 0; list[i] != NULL; i++)
    {
      if (list[i][0] == '\0')
        g_free (list[i]);
      else
        list[out++] = list[i];
    }
  list[out] = NULL;
}

char **
gs_fdroid_component_list (XbNode *component, const char *key)
{
  g_autofree char *xpath = g_strdup_printf ("custom/value[@key='%s']", key);
  const char *text = xb_node_query_text (component, xpath, NULL);
  char **list = g_strsplit (text != NULL ? text : "", ";", -1);

  drop_empty (list);
  return list;
}

typedef struct {
  XbNode *component;                /* (owned) */
  gint64 version_code;
  char **added_permissions;
  char **added_anti_features;
} Candidate;

static void
candidate_clear (Candidate *c)
{
  g_clear_object (&c->component);
  g_clear_pointer (&c->added_permissions, g_strfreev);
  g_clear_pointer (&c->added_anti_features, g_strfreev);
}
G_DEFINE_AUTO_CLEANUP_CLEAR_FUNC (Candidate, candidate_clear)

/* Whether @component is an update for @installed; fills @out when it is. */
static gboolean
evaluate_component (const FdroidInstalled *installed, XbNode *component, Candidate *out)
{
  g_autoptr(XbNode) components = xb_node_get_parent (component);
  g_auto(GStrv) signers = gs_fdroid_component_list (component, "fdroid::signer");
  g_auto(GStrv) permissions = gs_fdroid_component_list (component, "fdroid::permissions");
  g_auto(GStrv) anti_features = gs_fdroid_component_list (component, "fdroid::anti-features");
  const char *code_text = xb_node_query_text (component, "custom/value[@key='fdroid::version-code']", NULL);
  FdroidOffer offer = { 0 };
  char **added_permissions = NULL;
  char **added_anti_features = NULL;

  offer.repo = components != NULL ? xb_node_get_attr (components, "origin") : NULL;
  offer.signers = (const char *const *) signers;
  offer.permissions = (const char *const *) permissions;
  offer.anti_features = (const char *const *) anti_features;
  if (code_text == NULL || !g_ascii_string_to_signed (code_text, 10, 1, G_MAXINT64, &offer.version_code, NULL))
    {
      g_debug ("%s: catalogue entry without a valid fdroid::version-code", installed->package);
      return FALSE;
    }
  if (fdroid_update_evaluate (installed, &offer, &added_permissions, &added_anti_features) !=
      FDROID_UPDATE_AVAILABLE)
    return FALSE;
  out->component = g_object_ref (component);
  out->version_code = offer.version_code;
  out->added_permissions = added_permissions;
  out->added_anti_features = added_anti_features;
  return TRUE;
}

/* The highest update among every catalogue entry with this id. */
static gboolean
find_update (XbSilo *silo, const FdroidInstalled *installed, Candidate *best, GError **error)
{
  g_autoptr(XbQuery) query = xb_query_new (silo, "components/component/id[text()=?]", error);
  g_auto(XbQueryContext) context = XB_QUERY_CONTEXT_INIT ();
  g_autoptr(GPtrArray) ids = NULL;
  g_autoptr(GError) local = NULL;

  if (query == NULL)
    return FALSE;
  xb_value_bindings_bind_str (xb_query_context_get_bindings (&context), 0, installed->package, NULL);
  ids = xb_silo_query_with_context (silo, query, &context, &local);
  if (ids == NULL)
    {
      if (g_error_matches (local, G_IO_ERROR, G_IO_ERROR_NOT_FOUND))
        return TRUE;
      g_propagate_error (error, g_steal_pointer (&local));
      return FALSE;
    }
  for (guint i = 0; i < ids->len; i++)
    {
      g_autoptr(XbNode) component = xb_node_get_parent (g_ptr_array_index (ids, i));
      g_auto(Candidate) candidate = { 0 };

      if (component == NULL || !evaluate_component (installed, component, &candidate))
        continue;
      if (best->component == NULL || candidate.version_code > best->version_code)
        {
          candidate_clear (best);
          *best = candidate;
          memset (&candidate, 0, sizeof candidate);
        }
    }
  return TRUE;
}

static void
append_list (GString *markup, const char *heading, char **names, XbNode *anti_feature_component)
{
  if (names == NULL || names[0] == NULL)
    return;
  if (markup->len > 0)
    g_string_append (markup, "\n");
  g_string_append_printf (markup, "<b>%s</b>", heading);
  for (guint i = 0; names[i] != NULL; i++)
    {
      g_autofree char *line = anti_feature_component != NULL
                                ? gs_fdroid_antifeature_markup (anti_feature_component, names[i])
                                : g_markup_escape_text (names[i], -1);

      g_string_append_printf (markup, "\n• %s", line);
    }
}

static GsAppPermissions *
permissions_for (char **names)
{
  GsAppPermissions *permissions = gs_app_permissions_new ();

  for (guint i = 0; names != NULL && names[i] != NULL; i++)
    gs_app_permissions_add_flag (permissions, gs_fdroid_android_permission_flags (names[i]));
  return permissions;
}

static void
apply_update (GsApp *app, const Candidate *update)
{
  g_autoptr(GString) markup = g_string_new (NULL);
  g_autoptr(GsAppPermissions) permissions = permissions_for (update->added_permissions);
  const char *version = xb_node_query_attr (update->component, "releases/release", "version", NULL);
  gboolean consent = update->added_permissions[0] != NULL || update->added_anti_features[0] != NULL;

  gs_app_set_state (app, GS_APP_STATE_UPDATABLE_LIVE);
  if (version != NULL)
    gs_app_set_update_version (app, version);
  gs_app_permissions_seal (permissions);
  gs_app_set_update_permissions (app, permissions);
  append_list (markup, _("New permissions in this update:"), update->added_permissions, NULL);
  append_list (markup, _("New anti-features in this update:"), update->added_anti_features, update->component);
  gs_app_set_update_details_markup (app, markup->len > 0 ? markup->str : NULL);
  /* Never applied silently: GNOME Software skips automatic updates for it. */
  if (consent)
    gs_app_add_quirk (app, GS_APP_QUIRK_NEW_PERMISSIONS);
  else
    gs_app_remove_quirk (app, GS_APP_QUIRK_NEW_PERMISSIONS);
}

gboolean
gs_fdroid_installed_apply (GsApp *app, XbSilo *silo, const FdroidInstalled *installed, GError **error)
{
  g_auto(Candidate) best = { 0 };

  gs_app_set_state (app, GS_APP_STATE_INSTALLED);
  if (installed->version != NULL)
    gs_app_set_version (app, installed->version);
  /* put into ATL by hand: installed, never updated */
  if (g_str_equal (installed->repo, FDROID_REPO_LOCAL))
    {
      gs_app_remove_quirk (app, GS_APP_QUIRK_NEW_PERMISSIONS);
      return TRUE;
    }
  if (!find_update (silo, installed, &best, error))
    return FALSE;
  if (best.component != NULL)
    apply_update (app, &best);
  else
    gs_app_remove_quirk (app, GS_APP_QUIRK_NEW_PERMISSIONS);
  return TRUE;
}
