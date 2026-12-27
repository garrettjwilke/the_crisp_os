/*
 * the crisp kernel — POSIX environment variable store
 */
#ifndef THE_CRISP_ENV_H
#define THE_CRISP_ENV_H

#include <stddef.h>
#include <stdbool.h>

#define ENV_MAX_VARS 16
#define ENV_KEY_MAX  24
#define ENV_VAL_MAX  96

typedef struct {
    bool used;
    char key[ENV_KEY_MAX];
    char val[ENV_VAL_MAX];
} env_var_t;

void        env_init(void);
void        env_copy(env_var_t *dst, const env_var_t *src);
const char *env_get(const char *key);
int         env_set(const char *key, const char *val);
int         env_unset(const char *key);
int         env_at(int index, char *key_out, size_t kcap, char *val_out, size_t vcap);

#endif /* THE_CRISP_ENV_H */
