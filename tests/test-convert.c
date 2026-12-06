#include <glib.h>
#include <glib/gstdio.h>
#include <gio/gio.h>
#include <json-glib/json-glib.h>
#include <string.h>
#include "fdroid-description.h"
#include "fdroid-index.h"
#include "convert-env.h"


static void
test_component_fields (void)
{
  g_autofree char *dir = make_scratch_dir ();
  g_autofree char *xml = convert_small (dir, NULL);
  g_autofree char *c = component_of (xml, X86_ID);

  g_assert_nonnull (c);
  assert_has (xml, "origin=\"F-Droid\"");
  assert_has (c, "<component type=\"desktop-application\">");
  assert_has (c, "<name>BLE Manager</name>");
  assert_has (c, "<name xml:lang=\"en_US\">BLE Manager</name>");
  assert_has (c, "<summary>Control your BLE devices easily. No libraries needed.</summary>");
  /* the description is AppStream paragraphs, the typographic apostrophe survives */
  assert_has (c, "<description><p>The BLE Manager app for Android simplifies managing your device\xe2\x80\x99s characteristics. No additional libraries");
  assert_lacks (c, "<description><p>The BLE Manager app for Android simplifies managing your device\xe2\x80\x99s characteristics.\n");
  assert_has (c, "<icon type=\"remote\">https://f-droid.org/repo/net.satka.bleManager/en-US/icon_cFAoXeFDmEFM-FGvB160j48fZ5Qdja92eFUm_eDaLPk=.png</icon>");
  assert_has (c, "<category>Network</category>");
  assert_has (c, "<category>Development</category>");
  assert_has (c, "<project_license>MIT</project_license>");
  assert_has (c, "<developer><name>Petr \xc5\xa0" "atka</name></developer>");
  assert_has (c, "<url type=\"homepage\">https://github.com/petrsatka/BLEManager</url>");
  assert_has (c, "<url type=\"vcs-browser\">https://github.com/petrsatka/BLEManager/tree/main/AndroidApp</url>");
  assert_has (c, "<url type=\"bugtracker\">https://github.com/petrsatka/BLEManager/issues</url>");
  assert_has (c, "<url type=\"donation\">https://www.paypal.com/donate/?hosted_button_id=CMFG2C4BNH9P2</url>");
  assert_has (c, "<screenshots><screenshot type=\"default\"><image type=\"source\">https://f-droid.org/repo/net.satka.bleManager/en-US/phoneScreenshots/1.png</image></screenshot><screenshot>");
  assert_has (c, "<release version=\"19\" timestamp=\"1741200751\"/>");
  assert_has (c, "<launchable type=\"desktop-id\">net.satka.bleManager.desktop</launchable>");
  assert_has (c, "<content_rating type=\"oars-1.1\"></content_rating>");
  assert_has (c, "<value key=\"fdroid::apk-url\">https://f-droid.org/repo/net.satka.bleManager_19.apk</value>");
  assert_has (c, "<value key=\"fdroid::apk-sha256\">5531f942dd583cadf7fad0ee90be616943f23592975e53f79bc6caf0704d98c9</value>");
  assert_has (c, "<value key=\"fdroid::apk-size\">4760445</value>");
  assert_has (c, "<value key=\"fdroid::version-code\">19</value>");
  assert_has (c, "<value key=\"fdroid::signer\">488cec96adfc0eb5b6af731c5e076e8ab39dac8c7a2b590063d11c71bb6b61f7</value>");
  assert_has (c, "<value key=\"fdroid::permissions\">android.permission.BLUETOOTH;android.permission.BLUETOOTH_SCAN;");
  assert_has (c, ";net.satka.bleManager.DYNAMIC_RECEIVER_NOT_EXPORTED_PERMISSION</value>");
  assert_has (c, "<value key=\"fdroid::anti-features\">NonFreeNet;Tracking</value>");
  assert_has (c, "<value key=\"fdroid::repo\">F-Droid</value>");
  g_rmdir (dir);
}

static void
test_arm_only_skipped (void)
{
  g_autofree char *dir = make_scratch_dir ();
  g_autofree char *xml = convert_small (dir, NULL);

  assert_lacks (xml, "<id>" ARM_ID "</id>");
  assert_has (xml, "<id>" X86_ID "</id>");
  g_rmdir (dir);
}

static void
test_no_native_kept (void)
{
  g_autofree char *dir = make_scratch_dir ();
  g_autofree char *xml = convert_small (dir, NULL);
  g_autofree char *c = component_of (xml, NONE_ID);

  g_assert_nonnull (c);
  assert_has (c, "<value key=\"fdroid::apk-url\">https://f-droid.org/repo/org.basic.lg_3.apk</value>");
  assert_has (c, "<value key=\"fdroid::anti-features\"></value>");
  g_rmdir (dir);
}

static void
test_component_locale_fallback (void)
{
  g_autofree char *dir = make_scratch_dir ();
  g_autofree char *xml = convert_small (dir, NULL);
  g_autofree char *c = component_of (xml, PARTIAL_ID);

  g_assert_nonnull (c);
  /* names: three locales, all kept, untagged default first */
  assert_has (c, "<name>Bhagavad Gita</name><name xml:lang=\"de\">Bhagavad Gita</name>");
  assert_has (c, "<name xml:lang=\"en\">Bhagavad Gita</name>");
  assert_has (c, "<name xml:lang=\"en_US\">Bhagavad Gita</name>");
  /* descriptions: only de and en exist; both kept, the untagged default is a
   * description in a language the component really has */
  assert_has (c, "<description><p>Bhagavad Gita, also known as the Gita");
  assert_has (c, "<description xml:lang=\"de\"><p>Die Bhagavad Gita");
  assert_has (c, "<description xml:lang=\"en\"><p>Bhagavad Gita, also known");
  assert_lacks (c, "<description xml:lang=\"en_US\">");
  /* simple HTML lists become AppStream lists, no raw HTML remains */
  assert_has (c, "<ul><li>Complete text in English</li><li>View chapters and verses</li>");
  g_rmdir (dir);
}

static void
test_nsfw_rating (void)
{
  g_autofree char *dir = make_scratch_dir ();
  g_autofree char *xml = convert_small (dir, NULL);
  g_autofree char *nsfw = component_of (xml, NSFW_ID);
  g_autofree char *other = component_of (xml, X86_ID);

  assert_has (nsfw, "<content_rating type=\"oars-1.1\"><content_attribute id=\"sex-nudity\">intense</content_attribute></content_rating>");
  assert_has (nsfw, "<value key=\"fdroid::anti-features\">NSFW;NoSourceSince</value>");
  assert_lacks (other, "sex-nudity");
  g_rmdir (dir);
}

static void
test_diff_applied (void)
{
  g_autofree char *dir = make_scratch_dir ();
  g_autofree char *diff = data_path ("index-small.diff.json");
  g_autofree char *out_index = g_build_filename (dir, "patched.json", NULL);
  const char *extra[] = { "--diff", diff, "--out-index", out_index, NULL };
  g_autofree char *xml = convert_small (dir, extra);
  g_autofree char *c = component_of (xml, X86_ID);
  g_autoptr(GError) error = NULL;

  assert_has (c, "<value key=\"fdroid::version-code\">20</value>");
  assert_has (c, "<value key=\"fdroid::apk-url\">https://f-droid.org/repo/net.satka.bleManager_19-bumped.apk</value>");
  assert_has (c, "<release version=\"19-bumped\"");
  g_assert_true (g_file_test (out_index, G_FILE_TEST_EXISTS));

  /* the saved index is the patched one: re-reading it needs no diff */
  g_autoptr(JsonNode) patched = fdroid_index_load (out_index, &error);
  g_assert_no_error (error);
  JsonObject *pk = json_object_get_object_member (json_node_get_object (patched), "packages");
  g_assert_false (json_object_has_member (pk, ARM_ID));
  g_assert_cmpint (json_object_get_int_member (json_object_get_object_member (json_node_get_object (patched), "repo"), "timestamp"), >, 0);
  g_unlink (out_index);
  g_rmdir (dir);
}

static void
test_output_atomic (void)
{
  g_autofree char *dir = make_scratch_dir ();
  g_autofree char *bad = g_build_filename (dir, "bad.json", NULL);
  g_autofree char *out = g_build_filename (dir, "out.xml.gz", NULL);
  g_autofree char *tmp = g_build_filename (dir, "out.xml.gz.tmp", NULL);
  g_autofree char *err = NULL;
  g_autofree char *index = data_path ("index-small.json");

  /* malformed index: non-zero exit, an "error:" line, no output at all */
  g_assert_true (g_file_set_contents (bad, "{\"packages\": {\"a\": ", -1, NULL));
  g_assert_cmpint (run_convert (bad, out, NULL, &err), !=, 0);
  assert_has (err, "error:");
  g_assert_false (g_file_test (out, G_FILE_TEST_EXISTS));
  g_assert_false (g_file_test (tmp, G_FILE_TEST_EXISTS));

  /* a failure leaves a previous good catalogue untouched */
  g_assert_cmpint (run_convert (index, out, NULL, &err), ==, 0);
  g_autofree char *before = read_catalogue (out);
  g_assert_cmpint (run_convert (bad, out, NULL, &err), !=, 0);
  g_autofree char *after = read_catalogue (out);
  g_assert_cmpstr (before, ==, after);
  g_assert_false (g_file_test (tmp, G_FILE_TEST_EXISTS));

  /* a package that is not an object is an error, never a silent skip */
  g_assert_true (g_file_set_contents (bad, "{\"packages\": {\"a\": 1}}", -1, NULL));
  g_unlink (out);
  g_assert_cmpint (run_convert (bad, out, NULL, &err), !=, 0);
  assert_has (err, "error:");
  g_assert_false (g_file_test (out, G_FILE_TEST_EXISTS));
  g_unlink (bad);

  /* conversion failing after a diff was applied: the old --out-index file and
   * the old catalogue stay as they were, and no .tmp file is left behind */
  g_autofree char *diff = g_build_filename (dir, "diff.json", NULL);
  g_autofree char *old_index = g_build_filename (dir, "patched.json", NULL);
  g_autofree char *old_index_tmp = g_build_filename (dir, "patched.json.tmp", NULL);
  g_autofree char *old_index_text = NULL;
  g_assert_true (g_file_set_contents (bad, "{\"packages\": {\"a\": 1}}", -1, NULL));
  g_assert_true (g_file_set_contents (diff, "{\"repo\": {\"timestamp\": 2}}", -1, NULL));
  g_assert_true (g_file_set_contents (old_index, "{\"old\": true}", -1, NULL));
  g_assert_cmpint (run_convert (index, out, NULL, &err), ==, 0);
  g_autofree char *good_before = read_catalogue (out);
  const char *extra[] = { "--diff", diff, "--out-index", old_index, NULL };
  g_assert_cmpint (run_convert (bad, out, extra, &err), !=, 0);
  assert_has (err, "error:");
  g_assert_true (g_file_get_contents (old_index, &old_index_text, NULL, NULL));
  g_assert_cmpstr (old_index_text, ==, "{\"old\": true}");
  g_assert_false (g_file_test (old_index_tmp, G_FILE_TEST_EXISTS));
  g_assert_false (g_file_test (tmp, G_FILE_TEST_EXISTS));
  g_autofree char *good_after = read_catalogue (out);
  g_assert_cmpstr (good_before, ==, good_after);
  g_unlink (diff);
  g_unlink (bad);
  g_unlink (old_index);
  g_unlink (out);
  g_rmdir (dir);
}

static void
test_missing_arguments (void)
{
  g_autofree char *err = NULL;
  const char *exe = g_getenv ("FDROID_CONVERT");
  const char *argv[] = { exe, "--index", "x.json", NULL };
  int status = 0;

  g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_DEFAULT, NULL, NULL, NULL, &err, &status, NULL);
  g_assert_false (g_spawn_check_wait_status (status, NULL));
}

/* Ruling R2: every signer of the array, ';'-separated and lower-case. Also:
 * markup in the index is escaped, locale keys are not limited to two languages. */
static void
test_signers_and_escaping (void)
{
  g_autofree char *c = convert_inline (
    "{\"packages\":{\"a.b\":{\"metadata\":{"
    "\"name\":{\"ja\":\"\\u30a2<&\\\">\",\"ar\":\"x\"},"
    "\"description\":{\"ja\":\"<script>alert(1)</script>\\nA & B <b>bold</b>\"},"
    "\"categories\":[\"Money\",\"Nonexistent\"]},"
    "\"versions\":{\"h\":{\"added\":5000,\"file\":{\"name\":\"/a.apk\",\"sha256\":\"AB\",\"size\":1},"
    "\"manifest\":{\"versionCode\":3,\"versionName\":\"1.<2>\","
    "\"signer\":{\"sha256\":[\"AABB\",\"CCdd\"]},"
    "\"nativecode\":[\"x86_64\",\"arm64-v8a\"]}}}}}}", "a.b");

  g_assert_nonnull (c);
  assert_has (c, "<value key=\"fdroid::signer\">aabb;ccdd</value>");
  assert_has (c, "<value key=\"fdroid::apk-sha256\">ab</value>");
  assert_has (c, "<name xml:lang=\"ar\">x</name>");
  assert_has (c, "<name xml:lang=\"ja\">\xe3\x82\xa2&lt;&amp;&quot;&gt;</name>");
  assert_has (c, "<release version=\"1.&lt;2&gt;\" timestamp=\"5\"/>");
  assert_lacks (c, "<script>");
  assert_lacks (c, "<b>");
  assert_has (c, "A &amp; B <em>bold</em>");
  /* an unknown category adds nothing when another one is known */
  assert_has (c, "<category>Office</category><category>Finance</category></categories>");
}

/* The finer categories of the 2025 index map to freedesktop ones (VLC used to
 * land in Utility); an app with only unknown categories still gets a main one. */
static void
test_categories (void)
{
  g_autofree char *vlc = convert_inline (
    "{\"packages\":{\"a.b\":{\"metadata\":{\"name\":{\"en-US\":\"x\"},"
    "\"categories\":[\"Cast\",\"Local Media Player\"]},"
    "\"versions\":{\"h\":{\"added\":5000,\"file\":{\"name\":\"/a.apk\",\"sha256\":\"AB\",\"size\":1},"
    "\"manifest\":{\"versionCode\":3,\"versionName\":\"1\","
    "\"signer\":{\"sha256\":[\"AABB\"]}}}}}}}", "a.b");
  g_autofree char *unknown = convert_inline (
    "{\"packages\":{\"a.b\":{\"metadata\":{\"name\":{\"en-US\":\"x\"},"
    "\"categories\":[\"Nonexistent\"]},"
    "\"versions\":{\"h\":{\"added\":5000,\"file\":{\"name\":\"/a.apk\",\"sha256\":\"AB\",\"size\":1},"
    "\"manifest\":{\"versionCode\":3,\"versionName\":\"1\","
    "\"signer\":{\"sha256\":[\"AABB\"]}}}}}}}", "a.b");

  g_assert_nonnull (vlc);
  assert_has (vlc, "<categories><category>AudioVideo</category><category>Player</category></categories>");
  g_assert_nonnull (unknown);
  assert_has (unknown, "<categories><category>Utility</category></categories>");
}

/* An incomplete version never aborts the catalogue and is never chosen. */
static void
test_incomplete_versions (void)
{
  g_autofree char *dir = make_scratch_dir ();
  g_autofree char *index = g_build_filename (dir, "index.json", NULL);
  g_autofree char *out = g_build_filename (dir, "out.xml.gz", NULL);
  g_autofree char *err = NULL;
  const char *json =
    "{\"packages\":{"
    "\"a.mixed\":{\"metadata\":{\"name\":{\"en\":\"M\"}},\"versions\":{"
    "\"x\":{\"manifest\":{\"versionCode\":9}},"
    "\"y\":{\"file\":{\"name\":\"/m.apk\",\"sha256\":\"aa\"},\"manifest\":{\"versionName\":\"nocode\"}},"
    "\"z\":{\"file\":{\"name\":\"/m1.apk\",\"sha256\":\"bb\",\"size\":2},\"manifest\":{\"versionCode\":1}}}},"
    "\"b.broken\":{\"metadata\":{\"name\":{\"en\":\"B\"}},\"versions\":{"
    "\"x\":{\"manifest\":{\"versionCode\":4}}}},"
    "\"c.empty\":{\"metadata\":{\"name\":{\"en\":\"C\"}},\"versions\":{}},"
    "\"d.ok\":{\"metadata\":{\"name\":{\"en\":\"D\"}},\"versions\":{"
    "\"x\":{\"file\":{\"name\":\"/d.apk\",\"sha256\":\"cc\",\"size\":3},\"manifest\":{\"versionCode\":2}}}}}}";

  g_assert_true (g_file_set_contents (index, json, -1, NULL));
  g_assert_cmpint (run_convert (index, out, NULL, &err), ==, 0);
  g_autofree char *xml = read_catalogue (out);
  g_autofree char *mixed = component_of (xml, "a.mixed");
  g_assert_nonnull (mixed);
  assert_has (mixed, "<value key=\"fdroid::version-code\">1</value>");
  assert_has (mixed, "https://f-droid.org/repo/m1.apk");
  assert_lacks (xml, "<id>b.broken</id>");
  assert_lacks (xml, "<id>c.empty</id>");
  g_autofree char *ok = component_of (xml, "d.ok");
  g_assert_nonnull (ok);
  g_unlink (index);
  g_unlink (out);
  g_rmdir (dir);
}

/* XML 1.0 forbids U+FFFE, U+FFFF and C0 controls: they never reach the output,
 * neither in names, descriptions, nor the origin attribute. */
static void
test_forbidden_xml_chars (void)
{
  g_autofree char *dir = make_scratch_dir ();
  g_autofree char *index = g_build_filename (dir, "index.json", NULL);
  g_autofree char *out = g_build_filename (dir, "out.xml.gz", NULL);
  g_autofree char *err = NULL;
  const char *json =
    "{\"packages\":{\"e.f\":{\"metadata\":{"
    "\"name\":{\"en\":\"Na\xef\xbf\xbe" "me\xef\xbf\xbf\"},"
    "\"summary\":{\"en\":\"a\\u0001b\\u0008c\"},"
    "\"description\":{\"en\":\"x\xef\xbf\xbe y &#xFFFE; &#1; &#65;\"}},"
    "\"versions\":{\"v\":{\"file\":{\"name\":\"/e.apk\",\"sha256\":\"aa\",\"size\":1},"
    "\"manifest\":{\"versionCode\":1}}}}}}";
  g_autofree char *rname = g_strdup ("R\xef\xbf\xbf<\"x");
  const char *extra[] = { "--repo-name", rname, NULL };

  g_assert_true (g_file_set_contents (index, json, -1, NULL));
  g_assert_cmpint (run_convert (index, out, extra, &err), ==, 0);
  g_autofree char *xml = read_catalogue (out); /* also checks well-formedness */
  assert_has (xml, "origin=\"R&lt;&quot;x\"");
  assert_has (xml, "<name>Name</name>");
  assert_has (xml, "<summary>abc</summary>");
  assert_has (xml, "<p>x y &amp;#xFFFE; &amp;#1; A</p>");
  g_unlink (index);
  g_unlink (out);
  g_rmdir (dir);
}

static void
check_description (const char *in, const char *expected)
{
  g_autofree char *out = fdroid_description_to_appstream (in);
  g_assert_cmpstr (out, ==, expected);
}

static void
test_description (void)
{
  check_description ("One\ntwo\n\nThree", "<p>One two</p><p>Three</p>");
  check_description ("Features:\n* a\n* b\n\nEnd", "<p>Features:</p><ul><li>a</li><li>b</li></ul><p>End</p>");
  check_description ("Intro<ul><li>a &amp; b</li><li>c</li></ul>Outro",
                     "<p>Intro</p><ul><li>a &amp; b</li><li>c</li></ul><p>Outro</p>");
  check_description ("<p>x</p><a href=\"u\">link</a> <i>it</i> <code>c</code>",
                     "<p>x</p><p>link <em>it</em> <code>c</code></p>");
  check_description ("1 < 2 & 3 > 2", "<p>1 &lt; 2 &amp; 3 &gt; 2</p>");
  check_description ("<b>unclosed", "<p><em>unclosed</em></p>");
  check_description ("\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e\n\n\xd8\xa7\xd9\x84\xd8\xb9", "<p>\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e</p><p>\xd8\xa7\xd9\x84\xd8\xb9</p>");
  check_description ("", "");
  check_description ("  \n\n ", "");
}

/* RFC 7386 appendix A test cases. */
static void
check_patch (const char *target, const char *patch, const char *expected)
{
  g_autoptr(JsonNode) t = json_from_string (target, NULL);
  g_autoptr(JsonNode) p = json_from_string (patch, NULL);
  g_autoptr(JsonNode) e = json_from_string (expected, NULL);
  g_autoptr(GError) error = NULL;

  g_assert_true (fdroid_index_apply_diff (t, p, &error));
  g_assert_no_error (error);
  g_assert_true (json_node_equal (t, e));
}

static void
test_merge_patch (void)
{
  check_patch ("{\"a\":\"b\"}", "{\"a\":\"c\"}", "{\"a\":\"c\"}");
  check_patch ("{\"a\":\"b\"}", "{\"b\":\"c\"}", "{\"a\":\"b\",\"b\":\"c\"}");
  check_patch ("{\"a\":\"b\"}", "{\"a\":null}", "{}");
  check_patch ("{\"a\":\"b\",\"b\":\"c\"}", "{\"a\":null}", "{\"b\":\"c\"}");
  check_patch ("{\"a\":[\"b\"]}", "{\"a\":\"c\"}", "{\"a\":\"c\"}");
  check_patch ("{\"a\":\"c\"}", "{\"a\":[\"b\"]}", "{\"a\":[\"b\"]}");
  check_patch ("{\"a\":{\"b\":\"c\"}}", "{\"a\":{\"b\":\"d\",\"c\":null}}", "{\"a\":{\"b\":\"d\"}}");
  check_patch ("{\"a\":[{\"b\":\"c\"}]}", "{\"a\":[1]}", "{\"a\":[1]}");
  check_patch ("{\"e\":null}", "{\"a\":1}", "{\"e\":null,\"a\":1}");
  check_patch ("{}", "{\"a\":{\"bb\":{\"ccc\":null}}}", "{\"a\":{\"bb\":{}}}");
  check_patch ("{\"a\":\"foo\"}", "{\"a\":{\"b\":1}}", "{\"a\":{\"b\":1}}");

  g_autoptr(JsonNode) arr = json_from_string ("[1]", NULL);
  g_autoptr(JsonNode) obj = json_from_string ("{}", NULL);
  g_autoptr(GError) error = NULL;
  g_assert_false (fdroid_index_apply_diff (obj, arr, &error));
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_FAILED);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/convert/component-fields", test_component_fields);
  g_test_add_func ("/convert/arm-only-skipped", test_arm_only_skipped);
  g_test_add_func ("/convert/no-native-kept", test_no_native_kept);
  g_test_add_func ("/convert/component-locale-fallback", test_component_locale_fallback);
  g_test_add_func ("/convert/nsfw-rating", test_nsfw_rating);
  g_test_add_func ("/convert/diff-applied", test_diff_applied);
  g_test_add_func ("/convert/output-atomic", test_output_atomic);
  g_test_add_func ("/convert/missing-arguments", test_missing_arguments);
  g_test_add_func ("/convert/signers-and-escaping", test_signers_and_escaping);
  g_test_add_func ("/convert/categories", test_categories);
  g_test_add_func ("/convert/incomplete-versions", test_incomplete_versions);
  g_test_add_func ("/convert/forbidden-xml-chars", test_forbidden_xml_chars);
  g_test_add_func ("/convert/description", test_description);
  g_test_add_func ("/convert/merge-patch", test_merge_patch);
  return g_test_run ();
}
