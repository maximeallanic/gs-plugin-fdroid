#include <glib/gi18n.h>
#include <string.h>

#include "fdroid-antifeatures.h"

typedef struct {
  const char *name;
  const char *label;       /* msgid */
  const char *oars_id;     /* NULL: no OARS equivalent, see the table in the header */
  const char *oars_value;
} AntiFeature;

/* The anti-features fdroidserver documents (docs: "Anti-Features"). */
static const AntiFeature anti_features[] = {
  { "Ads", N_("Contains advertising"), "money-advertising", "moderate" },
  { "Tracking", N_("Tracks and reports your activity"), "social-info", "moderate" },
  { "NonFreeNet", N_("Promotes or depends on non-free network services"), NULL, NULL },
  { "NonFreeAdd", N_("Promotes non-free add-ons"), NULL, NULL },
  { "NonFreeDep", N_("Depends on non-free apps"), NULL, NULL },
  { "NonFreeAssets", N_("Contains non-free assets"), NULL, NULL },
  { "UpstreamNonFree", N_("The upstream source code is not entirely free software"), NULL, NULL },
  { "NoSourceSince", N_("The source code is no longer available, so there will be no more updates"), NULL, NULL },
  { "KnownVuln", N_("Has a known security vulnerability"), NULL, NULL },
  { "DisabledAlgorithm", N_("Signed with an insecure algorithm"), NULL, NULL },
  { "ApplicationDebuggable", N_("Can be debugged, which weakens its security"), NULL, NULL },
  { "NSFW", N_("Contains content that is not suitable for all audiences"), "sex-nudity", "intense" },
};

static const AntiFeature *
lookup (const char *name)
{
  for (gsize i = 0; i < G_N_ELEMENTS (anti_features); i++)
    if (g_str_equal (anti_features[i].name, name))
      return &anti_features[i];
  return NULL;
}

const char *
fdroid_antifeature_label (const char *name)
{
  const AntiFeature *af = lookup (name);

  return af != NULL ? _(af->label) : name;
}

gboolean
fdroid_antifeature_oars (const char *name, const char **attribute_id, const char **value)
{
  const AntiFeature *af = lookup (name);

  if (af == NULL || af->oars_id == NULL)
    return FALSE;
  *attribute_id = af->oars_id;
  *value = af->oars_value;
  return TRUE;
}
