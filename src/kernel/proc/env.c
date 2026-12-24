/*
 * the crisp kernel — POSIX environment variable table
 */
#include "crisp.h"
#include "env.h"
#include "kstring.h"

typedef struct {
    bool used;
    char key[ENV_KEY_MAX];
    char val[ENV_VAL_MAX];
} env_var_t;

static env_var_t g_env[ENV_MAX_VARS];

void env_init(void)
{
    kmemset(g_env, 0, sizeof(g_env));
    env_set("PATH",         "/bin:/usr/bin:/mnt/bin");
    env_set("HOME",         "/");
    env_set("SHELL",        "/bin/sh");
    env_set("TERM",         "vt100");
    env_set("USER",         "the crisp");
    env_set("OS",           "the crisp");
    env_set("HOME_MOUNTED", "0");
}

const char *env_get(const char *key)
{
    if (!key || !key[0])
        return NULL;
    for (int i = 0; i < ENV_MAX_VARS; i++) {
        if (g_env[i].used && kstrcmp(g_env[i].key, key) == 0)
            return g_env[i].val;
    }
    return NULL;
}

int env_set(const char *key, const char *val)
{
    if (!key || !key[0] || !val)
        return -1;
    int free_slot = -1;
    for (int i = 0; i < ENV_MAX_VARS; i++) {
        if (g_env[i].used && kstrcmp(g_env[i].key, key) == 0) {
            kstrncpy(g_env[i].val, val, ENV_VAL_MAX - 1);
            g_env[i].val[ENV_VAL_MAX - 1] = '\0';
            return 0;
        }
        if (!g_env[i].used && free_slot < 0)
            free_slot = i;
    }
    if (free_slot < 0)
        return -1;
    g_env[free_slot].used = true;
    kstrncpy(g_env[free_slot].key, key, ENV_KEY_MAX - 1);
    g_env[free_slot].key[ENV_KEY_MAX - 1] = '\0';
    kstrncpy(g_env[free_slot].val, val, ENV_VAL_MAX - 1);
    g_env[free_slot].val[ENV_VAL_MAX - 1] = '\0';
    return 0;
}

int env_unset(const char *key)
{
    if (!key)
        return -1;
    for (int i = 0; i < ENV_MAX_VARS; i++) {
        if (g_env[i].used && kstrcmp(g_env[i].key, key) == 0) {
            g_env[i].used = false;
            return 0;
        }
    }
    return -1;
}

int env_at(int index, char *key_out, size_t kcap, char *val_out, size_t vcap)
{
    int seen = 0;
    for (int i = 0; i < ENV_MAX_VARS; i++) {
        if (!g_env[i].used)
            continue;
        if (seen == index) {
            if (key_out && kcap) {
                kstrncpy(key_out, g_env[i].key, kcap - 1);
                key_out[kcap - 1] = '\0';
            }
            if (val_out && vcap) {
                kstrncpy(val_out, g_env[i].val, vcap - 1);
                val_out[vcap - 1] = '\0';
            }
            return 0;
        }
        seen++;
    }
    return -1;
}
