#include "fdroid-description.h"
#include "fdroid-xml.h"
#include <string.h>

/* Inline markers used between the tokenizer and the emitter. They are control
 * characters, which are stripped from the input first, so they cannot clash. */
#define EM_OPEN '\x01'
#define EM_CLOSE '\x02'
#define CODE_OPEN '\x03'
#define CODE_CLOSE '\x04'

static const struct {
  const char *name;
  const char *text;
} entities[] = {
  { "amp", "&" }, { "lt", "<" }, { "gt", ">" }, { "quot", "\"" }, { "apos", "'" },
  { "nbsp", " " }, { "hellip", "\xe2\x80\xa6" }, { "ndash", "\xe2\x80\x93" },
  { "mdash", "\xe2\x80\x94" },
};

/* Decodes the entity starting at s[0] == '&'. Returns bytes consumed, or 0. */
static gsize
decode_entity (const char *s, GString *out)
{
  const char *semi = strchr (s, ';');

  if (semi == NULL || semi - s > 10 || semi - s < 3)
    return 0;
  if (s[1] == '#') {
    gchar *end = NULL;
    guint64 cp = (s[2] == 'x' || s[2] == 'X') ? g_ascii_strtoull (s + 3, &end, 16)
                                              : g_ascii_strtoull (s + 2, &end, 10);
    if (end != semi || !g_unichar_validate (cp) || !fdroid_xml_char_valid (cp))
      return 0;
    g_string_append_unichar (out, (gunichar) cp);
    return semi - s + 1;
  }
  for (gsize i = 0; i < G_N_ELEMENTS (entities); i++) {
    gsize n = strlen (entities[i].name);
    if ((gsize) (semi - s - 1) == n && strncmp (s + 1, entities[i].name, n) == 0) {
      g_string_append (out, entities[i].text);
      return semi - s + 1;
    }
  }
  return 0;
}

/* Handles one tag name (lower-case, without '/'), appending the line-oriented
 * equivalent to @out. */
static void
handle_tag (const char *name, gboolean closing, GString *out)
{
  if (g_str_equal (name, "ul") || g_str_equal (name, "ol") || g_str_equal (name, "p") ||
      g_str_equal (name, "div") || g_str_equal (name, "h1") || g_str_equal (name, "h2") ||
      g_str_equal (name, "h3") || g_str_equal (name, "h4"))
    g_string_append (out, "\n\n");
  else if (g_str_equal (name, "br"))
    g_string_append (out, "\n");
  else if (g_str_equal (name, "li"))
    /* an item ends where the next line starts, so </li><li> adds no blank line */
    g_string_append (out, closing ? "" : "\n* ");
  else if (g_str_equal (name, "b") || g_str_equal (name, "strong") ||
           g_str_equal (name, "i") || g_str_equal (name, "em"))
    g_string_append_c (out, closing ? EM_CLOSE : EM_OPEN);
  else if (g_str_equal (name, "code") || g_str_equal (name, "tt"))
    g_string_append_c (out, closing ? CODE_CLOSE : CODE_OPEN);
  /* any other tag is dropped, its content kept */
}

/* Returns the normalized plain text with markers. */
static char *
tokenize (const char *text)
{
  GString *out = g_string_new (NULL);

  for (const char *p = text; *p != '\0';) {
    if (*p == '<' && (g_ascii_isalpha (p[1]) || (p[1] == '/' && g_ascii_isalpha (p[2])))) {
      const char *end = strchr (p, '>');
      if (end != NULL) {
        gboolean closing = p[1] == '/';
        const char *start = p + (closing ? 2 : 1);
        const char *e = start;
        while (e < end && g_ascii_isalnum (*e))
          e++;
        g_autofree char *name = g_ascii_strdown (start, e - start);
        handle_tag (name, closing, out);
        p = end + 1;
        continue;
      }
    }
    if (*p == '&') {
      gsize n = decode_entity (p, out);
      if (n > 0) {
        p += n;
        continue;
      }
    }
    if (*p == '\r') {
      p++;
      continue;
    }
    /* drop characters XML 1.0 forbids, and invalid UTF-8 bytes */
    gunichar c = g_utf8_get_char_validated (p, -1);
    if (c == (gunichar) -1 || c == (gunichar) -2) {
      p++;
      continue;
    }
    const char *next = g_utf8_next_char (p);
    if (fdroid_xml_char_valid (c) && c != '\r')
      g_string_append_len (out, p, next - p);
    p = next;
  }
  return g_string_free (out, FALSE);
}

static void
append_escaped (GString *out, const char *s, int *em_depth, int *code_depth)
{
  for (; *s != '\0'; s++) {
    switch (*s) {
    case '&': g_string_append (out, "&amp;"); break;
    case '<': g_string_append (out, "&lt;"); break;
    case '>': g_string_append (out, "&gt;"); break;
    case EM_OPEN:
      if (*code_depth == 0 && *em_depth == 0) {
        g_string_append (out, "<em>");
        (*em_depth)++;
      }
      break;
    case EM_CLOSE:
      if (*em_depth > 0) {
        g_string_append (out, "</em>");
        (*em_depth)--;
      }
      break;
    case CODE_OPEN:
      if (*code_depth == 0 && *em_depth == 0) {
        g_string_append (out, "<code>");
        (*code_depth)++;
      }
      break;
    case CODE_CLOSE:
      if (*code_depth > 0) {
        g_string_append (out, "</code>");
        (*code_depth)--;
      }
      break;
    default: g_string_append_c (out, *s);
    }
  }
}

/* Appends <tag>text</tag> for one paragraph or item, closing open inline tags. */
static void
emit_block (GString *out, const char *tag, GString *text)
{
  g_autofree char *trimmed = g_strstrip (g_strdup (text->str));
  int em = 0, code = 0;

  if (*trimmed == '\0')
    return;
  g_string_append_printf (out, "<%s>", tag);
  append_escaped (out, trimmed, &em, &code);
  if (em > 0)
    g_string_append (out, "</em>");
  if (code > 0)
    g_string_append (out, "</code>");
  g_string_append_printf (out, "</%s>", tag);
}

static gboolean
is_bullet (const char *line)
{
  return (line[0] == '*' || line[0] == '-') && (line[1] == ' ' || line[1] == '\t');
}

char *
fdroid_description_to_appstream (const char *text)
{
  g_autofree char *flat = tokenize (text != NULL ? text : "");
  g_auto(GStrv) lines = g_strsplit (flat, "\n", -1);
  GString *out = g_string_new (NULL);
  GString *para = g_string_new (NULL);
  GString *items = g_string_new (NULL);
  GString *item = g_string_new (NULL);
  gboolean in_item = FALSE;

  for (gsize i = 0; lines[i] != NULL; i++) {
    const char *line = g_strstrip (lines[i]);

    if (*line == '\0') {
      /* blank line: close the current paragraph or list */
      if (in_item) {
        emit_block (items, "li", item);
        g_string_truncate (item, 0);
        in_item = FALSE;
      }
      if (items->len > 0) {
        g_string_append (out, "<ul>");
        g_string_append (out, items->str);
        g_string_append (out, "</ul>");
        g_string_truncate (items, 0);
      }
      emit_block (out, "p", para);
      g_string_truncate (para, 0);
      continue;
    }
    if (is_bullet (line)) {
      if (para->len > 0) {
        emit_block (out, "p", para);
        g_string_truncate (para, 0);
      }
      if (in_item)
        emit_block (items, "li", item);
      g_string_assign (item, line + 2);
      in_item = TRUE;
      continue;
    }
    GString *target = in_item ? item : para;
    if (target->len > 0)
      g_string_append_c (target, ' ');
    g_string_append (target, line);
  }
  if (in_item)
    emit_block (items, "li", item);
  if (items->len > 0) {
    g_string_append (out, "<ul>");
    g_string_append (out, items->str);
    g_string_append (out, "</ul>");
  }
  emit_block (out, "p", para);

  g_string_free (para, TRUE);
  g_string_free (items, TRUE);
  g_string_free (item, TRUE);
  return g_string_free (out, FALSE);
}
