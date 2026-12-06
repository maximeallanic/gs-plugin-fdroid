#include <string.h>
#include <glib.h>
#include <glib/gstdio.h>
#include "fdroid-apk.h"
#include "fdroid-error.h"
#include "apk-craft.h"


/* Expected values come from Debian's apksigner 35.0.2-1, one run per fixture:
 *   apksigner verify --print-certs -v tests/data/apk-v2-only.apk
 *   apksigner verify --print-certs -v tests/data/apk-v3-diary.apk
 * and the "Signer #1 certificate SHA-256 digest" line. */
#define V2_ONLY_SHA256 "03adcd77e84f82d2dc6d3c333694f7bd86fb82b6ba5044b692653ad2f4264f89"
#define V3_DIARY_SHA256 "48277c5c97d05c8caa4adc8dd796dacedcbb88d42db9c9b44a6dba8ca96d002b"

static char *
make_scratch_dir (void)
{
  const char *base = g_getenv ("FDROID_TEST_TMP");
  g_assert_nonnull (base);
  g_assert_cmpint (g_mkdir_with_parents (base, 0700), ==, 0);
  g_autofree char *tmpl = g_build_filename (base, "apk-XXXXXX", NULL);
  char *dir = g_mkdtemp (tmpl);
  g_assert_nonnull (dir);
  return g_strdup (dir);
}

static char *
data_path (const char *name)
{
  const char *dir = g_getenv ("FDROID_TEST_DATA");
  g_assert_nonnull (dir);
  return g_build_filename (dir, name, NULL);
}

static char *
write_scratch (const char *dir, const char *name, const guint8 *data, gsize len)
{
  g_autoptr(GError) error = NULL;
  char *path = g_build_filename (dir, name, NULL);
  g_file_set_contents (path, (const char *) data, len, &error);
  g_assert_no_error (error);
  return path;
}

static void
assert_refused (GByteArray *apk, int code)
{
  g_autofree char *dir = make_scratch_dir ();
  g_autofree char *path = write_scratch (dir, "crafted.apk", apk->data, apk->len);
  g_autoptr(GError) error = NULL;
  g_autofree char *sum = fdroid_apk_signer_sha256 (path, &error);
  g_assert_null (sum);
  g_assert_error (error, FDROID_ERROR, code);
  g_assert_nonnull (error->message);
  g_assert_cmpuint (strlen (error->message), >, 0);
  g_unlink (path);
  g_rmdir (dir);
}

static void
assert_sum (GByteArray *apk, const char *cert)
{
  g_autofree char *dir = make_scratch_dir ();
  g_autofree char *path = write_scratch (dir, "crafted.apk", apk->data, apk->len);
  g_autoptr(GError) error = NULL;
  g_autofree char *sum = fdroid_apk_signer_sha256 (path, &error);
  g_assert_no_error (error);
  g_autofree char *want = g_compute_checksum_for_data (G_CHECKSUM_SHA256, (const guint8 *) cert, strlen (cert));
  g_assert_cmpstr (sum, ==, want);
  g_unlink (path);
  g_rmdir (dir);
}

/* ---- real APKs -------------------------------------------------------- */

static void
check_fixture (const char *name, const char *expected)
{
  g_autoptr(GError) error = NULL;
  g_autofree char *path = data_path (name);
  g_autofree char *sum = fdroid_apk_signer_sha256 (path, &error);
  g_assert_no_error (error);
  g_assert_cmpstr (sum, ==, expected);
}

static void
test_signer_matches_apksigner (void)
{
  /* AdaptiveIconDemo.apk from the ATL samples: v2 only, no JAR signature. */
  check_fixture ("apk-v2-only.apk", V2_ONLY_SHA256);
  /* org.billthefarmer.diary_1105.apk from f-droid.org: v1 + v2 + v3. */
  check_fixture ("apk-v3-diary.apk", V3_DIARY_SHA256);
}

static void
test_not_an_apk_fails (void)
{
  const char text[] = "this is plainly not a zip archive, it is a sentence of a decent length\n";
  g_autoptr(GByteArray) a = g_byte_array_new ();
  g_byte_array_append (a, (const guint8 *) text, sizeof text - 1);
  assert_refused (a, FDROID_ERROR_APK_MALFORMED);
}

static void
test_empty_and_tiny_files_fail (void)
{
  g_autoptr(GByteArray) a = g_byte_array_new ();
  assert_refused (a, FDROID_ERROR_APK_MALFORMED);
  g_byte_array_append (a, (const guint8 *) "PK\5\6", 4);
  assert_refused (a, FDROID_ERROR_APK_MALFORMED);
}

static void
test_missing_file_fails (void)
{
  g_autoptr(GError) error = NULL;
  g_autofree char *path = data_path ("does-not-exist.apk");
  g_autofree char *sum = fdroid_apk_signer_sha256 (path, &error);
  g_assert_null (sum);
  g_assert_error (error, FDROID_ERROR, FDROID_ERROR_FAILED);
}

static void
test_truncated_real_apk_fails (void)
{
  g_autoptr(GError) error = NULL;
  g_autofree char *src = data_path ("apk-v3-diary.apk");
  g_autofree char *bytes = NULL;
  gsize len = 0;
  g_file_get_contents (src, &bytes, &len, &error);
  g_assert_no_error (error);
  g_assert_cmpuint (len, >, 1000);
  g_autoptr(GByteArray) a = g_byte_array_new ();
  g_byte_array_append (a, (const guint8 *) bytes, len / 2);
  assert_refused (a, FDROID_ERROR_APK_MALFORMED);
}

/* ---- crafted: valid ---------------------------------------------------- */

static void
test_crafted_v2_roundtrip (void)
{
  g_autoptr(GByteArray) v = make_simple_value ("CERT-A");
  Pair pairs[] = { { ID_OTHER, g_byte_array_new () }, { ID_V2, v } };
  g_autoptr(GByteArray) blk = make_block (pairs, 2, NULL);
  g_autoptr(GByteArray) apk = make_apk (blk, NULL);
  assert_sum (apk, "CERT-A");
  g_byte_array_unref (pairs[0].value);
}

static void
test_first_signer_first_certificate_wins (void)
{
  const char *c1[] = { "FIRST-1", "FIRST-2" };
  const char *c2[] = { "SECOND-1" };
  g_autoptr(GByteArray) s1 = make_signer (c1, 2);
  g_autoptr(GByteArray) s2 = make_signer (c2, 1);
  GByteArray *signers[] = { s1, s2 };
  g_autoptr(GByteArray) v = make_signers_value (signers, 2);
  Pair pairs[] = { { ID_V3, v } };
  g_autoptr(GByteArray) blk = make_block (pairs, 1, NULL);
  g_autoptr(GByteArray) apk = make_apk (blk, NULL);
  assert_sum (apk, "FIRST-1");
}

static void
test_v3_and_v2_same_certificate (void)
{
  g_autoptr(GByteArray) v2 = make_simple_value ("SAME");
  g_autoptr(GByteArray) v3 = make_simple_value ("SAME");
  Pair pairs[] = { { ID_V2, v2 }, { ID_V3, v3 } };
  g_autoptr(GByteArray) blk = make_block (pairs, 2, NULL);
  g_autoptr(GByteArray) apk = make_apk (blk, NULL);
  assert_sum (apk, "SAME");
}

static void
test_v3_and_v2_different_certificate_refused (void)
{
  /* fdroidserver refuses an APK whose v2 and v3 certificates differ. */
  g_autoptr(GByteArray) v2 = make_simple_value ("OLD");
  g_autoptr(GByteArray) v3 = make_simple_value ("NEW");
  Pair pairs[] = { { ID_V3, v3 }, { ID_V2, v2 } };
  g_autoptr(GByteArray) blk = make_block (pairs, 2, NULL);
  g_autoptr(GByteArray) apk = make_apk (blk, NULL);
  assert_refused (apk, FDROID_ERROR_BAD_SIGNATURE);
}

static void
test_comment_after_eocd (void)
{
  g_autoptr(GByteArray) v = make_simple_value ("WITH-COMMENT");
  Pair pairs[] = { { ID_V2, v } };
  g_autoptr(GByteArray) blk = make_block (pairs, 1, NULL);
  ZipOpts z = { .comment_len_claimed = 7, .comment_len_real = 7 };
  g_autoptr(GByteArray) apk = make_apk (blk, &z);
  assert_sum (apk, "WITH-COMMENT");
}

/* ---- crafted: refused --------------------------------------------------- */

static void
test_v1_only_refused (void)
{
  /* A JAR-signed APK has no signing block at all. */
  g_autoptr(GByteArray) apk = make_apk (NULL, NULL);
  assert_refused (apk, FDROID_ERROR_APK_NOT_SIGNED);
}

static void
test_block_without_v2_v3_refused (void)
{
  Pair pairs[] = { { ID_OTHER, g_byte_array_new () } };
  g_autoptr(GByteArray) blk = make_block (pairs, 1, NULL);
  g_autoptr(GByteArray) apk = make_apk (blk, NULL);
  assert_refused (apk, FDROID_ERROR_APK_NOT_SIGNED);
  g_byte_array_unref (pairs[0].value);
}

static void
test_missing_magic_refused (void)
{
  g_autoptr(GByteArray) v = make_simple_value ("X");
  Pair pairs[] = { { ID_V2, v } };
  BlockOpts o = { .magic = "APK Sig Block 43" };
  g_autoptr(GByteArray) blk = make_block (pairs, 1, &o);
  g_autoptr(GByteArray) apk = make_apk (blk, NULL);
  assert_refused (apk, FDROID_ERROR_APK_NOT_SIGNED);
}

static void
test_mismatched_size_fields_refused (void)
{
  g_autoptr(GByteArray) v = make_simple_value ("X");
  Pair pairs[] = { { ID_V2, v } };
  BlockOpts o = { .front_size = v->len + 12 + 24 + 8 };
  g_autoptr(GByteArray) blk = make_block (pairs, 1, &o);
  g_autoptr(GByteArray) apk = make_apk (blk, NULL);
  assert_refused (apk, FDROID_ERROR_APK_MALFORMED);
}

static void
test_block_size_beyond_file_refused (void)
{
  /* Both copies agree but the block would start before the file does. */
  g_autoptr(GByteArray) v = make_simple_value ("X");
  Pair pairs[] = { { ID_V2, v } };
  BlockOpts o = { .front_size = 1000000, .back_size = 1000000 };
  g_autoptr(GByteArray) blk = make_block (pairs, 1, &o);
  g_autoptr(GByteArray) apk = make_apk (blk, NULL);
  assert_refused (apk, FDROID_ERROR_APK_MALFORMED);
}

static void
test_block_size_overflow_refused (void)
{
  g_autoptr(GByteArray) v = make_simple_value ("X");
  Pair pairs[] = { { ID_V2, v } };
  BlockOpts o = { .front_size = G_MAXUINT64, .back_size = G_MAXUINT64 };
  g_autoptr(GByteArray) blk = make_block (pairs, 1, &o);
  g_autoptr(GByteArray) apk = make_apk (blk, NULL);
  assert_refused (apk, FDROID_ERROR_APK_MALFORMED);
  BlockOpts small = { .front_size = 8, .back_size = 8 };
  g_autoptr(GByteArray) blk2 = make_block (pairs, 1, &small);
  g_autoptr(GByteArray) apk2 = make_apk (blk2, NULL);
  assert_refused (apk2, FDROID_ERROR_APK_MALFORMED);
}

static void
test_truncated_block_refused (void)
{
  /* The central directory offset points into the middle of the block, so the
   * footer is not where the end record says it is. */
  g_autoptr(GByteArray) v = make_simple_value ("X");
  Pair pairs[] = { { ID_V2, v } };
  g_autoptr(GByteArray) blk = make_block (pairs, 1, NULL);
  g_autoptr(GByteArray) apk = make_apk (blk, NULL);
  ZipOpts z = { .cd_offset_override = 100 + blk->len - 10 };
  g_autoptr(GByteArray) apk2 = make_apk (blk, &z);
  assert_refused (apk2, FDROID_ERROR_APK_NOT_SIGNED);
  /* A block cut short at the end of the file: no end record at all. */
  g_byte_array_set_size (apk, 100 + blk->len / 2);
  assert_refused (apk, FDROID_ERROR_APK_MALFORMED);
}

static void
test_pair_length_overflow_refused (void)
{
  g_autoptr(GByteArray) v = make_simple_value ("X");
  Pair pairs[] = { { ID_V2, v } };
  guint64 lens[] = { G_MAXUINT64, G_MAXUINT64 - 7, G_MAXUINT64 - 11, 1ull << 63, 3, 0, v->len + 5 };
  for (guint i = 0; i < G_N_ELEMENTS (lens); i++)
    {
      BlockOpts o = { .raw_pair_len_override = TRUE, .first_pair_len = lens[i] };
      g_autoptr(GByteArray) blk = make_block (pairs, 1, &o);
      g_autoptr(GByteArray) apk = make_apk (blk, NULL);
      assert_refused (apk, FDROID_ERROR_APK_MALFORMED);
    }
}

static void
test_trailing_bytes_in_block_refused (void)
{
  /* Fewer than 8 bytes left after the last pair cannot hold a pair header. */
  g_autoptr(GByteArray) v = make_simple_value ("X");
  Pair pairs[] = { { ID_V2, v } };
  BlockOpts o = { .raw_pair_len_override = TRUE, .first_pair_len = v->len + 4 - 4 };
  g_autoptr(GByteArray) blk = make_block (pairs, 1, &o);
  g_autoptr(GByteArray) apk = make_apk (blk, NULL);
  assert_refused (apk, FDROID_ERROR_APK_MALFORMED);
}

static void
test_duplicate_scheme_pair_refused (void)
{
  g_autoptr(GByteArray) a = make_simple_value ("A");
  g_autoptr(GByteArray) b = make_simple_value ("B");
  Pair pairs[] = { { ID_V2, a }, { ID_V2, b } };
  g_autoptr(GByteArray) blk = make_block (pairs, 2, NULL);
  g_autoptr(GByteArray) apk = make_apk (blk, NULL);
  assert_refused (apk, FDROID_ERROR_APK_MALFORMED);
}

static void
test_oversized_pair_refused (void)
{
  g_autoptr(GByteArray) big = g_byte_array_new ();
  g_byte_array_set_size (big, 17 * 1024 * 1024);
  memset (big->data, 0, big->len);
  Pair pairs[] = { { ID_V2, big } };
  g_autoptr(GByteArray) blk = make_block (pairs, 1, NULL);
  g_autoptr(GByteArray) apk = make_apk (blk, NULL);
  assert_refused (apk, FDROID_ERROR_APK_MALFORMED);
}

static void
test_bad_eocd_refused (void)
{
  g_autoptr(GByteArray) v = make_simple_value ("X");
  Pair pairs[] = { { ID_V2, v } };
  g_autoptr(GByteArray) blk = make_block (pairs, 1, NULL);

  /* The end record claims a comment that is not there. */
  ZipOpts z1 = { .comment_len_claimed = 5, .comment_len_real = 0 };
  g_autoptr(GByteArray) a1 = make_apk (blk, &z1);
  assert_refused (a1, FDROID_ERROR_APK_MALFORMED);

  /* Central directory offset past the end record. */
  ZipOpts z2 = { .cd_offset_override = 0x7fffffffu };
  g_autoptr(GByteArray) a2 = make_apk (blk, &z2);
  assert_refused (a2, FDROID_ERROR_APK_MALFORMED);

  /* Central directory size reaching past the end record. */
  ZipOpts z3 = { .cd_size_override = 0xfffffff0u };
  g_autoptr(GByteArray) a3 = make_apk (blk, &z3);
  assert_refused (a3, FDROID_ERROR_APK_MALFORMED);

  /* ZIP64 marker: unsupported. */
  ZipOpts z4 = { .cd_offset_override = 0xffffffffu };
  g_autoptr(GByteArray) a4 = make_apk (blk, &z4);
  assert_refused (a4, FDROID_ERROR_APK_MALFORMED);
}

static void
test_malformed_signer_sequences_refused (void)
{
  /* Each case is a v2 value whose inner lengths lie. */
  g_autoptr(GByteArray) good = make_simple_value ("X");
  GByteArray *cases[8];
  guint n = 0;

  /* Empty signer sequence. */
  cases[n] = g_byte_array_new ();
  put_u32 (cases[n++], 0);

  /* Outer length larger than the value. */
  cases[n] = g_byte_array_new ();
  put_bytes (cases[n], good);
  cases[n]->data[0] += 50;
  n++;

  /* Value shorter than its own length prefix. */
  cases[n] = g_byte_array_new ();
  g_byte_array_append (cases[n++], (const guint8 *) "\1\0", 2);

  /* Signer length of 0xffffffff. */
  cases[n] = g_byte_array_new ();
  put_u32 (cases[n], 4);
  put_u32 (cases[n++], 0xffffffffu);

  /* A signer with no certificates. */
  {
    g_autoptr(GByteArray) signer = make_signer (NULL, 0);
    cases[n++] = make_signers_value (&signer, 1);
  }

  /* A certificate whose length runs past the certificate sequence. */
  {
    g_autoptr(GByteArray) signer = make_simple_value ("abcd");
    /* Layout: [4 seq][4 signer][4 signed_data][4 digests=0][4 certs][4 cert len]... */
    guint off = 4 + 4 + 4 + 4 + 4;
    signer->data[off] = 0xff;
    cases[n++] = g_byte_array_ref (signer);
  }

  /* Zero-length certificate. */
  {
    const char *certs[] = { "" };
    g_autoptr(GByteArray) signer = make_signer (certs, 1);
    cases[n++] = make_signers_value (&signer, 1);
  }

  for (guint i = 0; i < n; i++)
    {
      Pair pairs[] = { { ID_V2, cases[i] } };
      g_autoptr(GByteArray) blk = make_block (pairs, 1, NULL);
      g_autoptr(GByteArray) apk = make_apk (blk, NULL);
      g_test_message ("malformed signer case %u", i);
      assert_refused (apk, FDROID_ERROR_APK_MALFORMED);
      g_byte_array_unref (cases[i]);
    }
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/apk/signer_matches_apksigner", test_signer_matches_apksigner);
  g_test_add_func ("/apk/not_an_apk_fails", test_not_an_apk_fails);
  g_test_add_func ("/apk/empty_and_tiny_files_fail", test_empty_and_tiny_files_fail);
  g_test_add_func ("/apk/missing_file_fails", test_missing_file_fails);
  g_test_add_func ("/apk/truncated_real_apk_fails", test_truncated_real_apk_fails);
  g_test_add_func ("/apk/crafted_v2_roundtrip", test_crafted_v2_roundtrip);
  g_test_add_func ("/apk/first_signer_first_certificate_wins", test_first_signer_first_certificate_wins);
  g_test_add_func ("/apk/v3_and_v2_same_certificate", test_v3_and_v2_same_certificate);
  g_test_add_func ("/apk/v3_and_v2_different_certificate_refused", test_v3_and_v2_different_certificate_refused);
  g_test_add_func ("/apk/comment_after_eocd", test_comment_after_eocd);
  g_test_add_func ("/apk/v1_only_refused", test_v1_only_refused);
  g_test_add_func ("/apk/block_without_v2_v3_refused", test_block_without_v2_v3_refused);
  g_test_add_func ("/apk/missing_magic_refused", test_missing_magic_refused);
  g_test_add_func ("/apk/mismatched_size_fields_refused", test_mismatched_size_fields_refused);
  g_test_add_func ("/apk/block_size_beyond_file_refused", test_block_size_beyond_file_refused);
  g_test_add_func ("/apk/block_size_overflow_refused", test_block_size_overflow_refused);
  g_test_add_func ("/apk/truncated_block_refused", test_truncated_block_refused);
  g_test_add_func ("/apk/pair_length_overflow_refused", test_pair_length_overflow_refused);
  g_test_add_func ("/apk/trailing_bytes_in_block_refused", test_trailing_bytes_in_block_refused);
  g_test_add_func ("/apk/duplicate_scheme_pair_refused", test_duplicate_scheme_pair_refused);
  g_test_add_func ("/apk/oversized_pair_refused", test_oversized_pair_refused);
  g_test_add_func ("/apk/bad_eocd_refused", test_bad_eocd_refused);
  g_test_add_func ("/apk/malformed_signer_sequences_refused", test_malformed_signer_sequences_refused);
  return g_test_run ();
}
