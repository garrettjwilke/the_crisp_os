/* /bin/file — determine file type by magic bytes and content */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <ctype.h>

static void describe_file(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0) {
        printf("%s: cannot open (no such file)\n", path);
        return;
    }
    if (S_ISDIR(st.st_mode)) {
        printf("%s: directory\n", path);
        return;
    }
    if (st.st_size == 0) {
        printf("%s: empty\n", path);
        return;
    }

    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        printf("%s: cannot open\n", path);
        return;
    }
    unsigned char buf[512];
    ssize_t n = read(fd, buf, sizeof(buf));
    close(fd);
    if (n <= 0) {
        printf("%s: empty\n", path);
        return;
    }

    if (n >= 16 && memcmp(buf, "CRX1", 4) == 0) {
        uint32_t flags = ((uint32_t)buf[4] << 24) | ((uint32_t)buf[5] << 16) |
                         ((uint32_t)buf[6] << 8) | buf[7];
        printf("%s: the crisp OS CRX1 %s executable\n", path,
               (flags & 1U) ? "GUI" : "CLI");
        return;
    }
    if (n >= 4 && buf[0] == 0x7F && memcmp(buf + 1, "ELF", 3) == 0) {
        printf("%s: ELF executable/object\n", path);
        return;
    }
    if (n >= 8 && buf[0] == 0x89 && memcmp(buf + 1, "PNG\r\n\x1a\n", 7) == 0) {
        printf("%s: PNG image data\n", path);
        return;
    }
    if (n >= 3 && buf[0] == 0xFF && buf[1] == 0xD8 && buf[2] == 0xFF) {
        printf("%s: JPEG image data\n", path);
        return;
    }
    if (n >= 6 && (memcmp(buf, "GIF87a", 6) == 0 || memcmp(buf, "GIF89a", 6) == 0)) {
        printf("%s: GIF image data\n", path);
        return;
    }
    if (n >= 4 && memcmp(buf, "PK\x03\x04", 4) == 0) {
        printf("%s: ZIP / EPUB archive\n", path);
        return;
    }
    if (n >= 2 && buf[0] == 'B' && buf[1] == 'M') {
        printf("%s: PC bitmap (BMP)\n", path);
        return;
    }
    if (n >= 512 && buf[510] == 0x55 && buf[511] == 0xAA) {
        printf("%s: FAT filesystem / MBR disk image\n", path);
        return;
    }
    if (n >= 2 && buf[0] == 'E' && buf[1] == 'R') {
        printf("%s: Apple Partition Map disk image\n", path);
        return;
    }
    if (n >= 4 && memcmp(buf, "CRSP", 4) == 0) {
        printf("%s: crispfs filesystem image\n", path);
        return;
    }
    if (n >= 2 && buf[0] == '#' && buf[1] == '!') {
        char interp[64];
        size_t i = 2, k = 0;
        while (i < (size_t)n && (buf[i] == ' ' || buf[i] == '\t')) i++;
        while (i < (size_t)n && buf[i] != '\n' && buf[i] != '\r' && k + 1 < sizeof(interp))
            interp[k++] = (char)buf[i++];
        interp[k] = '\0';
        printf("%s: %s script, ASCII text executable\n", path, interp[0] ? interp : "shell");
        return;
    }

    int is_text = 1;
    for (ssize_t i = 0; i < n; i++) {
        unsigned char c = buf[i];
        if (c == 0 || (c < 0x09) || (c > 0x0D && c < 0x20 && c != 0x1B)) {
            is_text = 0;
            break;
        }
    }
    printf("%s: %s\n", path, is_text ? "ASCII text" : "data");
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        puts("usage: file <path>...");
        return 1;
    }
    for (int i = 1; i < argc; i++)
        describe_file(argv[i]);
    return 0;
}
