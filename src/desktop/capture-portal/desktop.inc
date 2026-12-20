// SPDX-License-Identifier: GPL-3.0-or-later
// Included after the request lifecycle helpers in portal.c.
#define FILES "org.freedesktop.impl.portal.FileChooser"
#define SETTINGS "org.freedesktop.impl.portal.Settings"
#define APPEARANCE "org.freedesktop.appearance"
#define SCHEME "color-scheme"

static int choose_file(sd_bus_message *m, void *data, sd_bus_error *error) {
  (void)error;
  struct portal *p = data;
  struct request *r = &p->request;
  const char *handle, *app, *parent, *title, *folder = "", *name = "", *key;
  int directory = 0, multiple = 0;
  char picker[PATH_MAX], patterns[64][258];
  char *args[72] = {picker, (char *)sd_bus_message_get_member(m)};
  size_t n = 7;
  if (!frontend_only(m))
    return -EACCES;
  if (r->call || !p->unlocked || !strcmp(args[1], "SaveFiles"))
    return reply(m, FAILED);
  if (sd_bus_message_read(m, "osss", &handle, &app, &parent, &title) <= 0 ||
      sd_bus_message_enter_container(m, 'a', "{sv}") <= 0)
    return -EINVAL;
  int rc;
  while ((rc = sd_bus_message_enter_container(m, 'e', "sv")) > 0) {
    if (sd_bus_message_read(m, "s", &key) <= 0)
      return -EINVAL;
    if (!strcmp(key, "directory") || !strcmp(key, "multiple")) {
      if (sd_bus_message_read(m, "v", "b",
                              !strcmp(key, "directory") ? &directory
                                                        : &multiple) <= 0)
        return -EINVAL;
    } else if (!strcmp(key, "current_name")) {
      if (sd_bus_message_read(m, "v", "s", &name) <= 0)
        return -EINVAL;
    } else if (!strcmp(key, "current_folder")) {
      size_t len;
      const void *bytes;
      if (sd_bus_message_enter_container(m, 'v', "ay") <= 0 ||
          sd_bus_message_read_array(m, 'y', &bytes, &len) <= 0 || !len ||
          strnlen(bytes, len) != len - 1 ||
          sd_bus_message_exit_container(m) < 0)
        return -EINVAL;
      folder = bytes;
    } else if (!strcmp(key, "filters")) {
      if (sd_bus_message_enter_container(m, 'v', "a(sa(us))") <= 0 ||
          sd_bus_message_enter_container(m, 'a', "(sa(us))") <= 0)
        return -EINVAL;
      while (sd_bus_message_enter_container(m, 'r', "sa(us)") > 0) {
        if (sd_bus_message_skip(m, "s") <= 0 ||
            sd_bus_message_enter_container(m, 'a', "(us)") <= 0)
          return -EINVAL;
        unsigned type;
        const char *pattern;
        while (sd_bus_message_read(m, "(us)", &type, &pattern) > 0) {
          if (type > 1 || n >= 71 || strlen(pattern) > 256)
            return reply(m, FAILED);
          args[n] = patterns[n - 7];
          snprintf(args[n++], 258, "%u%s", type, pattern);
        }
        if (sd_bus_message_exit_container(m) < 0 ||
            sd_bus_message_exit_container(m) < 0)
          return -EINVAL;
      }
      if (sd_bus_message_exit_container(m) < 0 ||
          sd_bus_message_exit_container(m) < 0)
        return -EINVAL;
    } else if (sd_bus_message_skip(m, "v") <= 0)
      return -EINVAL;
    if (sd_bus_message_exit_container(m) < 0)
      return -EINVAL;
  }
  if (rc < 0 || sd_bus_message_exit_container(m) < 0)
    return -EINVAL;
  snprintf(picker, sizeof picker, "%s", p->picker);
  strcpy(strrchr(picker, '/'), "/tam-file-portal-picker");
  args[2] = directory ? "1" : "0";
  args[3] = multiple ? "1" : "0";
  args[4] = (char *)folder;
  args[5] = (char *)name;
  args[6] = (char *)title;
  r->operation = FILE_PICK;
  r->call = sd_bus_message_ref(m);
  r->deadline = now_ms() + 600000;
  if (sd_bus_add_object_vtable(p->bus, &r->slot, handle,
                               "org.freedesktop.impl.portal.Request",
                               request_vtable, r) < 0 ||
      !start_child(r, args))
    finish_request(r, FAILED);
  return 1;
}
static bool path_uri(char *, size_t, const char *);
static void file_reply(struct request *r, char *bytes, size_t len) {
  sd_bus_message *out = NULL;
  if (bytes[len - 1] || sd_bus_message_new_method_return(r->call, &out) < 0 ||
      sd_bus_message_append(out, "u", 0U) < 0 ||
      sd_bus_message_open_container(out, 'a', "{sv}") < 0 ||
      sd_bus_message_open_container(out, 'e', "sv") < 0 ||
      sd_bus_message_append(out, "s", "uris") < 0 ||
      sd_bus_message_open_container(out, 'v', "as") < 0 ||
      sd_bus_message_open_container(out, 'a', "s") < 0)
    goto fail;
  for (char *path = bytes; path < bytes + len; path += strlen(path) + 1) {
    char uri[3 * PATH_MAX + 8];
    if (*path != '/' || !path_uri(uri, sizeof uri, path) ||
        sd_bus_message_append(out, "s", uri) < 0)
      goto fail;
  }
  for (int i = 0; i < 4; i++)
    if (sd_bus_message_close_container(out) < 0)
      goto fail;
  if (sd_bus_send(NULL, out, NULL) < 0)
    goto fail;
  sd_bus_message_unref(out);
  clear_request(r);
  return;
fail:
  sd_bus_message_unref(out);
  finish_request(r, FAILED);
}
static unsigned scheme;
static uint64_t next_theme;
static void refresh_theme(sd_bus *bus) {
  if (now_ms() < next_theme)
    return;
  next_theme = now_ms() + 1500;
  const char *state = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
  char path[PATH_MAX], line[256];
  if (!state && !home)
    return;
  snprintf(path, sizeof path, "%s%s/tamlinux/current/theme/colors.toml",
           state ? state : home, state ? "" : "/.local/state");
  FILE *f = fopen(path, "re");
  if (!f)
    return;
  unsigned value = 0;
  while (fgets(line, sizeof line, f)) {
    char mode[16];
    if (sscanf(line, " mode = \"%15[^\"]\"", mode) == 1) {
      value = !strcmp(mode, "dark") ? 1 : !strcmp(mode, "light") ? 2 : 0;
      break;
    }
  }
  fclose(f);
  if (value != scheme) {
    scheme = value;
    sd_bus_emit_signal(bus, DESKTOP, SETTINGS, "SettingChanged", "ssv",
                       APPEARANCE, SCHEME, "u", scheme);
  }
}
static int settings_read(sd_bus_message *m, void *data, sd_bus_error *e) {
  (void)data;
  const char *ns, *key;
  refresh_theme(sd_bus_message_get_bus(m));
  if (sd_bus_message_is_method_call(m, SETTINGS, "ReadAll")) {
    bool match = false, empty = true;
    if (sd_bus_message_enter_container(m, 'a', "s") <= 0)
      return -EINVAL;
    while (sd_bus_message_read(m, "s", &ns) > 0) {
      empty = false;
      size_t n = strlen(ns);
      if (!n || !strcmp(ns, APPEARANCE) ||
          (ns[n - 1] == '*' && !strncmp(ns, APPEARANCE, n - 1)))
        match = true;
    }
    if (!empty && !match)
      return sd_bus_reply_method_return(m, "a{sa{sv}}", 0);
    return sd_bus_reply_method_return(m, "a{sa{sv}}", 1, APPEARANCE, 1, SCHEME,
                                      "u", scheme);
  }
  if (sd_bus_message_read(m, "ss", &ns, &key) <= 0)
    return -EINVAL;
  if (strcmp(ns, APPEARANCE) || strcmp(key, SCHEME))
    return sd_bus_error_set_const(e, "org.freedesktop.portal.Error.NotFound",
                                  "Unknown setting");
  return sd_bus_reply_method_return(m, "v", "u", scheme);
}
static const sd_bus_vtable files_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("OpenFile", "osssa{sv}", "ua{sv}", choose_file,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("SaveFile", "osssa{sv}", "ua{sv}", choose_file,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("SaveFiles", "osssa{sv}", "ua{sv}", choose_file,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END};
static const sd_bus_vtable settings_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Read", "ss", "v", settings_read, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("ReadAll", "as", "a{sa{sv}}", settings_read,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_SIGNAL("SettingChanged", "ssv", 0),
    SD_BUS_PROPERTY("version", "u", property, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_VTABLE_END};
