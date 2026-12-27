/* OpenSSH Ed25519 key, authorized_keys, and salted password helpers */
#include "ssh_keys.h"
#include "ssh_buf.h"
#include "monocypher.h"
#include "monocypher-ed25519.h"
#include "sha256.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>

void ssh_rand(void *out, size_t len)
{
#ifdef __m68k__
    if (getrandom(out, len, 0) == (ssize_t)len)
        return;
#endif
    {
        int fd = open("/dev/urandom", O_RDONLY);
        uint8_t *p = (uint8_t *)out;
        size_t got = 0;
        if (fd >= 0) {
            while (got < len) {
                ssize_t r = read(fd, p + got, len - got);
                if (r <= 0)
                    break;
                got += (size_t)r;
            }
            close(fd);
        }
    }
}

void ssh_key_generate(uint8_t sk[64], uint8_t pk[32])
{
    uint8_t seed[32];
    ssh_rand(seed, sizeof(seed));
    crypto_ed25519_key_pair(sk, pk, seed);
    crypto_wipe(seed, sizeof(seed));
}

size_t ssh_pubkey_encode(const uint8_t pk[32], uint8_t out[64])
{
    ssh_wbuf_t wb;
    ssh_wb_init(&wb, out, 64);
    ssh_wb_cstr(&wb, "ssh-ed25519");
    ssh_wb_str(&wb, pk, 32);
    return wb.len;
}

int ssh_pubkey_decode(const uint8_t *blob, size_t len, uint8_t pk[32])
{
    ssh_rbuf_t rb;
    char algo[32];
    const uint8_t *kp = NULL;
    size_t klen = 0;

    ssh_rb_init(&rb, blob, len);
    if (ssh_rb_cstr(&rb, algo, sizeof(algo)) != 0 || strcmp(algo, "ssh-ed25519") != 0)
        return -1;
    if (ssh_rb_str(&rb, &kp, &klen) != 0 || klen != 32)
        return -1;
    memcpy(pk, kp, 32);
    return 0;
}

void ssh_pubkey_fingerprint(const uint8_t pk[32], char *out, size_t cap)
{
    uint8_t blob[64], digest[32];
    size_t blen = ssh_pubkey_encode(pk, blob);
    SHA256_CTX ctx;
    char b64[64];
    size_t n;

    sha256_init(&ctx);
    sha256_update(&ctx, blob, blen);
    sha256_final(&ctx, digest);
    n = ssh_b64_encode(digest, 32, b64, sizeof(b64));
    while (n > 0 && b64[n - 1] == '=')
        b64[--n] = '\0';
    snprintf(out, cap, "SHA256:%s", b64);
}

int ssh_key_save_openssh(const char *priv_path, const uint8_t sk[64],
                         const uint8_t pk[32], const char *comment)
{
    uint8_t pub_blob[64];
    size_t pub_len = ssh_pubkey_encode(pk, pub_blob);
    uint8_t priv_sec[256];
    uint8_t outer[512];
    char b64[768];
    ssh_wbuf_t pb, ob;
    uint8_t check[4];
    uint8_t pad = 1;
    FILE *fp;
    size_t blen, i;
    char pub_path[260];

    if (!comment)
        comment = "crisp@mac68k";

    ssh_rand(check, 4);
    ssh_wb_init(&pb, priv_sec, sizeof(priv_sec));
    ssh_wb_raw(&pb, check, 4);
    ssh_wb_raw(&pb, check, 4);
    ssh_wb_cstr(&pb, "ssh-ed25519");
    ssh_wb_str(&pb, pk, 32);
    ssh_wb_str(&pb, sk, 64);
    ssh_wb_cstr(&pb, comment);
    while ((pb.len & 7U) != 0)
        ssh_wb_u8(&pb, pad++);

    ssh_wb_init(&ob, outer, sizeof(outer));
    ssh_wb_raw(&ob, "openssh-key-v1\0", 15);
    ssh_wb_cstr(&ob, "none");
    ssh_wb_cstr(&ob, "none");
    ssh_wb_str(&ob, "", 0);
    ssh_wb_u32(&ob, 1);
    ssh_wb_str(&ob, pub_blob, pub_len);
    ssh_wb_str(&ob, priv_sec, pb.len);
    if (pb.err || ob.err)
        return -1;

    blen = ssh_b64_encode(outer, ob.len, b64, sizeof(b64));
    fp = fopen(priv_path, "w");
    if (!fp)
        return -1;
    fputs("-----BEGIN OPENSSH PRIVATE KEY-----\n", fp);
    for (i = 0; i < blen; i += 70) {
        size_t chunk = (blen - i > 70) ? 70 : (blen - i);
        fwrite(b64 + i, 1, chunk, fp);
        fputc('\n', fp);
    }
    fputs("-----END OPENSSH PRIVATE KEY-----\n", fp);
    fclose(fp);

    snprintf(pub_path, sizeof(pub_path), "%s.pub", priv_path);
    fp = fopen(pub_path, "w");
    if (fp) {
        ssh_b64_encode(pub_blob, pub_len, b64, sizeof(b64));
        fprintf(fp, "ssh-ed25519 %s %s\n", b64, comment);
        fclose(fp);
    }
    crypto_wipe(priv_sec, sizeof(priv_sec));
    crypto_wipe(outer, sizeof(outer));
    return 0;
}

int ssh_key_load_openssh(const char *priv_path, uint8_t sk[64], uint8_t pk[32])
{
    FILE *fp = fopen(priv_path, "r");
    char b64[1024];
    char line[128];
    uint8_t raw[768];
    size_t blen = 0;
    int in_body = 0, rlen;
    ssh_rbuf_t rb, pb;
    uint8_t magic[15];
    char cipher[32], kdf[32], algo[32];
    const uint8_t *p;
    size_t plen;
    uint32_t nkeys, c1, c2;

    if (!fp)
        return -1;
    while (fgets(line, (int)sizeof(line), fp)) {
        if (strncmp(line, "-----BEGIN OPENSSH PRIVATE KEY-----", 35) == 0) {
            in_body = 1;
            continue;
        }
        if (strncmp(line, "-----END OPENSSH PRIVATE KEY-----", 33) == 0)
            break;
        if (in_body) {
            size_t ln = strlen(line);
            if (blen + ln < sizeof(b64) - 1) {
                memcpy(b64 + blen, line, ln);
                blen += ln;
            }
        }
    }
    fclose(fp);
    b64[blen] = '\0';
    if (!in_body || blen == 0)
        return -1;

    rlen = ssh_b64_decode(b64, blen, raw, sizeof(raw));
    if (rlen < 32)
        return -1;

    ssh_rb_init(&rb, raw, (size_t)rlen);
    if (ssh_rb_raw(&rb, magic, 15) != 0 || memcmp(magic, "openssh-key-v1\0", 15) != 0)
        return -1;
    if (ssh_rb_cstr(&rb, cipher, sizeof(cipher)) != 0 || strcmp(cipher, "none") != 0)
        return -1;
    if (ssh_rb_cstr(&rb, kdf, sizeof(kdf)) != 0 || strcmp(kdf, "none") != 0)
        return -1;
    if (ssh_rb_str(&rb, &p, &plen) != 0)
        return -1;
    nkeys = ssh_rb_u32(&rb);
    if (rb.err || nkeys < 1)
        return -1;
    /* Skip public key blob */
    if (ssh_rb_str(&rb, &p, &plen) != 0)
        return -1;
    /* Read private section */
    if (ssh_rb_str(&rb, &p, &plen) != 0)
        return -1;

    ssh_rb_init(&pb, p, plen);
    c1 = ssh_rb_u32(&pb);
    c2 = ssh_rb_u32(&pb);
    if (pb.err || c1 != c2)
        return -1;
    if (ssh_rb_cstr(&pb, algo, sizeof(algo)) != 0 || strcmp(algo, "ssh-ed25519") != 0)
        return -1;
    if (ssh_rb_str(&pb, &p, &plen) != 0 || plen != 32)
        return -1;
    memcpy(pk, p, 32);
    if (ssh_rb_str(&pb, &p, &plen) != 0 || plen != 64)
        return -1;
    memcpy(sk, p, 64);
    crypto_wipe(raw, sizeof(raw));
    return 0;
}

int ssh_authorized_keys_has(const char *path, const uint8_t pk[32])
{
    FILE *fp = fopen(path, "r");
    char line[512];
    int found = 0;

    if (!fp)
        return 0;
    while (fgets(line, (int)sizeof(line), fp)) {
        char *sp, *end;
        uint8_t blob[128], cand[32];
        int blen;
        if (strncmp(line, "ssh-ed25519 ", 12) != 0)
            continue;
        sp = line + 12;
        while (*sp == ' ' || *sp == '\t')
            sp++;
        end = sp;
        while (*end && *end != ' ' && *end != '\t' && *end != '\r' && *end != '\n')
            end++;
        blen = ssh_b64_decode(sp, (size_t)(end - sp), blob, sizeof(blob));
        if (blen > 0 && ssh_pubkey_decode(blob, (size_t)blen, cand) == 0) {
            if (crypto_verify32(cand, pk) == 0) {
                found = 1;
                break;
            }
        }
    }
    fclose(fp);
    return found;
}

static void hash_password(const uint8_t salt[16], const char *pw, uint8_t out[32])
{
    SHA256_CTX ctx;
    int i;
    sha256_init(&ctx);
    sha256_update(&ctx, salt, 16);
    sha256_update(&ctx, (const BYTE *)pw, strlen(pw));
    sha256_final(&ctx, out);
    /* Light stretching (256 rounds, fast on 68000 while resisting raw lookup) */
    for (i = 0; i < 256; i++) {
        sha256_init(&ctx);
        sha256_update(&ctx, salt, 16);
        sha256_update(&ctx, out, 32);
        sha256_final(&ctx, out);
    }
}

int ssh_passwd_set(const char *path, const char *password)
{
    uint8_t salt[16], digest[32];
    char sb64[32], db64[64];
    FILE *fp;

    ssh_rand(salt, sizeof(salt));
    hash_password(salt, password, digest);
    ssh_b64_encode(salt, 16, sb64, sizeof(sb64));
    ssh_b64_encode(digest, 32, db64, sizeof(db64));
    fp = fopen(path, "w");
    if (!fp)
        return -1;
    fprintf(fp, "%s:%s\n", sb64, db64);
    fclose(fp);
    return 0;
}

int ssh_passwd_verify(const char *path, const char *password)
{
    FILE *fp = fopen(path, "r");
    char line[160], *colon;
    uint8_t salt[16], want[32], got[32];

    if (!fp || !password)
        return 0;
    if (!fgets(line, (int)sizeof(line), fp)) {
        fclose(fp);
        return 0;
    }
    fclose(fp);
    colon = strchr(line, ':');
    if (!colon)
        return 0;
    *colon++ = '\0';
    if (ssh_b64_decode(line, strlen(line), salt, sizeof(salt)) != 16)
        return 0;
    if (ssh_b64_decode(colon, strlen(colon), want, sizeof(want)) != 32)
        return 0;
    hash_password(salt, password, got);
    return crypto_verify32(want, got) == 0 ? 1 : 0;
}
