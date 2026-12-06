#include "fdroid-categories.h"

typedef struct {
  const char *fdroid;
  /* a freedesktop main category first, then registered additional ones */
  const char *freedesktop[4];
} CategoryRow;

/* The F-Droid category names are identifiers of the index, not user text.
 * The first rows are the original F-Droid categories, the others the finer
 * ones the main repository added in 2025 (index-v2 "repo.categories"). */
static const CategoryRow table[] = {
  { "Games", { "Game", NULL } },
  { "Multimedia", { "AudioVideo", NULL } },
  { "Graphics", { "Graphics", NULL } },
  { "Internet", { "Network", NULL } },
  { "Navigation", { "Utility", "Maps", NULL } },
  { "Phone & SMS", { "Network", "Telephony", NULL } },
  { "Science & Education", { "Education", NULL } },
  { "Security", { "System", "Security", NULL } },
  { "System", { "System", NULL } },
  { "Theming", { "Settings", "DesktopSettings", NULL } },
  { "Writing", { "Office", NULL } },
  { "Reading", { "Office", NULL } },
  { "Money", { "Office", "Finance", NULL } },
  { "Sports & Health", { "Utility", NULL } },
  { "Time", { "Utility", "Clock", NULL } },
  { "Connectivity", { "Network", NULL } },
  { "Development", { "Development", NULL } },

  { "AI Chat", { "Utility", NULL } },
  { "Action Game", { "Game", "ActionGame", NULL } },
  { "Alarm Clock", { "Utility", "Clock", NULL } },
  { "Ambient Sound", { "AudioVideo", "Audio", NULL } },
  { "App Manager", { "Settings", "PackageManager", NULL } },
  { "App Store & Updater", { "Settings", "PackageManager", NULL } },
  { "Audiobook", { "AudioVideo", "Audio", "Player" } },
  { "Battery", { "System", "Monitor", NULL } },
  { "Board Game", { "Game", "BoardGame", NULL } },
  { "Bookmark", { "Network", NULL } },
  { "Browser", { "Network", "WebBrowser", NULL } },
  { "Calculator", { "Utility", "Calculator", NULL } },
  { "Calendar & Agenda", { "Office", "Calendar", NULL } },
  { "Camera", { "Graphics", "Photography", NULL } },
  { "Card Game", { "Game", "CardGame", NULL } },
  { "Cast", { "AudioVideo", NULL } },
  { "Casual Game", { "Game", NULL } },
  { "Clock", { "Utility", "Clock", NULL } },
  { "Cloud Storage & File Sync", { "Network", "FileTransfer", NULL } },
  { "Code & Forge", { "Development", "RevisionControl", NULL } },
  { "Contact", { "Office", "ContactManagement", NULL } },
  { "DNS & Hosts", { "Network", NULL } },
  { "Dice", { "Game", NULL } },
  { "Diet", { "Utility", NULL } },
  { "Digital Wellbeing", { "Utility", NULL } },
  { "Download", { "Network", "FileTransfer", NULL } },
  { "Draw", { "Graphics", NULL } },
  { "Ebook Reader", { "Office", "Viewer", NULL } },
  { "Educational Game", { "Game", NULL } },
  { "Email", { "Network", "Email", NULL } },
  { "Emergency Action", { "Utility", NULL } },
  { "Emulator", { "System", "Emulator", NULL } },
  { "File Encryption & Vault", { "Utility", NULL } },
  { "File Manager", { "System", "FileTools", "FileManager" } },
  { "File Transfer", { "Network", "FileTransfer", NULL } },
  { "Finance Manager", { "Office", "Finance", NULL } },
  { "Firewall", { "System", "Security", NULL } },
  { "Flashlight", { "Utility", NULL } },
  { "Forum", { "Network", NULL } },
  { "Gallery", { "Graphics", "Viewer", NULL } },
  { "Game Helper", { "Game", NULL } },
  { "Habit Tracker", { "Utility", NULL } },
  { "Health Manager", { "Utility", NULL } },
  { "Icon Pack", { "Settings", "DesktopSettings", NULL } },
  { "Inventory", { "Office", NULL } },
  { "Keyboard & IME", { "Settings", NULL } },
  { "Launcher", { "System", NULL } },
  { "Local Media Player", { "AudioVideo", "Player", NULL } },
  { "Location Tracker & Sharer", { "Utility", "Maps", NULL } },
  { "Lyrics", { "AudioVideo", "Music", NULL } },
  { "Market & Price", { "Office", "Finance", NULL } },
  { "Medication", { "Utility", NULL } },
  { "Meditation", { "Utility", NULL } },
  { "Mental Health", { "Utility", NULL } },
  { "Messaging", { "Network", "InstantMessaging", NULL } },
  { "Music Practice Tool", { "AudioVideo", "Music", NULL } },
  { "Network Analyzer", { "Network", "Monitor", NULL } },
  { "News", { "Network", "News", NULL } },
  { "Note", { "Office", NULL } },
  { "Notification", { "System", NULL } },
  { "OCR", { "Graphics", "Scanning", "OCR" } },
  { "Online Media Player", { "AudioVideo", "Player", NULL } },
  { "Party Game", { "Game", NULL } },
  { "Pass Wallet", { "Office", NULL } },
  { "Password & 2FA", { "Utility", NULL } },
  { "Platformer Game", { "Game", "ArcadeGame", NULL } },
  { "Podcast", { "AudioVideo", "Audio", "Player" } },
  { "Public Transport", { "Utility", "Maps", NULL } },
  { "Push", { "Network", NULL } },
  { "Puzzle Game", { "Game", "LogicGame", NULL } },
  { "Radio", { "AudioVideo", "Audio", "Player" } },
  { "Recipe Manager", { "Office", NULL } },
  { "Recorder", { "AudioVideo", "Recorder", NULL } },
  { "Religion", { "Utility", "Spirituality", NULL } },
  { "Remote Access", { "Network", "RemoteAccess", NULL } },
  { "Remote Controller", { "Utility", NULL } },
  { "Role-Playing Game", { "Game", "RolePlaying", NULL } },
  { "Schedule", { "Office", NULL } },
  { "Shooter Game", { "Game", "Shooter", NULL } },
  { "Shopping List", { "Office", NULL } },
  { "Social Network", { "Network", NULL } },
  { "Speech Recognizer", { "Utility", "Accessibility", NULL } },
  { "Sport Game", { "Game", "SportsGame", NULL } },
  { "Stopwatch", { "Utility", "Clock", NULL } },
  { "Strategy Game", { "Game", "StrategyGame", NULL } },
  { "Task", { "Office", "ProjectManagement", NULL } },
  { "Text Editor", { "Utility", "TextEditor", NULL } },
  { "Text Encryption", { "Utility", NULL } },
  { "Text to Speech", { "Utility", "Accessibility", NULL } },
  { "Time Tracker", { "Office", "ProjectManagement", NULL } },
  { "Timer", { "Utility", "Clock", NULL } },
  { "Translation & Dictionary", { "Office", "Dictionary", NULL } },
  { "Unit Convertor", { "Utility", "Calculator", NULL } },
  { "VPN & Proxy", { "Network", NULL } },
  { "Visual Novel", { "Game", "AdventureGame", NULL } },
  { "Voice & Video Chat", { "Network", "VideoConference", NULL } },
  { "Volume", { "AudioVideo", "Audio", "Mixer" } },
  { "Wallet", { "Office", "Finance", NULL } },
  { "Wallpaper", { "Settings", "DesktopSettings", NULL } },
  { "Weather", { "Utility", NULL } },
  { "Word Game", { "Game", "LogicGame", NULL } },
  { "Workout", { "Utility", NULL } },
};

static void
add_unique (GPtrArray *out, const char *name)
{
  for (guint i = 0; i < out->len; i++)
    if (g_str_equal (g_ptr_array_index (out, i), name))
      return;
  g_ptr_array_add (out, (gpointer) name);
}

gboolean
fdroid_categories_map (const char *fdroid_category, GPtrArray *out)
{
  for (gsize i = 0; i < G_N_ELEMENTS (table); i++) {
    if (!g_str_equal (table[i].fdroid, fdroid_category))
      continue;
    for (gsize j = 0; j < G_N_ELEMENTS (table[i].freedesktop) && table[i].freedesktop[j] != NULL; j++)
      add_unique (out, table[i].freedesktop[j]);
    return TRUE;
  }
  return FALSE;
}

void
fdroid_categories_fallback (GPtrArray *out)
{
  if (out->len == 0)
    add_unique (out, "Utility");
}
