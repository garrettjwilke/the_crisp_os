# ssh / sshd / ssh-keygen
> Modern OpenSSH-compatible SSH-2 client and server (`curve25519-sha256`, `ssh-ed25519`, `chacha20-poly1305@openssh.com`).

- **Connect out from the crisp OS**:
  `ssh user@host`
  `ssh -p 2222 user@host "uname -a"`
  Press `~.` on a new line to disconnect.

- **Generate an Ed25519 key pair**:
  `ssh-keygen` (writes `/home/.ssh/id_ed25519` and `.pub`)

- **Connect in from another computer**:
  Manage `sshd` (Start / Stop / Restart, Automatic vs Manual startup, port, password login) in **Settings -> SSH** or from the Corner Status Panel.
  Set a login password with `sshd --set-password`, or add your public key to `/home/.ssh/authorized_keys`.
