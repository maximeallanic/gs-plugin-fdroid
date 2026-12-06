/* Anti-features: OARS rating and description. No GNOME Software process: see
 * state-env.h. */
#include "state-env.h"

/* ---- anti-features ------------------------------------------------------ */

static void
test_nsfw_maps_to_oars (void)
{
  g_autofree char *a = component (ID, 2, "2.0", DIARY_SHA256, "", "NSFW;Ads;NonFreeNet", "A");
  g_autofree char *none = component ("org.example.plain", 1, "1.0", DIARY_SHA256, "", "NonFreeNet", "A");
  g_autoptr(XbSilo) silo = build_silo (a, none);
  g_autoptr(GsApp) app = refine (silo, NULL, GS_PLUGIN_REFINE_REQUIRE_FLAGS_VERSION);
  g_autoptr(AsContentRating) rating = gs_app_dup_content_rating (app);
  g_autoptr(GsApp) plain = gs_app_new ("org.example.plain");
  g_autoptr(GError) error = NULL;

  g_assert_nonnull (rating);
  g_assert_cmpint (as_content_rating_get_value (rating, "sex-nudity"), ==, AS_CONTENT_RATING_VALUE_INTENSE);
  g_assert_cmpint (as_content_rating_get_value (rating, "money-advertising"), ==, AS_CONTENT_RATING_VALUE_MODERATE);
  /* only attributes that mean the same thing */
  g_assert_cmpint (as_content_rating_get_value (rating, "social-info"), <=, AS_CONTENT_RATING_VALUE_NONE);
  /* NonFreeNet has no OARS equivalent: no rating invented, nothing hidden */
  g_assert_true (gs_fdroid_refine_app (NULL, plain, GS_PLUGIN_REFINE_REQUIRE_FLAGS_VERSION, silo, "",
                                       AS_COMPONENT_SCOPE_USER, NULL, NULL, &error));
  g_assert_no_error (error);
  g_assert_null (gs_app_dup_content_rating (plain));
  g_assert_false (gs_app_has_quirk (plain, GS_APP_QUIRK_PARENTAL_FILTER));
  g_assert_false (gs_app_has_quirk (plain, GS_APP_QUIRK_HIDE_EVERYWHERE));
}

static void
test_anti_features_in_description (void)
{
  g_autofree char *a = component (ID, 2, "2.0", DIARY_SHA256, "", "Ads;NonFreeNet", "A");
  g_autoptr(XbSilo) silo = build_silo (a, NULL);
  g_autoptr(GsApp) app = refine (silo, NULL, GS_PLUGIN_REFINE_REQUIRE_FLAGS_DESCRIPTION);
  g_autoptr(GError) error = NULL;
  g_autofree char *first = NULL;

  g_assert_nonnull (strstr (gs_app_get_description (app), "Does things."));
  g_assert_nonnull (strstr (gs_app_get_description (app), "Contains advertising"));
  g_assert_nonnull (strstr (gs_app_get_description (app), "Promotes or depends on non-free network services"));
  first = g_strdup (gs_app_get_description (app));
  /* refining again does not repeat the section */
  g_assert_true (gs_fdroid_refine_app (NULL, app, GS_PLUGIN_REFINE_REQUIRE_FLAGS_DESCRIPTION, silo, "",
                                       AS_COMPONENT_SCOPE_USER, NULL, NULL, &error));
  g_assert_no_error (error);
  g_assert_cmpstr (gs_app_get_description (app), ==, first);
}

/* The repository's texts, as the converter writes them. */
static char *
with_texts (void)
{
  g_autofree char *plain = component (ID, 2, "2.0", DIARY_SHA256, "", "Ads;NonFreeNet", "A");
  const char *texts =
    "<fdroid-anti-feature id=\"Ads\"><name>Ads</name><name xml:lang=\"ja\">\xe5\xba\x83\xe5\x91\x8a &amp; &lt;b&gt;</name>"
    "<reason>Shows banners</reason><reason xml:lang=\"ja\">\xe3\x83\x90\xe3\x83\x8a\xe3\x83\xbc</reason></fdroid-anti-feature>";
  const char *at = strstr (plain, "<custom>");

  g_assert_nonnull (at);
  return g_strdup_printf ("%.*s%s%s", (int) (at - plain), plain, texts, at);
}

static void
test_localized_text (void)
{
  g_autofree char *a = with_texts ();
  g_autoptr(XbSilo) ja = build_silo_for (a, NULL, "ja");
  g_autoptr(XbSilo) unknown = build_silo_for (a, NULL, "sw");
  g_autoptr(GsApp) app_ja = refine (ja, NULL, GS_PLUGIN_REFINE_REQUIRE_FLAGS_DESCRIPTION);
  g_autoptr(GsApp) app_sw = refine (unknown, NULL, GS_PLUGIN_REFINE_REQUIRE_FLAGS_DESCRIPTION);
  const char *d;

  /* the user's locale gets the repository's text, escaped for markup */
  d = gs_app_get_description (app_ja);
  g_assert_nonnull (strstr (d, "\xe5\xba\x83\xe5\x91\x8a &amp; &lt;b&gt;: \xe3\x83\x90\xe3\x83\x8a\xe3\x83\xbc"));
  g_assert_null (strstr (d, "Shows banners"));
  /* an anti-feature the repository does not describe falls back to the plugin's label */
  g_assert_nonnull (strstr (d, "Promotes or depends on non-free network services"));
  /* a locale the repository has no text for gets the untagged default */
  d = gs_app_get_description (app_sw);
  g_assert_nonnull (strstr (d, "Ads: Shows banners"));
  g_assert_null (strstr (d, "\xe5\xba\x83"));
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/antifeatures/nsfw_maps_to_oars", test_nsfw_maps_to_oars);
  g_test_add_func ("/antifeatures/in_description", test_anti_features_in_description);
  g_test_add_func ("/antifeatures/localized_text", test_localized_text);
  return g_test_run ();
}
