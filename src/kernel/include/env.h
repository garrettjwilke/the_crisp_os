/*
 * the crisp kernel — POSIX environment variable store
 */
#ifndef THE_CRISP_ENV_H
#define THE_CRISP_ENV_H

#include <stddef.h>

#define ENV_MAX_VARS 32
#define ENV_KEY_MAX  24
#define ENV_VAL_MAX  96

void        env_init(void);
const char *env_get(const char *key);
int         env_set(const char *key, const char *val);
int         env_unset(const char *key);
int         env_at(int index, char *key_out, size_t kcap, char *val_out, size_t vcap);

#endif /* THE_CRISP_ENV_H */
