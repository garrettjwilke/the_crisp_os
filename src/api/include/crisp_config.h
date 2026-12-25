/* the crisp OS — ~/.config key/value helpers */
#ifndef THE_CRISP_CONFIG_H
#define THE_CRISP_CONFIG_H

#include <stddef.h>

/* Build $XDG_CONFIG_HOME/<rel> (or $HOME/.config/<rel>) into out. */
int crisp_config_path(const char *rel, char *out, size_t cap);

/* Read key=value from a config file. Returns 0 on success. */
int crisp_config_get(const char *path, const char *key, char *val, size_t cap);

/* Write a complete config file (creates parent dirs as needed). */
int crisp_config_write(const char *path, const char *contents);

int crisp_config_mkdirs(const char *dir);

/* Set or replace a key=value line in a config file. */
int crisp_config_set(const char *path, const char *key, const char *val);

/* Build ~/.config/<app>/<rel> into out. */
int crisp_config_app_path(const char *app, const char *rel, char *out, size_t cap);

#endif
