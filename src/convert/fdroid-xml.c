#include "fdroid-xml.h"

gboolean
fdroid_xml_char_valid (gunichar c)
{
  return c == 0x9 || c == 0xA || c == 0xD ||
         (c >= 0x20 && c <= 0xD7FF) ||
         (c >= 0xE000 && c <= 0xFFFD) ||
         (c >= 0x10000 && c <= 0x10FFFF);
}

void
fdroid_xml_escape (GString *out, const char *s)
{
  while (*s != '\0') {
    gunichar c = g_utf8_get_char_validated (s, -1);

    if (c == (gunichar) -1 || c == (gunichar) -2) {
      s++; /* invalid UTF-8 byte */
      continue;
    }
    const char *next = g_utf8_next_char (s);
    if (fdroid_xml_char_valid (c)) {
      switch (c) {
      case '&': g_string_append (out, "&amp;"); break;
      case '<': g_string_append (out, "&lt;"); break;
      case '>': g_string_append (out, "&gt;"); break;
      case '"': g_string_append (out, "&quot;"); break;
      default: g_string_append_len (out, s, next - s);
      }
    }
    s = next;
  }
}
