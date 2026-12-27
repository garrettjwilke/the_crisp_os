/*
 * Multi-call entry point for ssh / sshd / ssh-keygen
 */
#include "ssh_keys.h"
#include "monocypher.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef __m68k__
#include <crisp_help.h>
#include <crisp_config.h>
#endif

int cmd_ssh(int argc, char **argv);
int cmd_sshd(int argc, char **argv);

static int cmd_keygen(int argc, char **argv)
{
    char path[256], dir[256], fp[80];
    const char *out_path = NULL;
    uint8_t sk[64], pk[32];
    int i;
    char *slash;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-f") == 0 && i + 1 < argc)
            out_path = argv[++i];
    }
    if (!out_path) {
        const char *home = getenv("HOME");
        snprintf(path, sizeof(path), "%s/.ssh/id_ed25519",
                 (home && home[0]) ? home : "/home");
        out_path = path;
    }

    strncpy(dir, out_path, sizeof(dir) - 1);
    dir[sizeof(dir) - 1] = '\0';
    slash = strrchr(dir, '/');
    if (slash && slash > dir) {
        *slash = '\0';
#ifdef __m68k__
        crisp_config_mkdirs(dir);
#else
        mkdir(dir, 0700);
#endif
    }

    printf("Generating Ed25519 key pair...\n");
    ssh_key_generate(sk, pk);
    if (ssh_key_save_openssh(out_path, sk, pk, "crisp@mac68k") != 0) {
        fprintf(stderr, "ssh-keygen: failed to write %s\n", out_path);
        crypto_wipe(sk, sizeof(sk));
        return 1;
    }
    ssh_pubkey_fingerprint(pk, fp, sizeof(fp));
    crypto_wipe(sk, sizeof(sk));
    printf("Saved %s and %s.pub\n", out_path, out_path);
    printf("Fingerprint: %s\n", fp);
    return 0;
}

int main(int argc, char **argv)
{
    const char *bn = (argc > 0 && argv[0]) ? strrchr(argv[0], '/') : NULL;
    bn = bn ? (bn + 1) : ((argc > 0 && argv[0]) ? argv[0] : "ssh");

#ifdef __m68k__
    if (crisp_maybe_help(argc, argv, "crisp-ssh"))
        return 0;
#endif

    if (strcmp(bn, "sshd") == 0)
        return cmd_sshd(argc, argv);
    if (strcmp(bn, "ssh-keygen") == 0)
        return cmd_keygen(argc, argv);
    if (argc > 1 && strcmp(argv[1], "sshd") == 0)
        return cmd_sshd(argc - 1, argv + 1);
    if (argc > 1 && strcmp(argv[1], "keygen") == 0)
        return cmd_keygen(argc - 1, argv + 1);
    return cmd_ssh(argc, argv);
}
