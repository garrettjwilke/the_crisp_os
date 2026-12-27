/* OpenSSH Ed25519 key, authorized_keys, and password helpers */
#ifndef CRISP_SSH_KEYS_H
#define CRISP_SSH_KEYS_H

#include <stdint.h>
#include <stddef.h>

void ssh_rand(void *out, size_t len);
void ssh_key_generate(uint8_t sk[64], uint8_t pk[32]);

/* Encode/decode 51-byte SSH wire public key blob ("ssh-ed25519" + 32B key) */
size_t ssh_pubkey_encode(const uint8_t pk[32], uint8_t out[64]);
int    ssh_pubkey_decode(const uint8_t *blob, size_t len, uint8_t pk[32]);

/* OpenSSH "openssh-key-v1" private key + ".pub" file I/O */
int ssh_key_save_openssh(const char *priv_path, const uint8_t sk[64],
                         const uint8_t pk[32], const char *comment);
int ssh_key_load_openssh(const char *priv_path, uint8_t sk[64], uint8_t pk[32]);

/* Check if 32-byte Ed25519 pubkey is present in authorized_keys file */
int ssh_authorized_keys_has(const char *path, const uint8_t pk[32]);

/* SHA-256 fingerprint string ("SHA256:...") */
void ssh_pubkey_fingerprint(const uint8_t pk[32], char *out, size_t cap);

/* Salted SHA-256 password storage (/home/.config/ssh/passwd) */
int ssh_passwd_set(const char *path, const char *password);
int ssh_passwd_verify(const char *path, const char *password);

#endif
