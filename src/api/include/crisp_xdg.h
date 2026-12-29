/* the crisp OS — XDG path helpers, MIME lookup, and file opening */
#ifndef THE_CRISP_XDG_H
#define THE_CRISP_XDG_H

#include <stddef.h>

int crisp_xdg_home(char *out, size_t cap);
int crisp_xdg_config(char *out, size_t cap);
int crisp_xdg_data(char *out, size_t cap);
int crisp_xdg_cache(char *out, size_t cap);
int crisp_xdg_bin(char *out, size_t cap);

/* First-run user/home setup helpers shared by /bin/setup and /bin/crisp-setup. */
int crisp_setup_normalize_username(const char *in, char *out, size_t cap);
int crisp_setup_create_home(const char *user, int start_desktop);

int mime_type_for_path(const char *path, char *out, size_t cap);
int mime_default_app(const char *mime, char *out, size_t cap);
int crisp_open_file(const char *path);

#endif
