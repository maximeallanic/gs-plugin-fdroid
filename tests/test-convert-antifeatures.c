/* The repository's localized anti-feature text reaches the catalogue, every locale. */
#include "convert-env.h"

static void
test_anti_feature_texts_keep_every_locale (void)
{
  g_autofree char *c = convert_inline (
    "{\"repo\":{\"antiFeatures\":{"
    "\"Ads\":{\"name\":{\"en-US\":\"Ads\",\"ja\":\"\\u5e83\\u544a <&>\",\"ar\":\"\\u0625\\u0639\\u0644\\u0627\\u0646\\u0627\\u062a\"},"
    "\"description\":{\"en-US\":\"Contains advertising\",\"ja\":\"\\u5e83\\u544a\\u3092\\u8868\\u793a\"}}}},"
    "\"packages\":{\"a.b\":{\"metadata\":{\"name\":{\"en-US\":\"A\"}},"
    "\"versions\":{\"h\":{\"added\":5000,\"file\":{\"name\":\"/a.apk\",\"sha256\":\"AB\",\"size\":1},"
    "\"antiFeatures\":{\"Ads\":{},\"NonFreeNet\":{\"en-US\":\"Calls home\",\"ja\":\"\\u901a\\u4fe1\"}},"
    "\"manifest\":{\"versionCode\":3,\"versionName\":\"1\",\"nativecode\":[\"x86_64\"]}}}}}}", "a.b");

  g_assert_nonnull (c);
  /* untagged default, then every locale, escaped */
  assert_has (c, "<fdroid-anti-feature id=\"Ads\"><name>Ads</name>");
  assert_has (c, "<name xml:lang=\"ar\">\xd8\xa5\xd8\xb9\xd9\x84\xd8\xa7\xd9\x86\xd8\xa7\xd8\xaa</name>");
  assert_has (c, "<name xml:lang=\"ja\">\xe5\xba\x83\xe5\x91\x8a &lt;&amp;&gt;</name>");
  assert_has (c, "<description>Contains advertising</description>");
  assert_has (c, "<description xml:lang=\"ja\">\xe5\xba\x83\xe5\x91\x8a\xe3\x82\x92\xe8\xa1\xa8\xe7\xa4\xba</description>");
  /* the version's own reason, in every locale, even when the repository says nothing about it */
  assert_has (c, "<fdroid-anti-feature id=\"NonFreeNet\"><reason>Calls home</reason>");
  assert_has (c, "<reason xml:lang=\"ja\">\xe9\x80\x9a\xe4\xbf\xa1</reason>");
  /* the plain list is unchanged */
  assert_has (c, "<value key=\"fdroid::anti-features\">Ads;NonFreeNet</value>");
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/convert/anti-feature-texts", test_anti_feature_texts_keep_every_locale);
  return g_test_run ();
}
