/* Host tests for path, line, I/O, SELF, and SHA-256 helpers. */
#include "cmd.h"
#include "io.h"
#include "self.h"
#include "sha256.h"
#include "srv.h"

#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

static int g_fails;

#define CHECK(cond, name) do { \
    if (cond) printf("  [PASS] %s\n", name); \
    else { printf("  [FAIL] %s\n", name); g_fails++; } \
} while (0)

static void
write_file(const char *path, const void *data, size_t n) {
  int fd = open(path, O_CREAT | O_TRUNC | O_WRONLY, 0644);
  if(fd < 0 || write(fd, data, n) != (ssize_t)n) {
    perror(path);
    exit(1);
  }
  close(fd);
}

static void
test_abspath(void) {
  ftp_env_t env;
  char out[PATH_MAX];
  char longpath[PATH_MAX + 8];

  memset(&env, 0, sizeof(env));
  strcpy(env.cwd, "/data/models");

  CHECK(ftp_abspath(&env, out, sizeof(out), "foo") == 0 &&
	!strcmp(out, "/data/models/foo"),
	"ftp_abspath joins a relative path");
  CHECK(ftp_abspath(&env, out, sizeof(out), "/data//models/./bar/") == 0 &&
	!strcmp(out, "/data/models/bar"),
	"ftp_abspath collapses slashes, dots, and a trailing slash");
  CHECK(ftp_abspath(&env, out, sizeof(out), "..") == 0 &&
	!strcmp(out, "/data"),
	"ftp_abspath resolves ..");
  CHECK(ftp_abspath(&env, out, sizeof(out), "/../..") == 0 &&
	!strcmp(out, "/"),
	"ftp_abspath clamps .. at root");

  memset(longpath, 'a', sizeof(longpath) - 1);
  longpath[0] = '/';
  longpath[sizeof(longpath) - 1] = '\0';
  CHECK(ftp_abspath(&env, out, sizeof(out), longpath) != 0 && errno == ENAMETOOLONG,
	"ftp_abspath rejects a path that does not fit in PATH_MAX");
}

static void
test_readline(void) {
  ftp_env_t env;
  char line[FTP_MAX_LINE + 1];
  int sv[2];
  char longline[FTP_MAX_LINE + 8];

  memset(&env, 0, sizeof(env));
  CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0, "socketpair for readline");
  env.active_fd = sv[0];

  CHECK(write(sv[1], "USER anonymous\r\n", 16) == 16, "write CRLF line");
  CHECK(ftp_readline(&env, line, sizeof(line)) == 1 && !strcmp(line, "USER anonymous"),
	"ftp_readline strips CRLF");

  CHECK(write(sv[1], "NOOP\n", 5) == 5, "write LF line");
  CHECK(ftp_readline(&env, line, sizeof(line)) == 1 && !strcmp(line, "NOOP"),
	"ftp_readline accepts a bare LF");

  CHECK(write(sv[1], "PWD\r\nCWD /\r\n", 12) == 12, "write two lines");
  CHECK(ftp_readline(&env, line, sizeof(line)) == 1 && !strcmp(line, "PWD"),
	"ftp_readline returns the first buffered line");
  CHECK(ftp_readline(&env, line, sizeof(line)) == 1 && !strcmp(line, "CWD /"),
	"ftp_readline returns the second buffered line");

  {
    char maxline[FTP_MAX_LINE + 3];
    memset(maxline, 'C', FTP_MAX_LINE);
    maxline[FTP_MAX_LINE] = '\r';
    maxline[FTP_MAX_LINE + 1] = '\n';
    CHECK(write(sv[1], maxline, FTP_MAX_LINE + 2) == FTP_MAX_LINE + 2,
	  "write a maximum-length CRLF line");
    CHECK(ftp_readline(&env, line, sizeof(line)) == 1 && strlen(line) == FTP_MAX_LINE,
	  "ftp_readline accepts a maximum-length CRLF line");
  }

  memset(longline, 'A', sizeof(longline) - 1);
  longline[sizeof(longline) - 1] = '\0';
  CHECK(write(sv[1], longline, sizeof(longline) - 1) == (ssize_t)(sizeof(longline) - 1),
	"write an overlong line");
  CHECK(write(sv[1], "\n", 1) == 1, "terminate overlong line");
  CHECK(ftp_readline(&env, line, sizeof(line)) == -2, "ftp_readline rejects an overlong line");

  env.ctrl_len = 0;
  env.ctrl_pos = 0;
  close(sv[1]);
  CHECK(ftp_readline(&env, line, sizeof(line)) == 0, "ftp_readline reports EOF");
  close(sv[0]);
}

static void
test_active_printf(void) {
  ftp_env_t env;
  int sv[2];
  char buf[8];
  char huge[5000];
  ssize_t n;

  memset(&env, 0, sizeof(env));
  CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0, "socketpair for printf");
  env.active_fd = sv[0];

  CHECK(ftp_active_printf(&env, "200 OK\r\n") == 0, "ftp_active_printf writes a short reply");
  n = read(sv[1], buf, sizeof(buf));
  CHECK(n == 8 && !memcmp(buf, "200 OK\r\n", 8), "ftp_active_printf payload matches");

  memset(huge, 'B', sizeof(huge) - 1);
  huge[sizeof(huge) - 1] = '\0';
  CHECK(ftp_active_printf(&env, "%s", huge) == 0, "ftp_active_printf clamps a truncated reply");
  close(sv[0]);
  close(sv[1]);
}

static void
test_io(void) {
  int sv[2];
  char in[] = "abcdef";
  char out[8] = {0};
  int pipefd[2];

  CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0, "socketpair for io");
  CHECK(io_nwrite(sv[0], in, 6) == 0, "io_nwrite writes a full buffer");
  CHECK(io_nread(sv[1], out, 6) == 0 && !memcmp(out, in, 6), "io_nread reads a full buffer");
  close(sv[0]);
  close(sv[1]);

  CHECK(pipe(pipefd) == 0, "pipe for io_ncopy");
  CHECK(write(pipefd[1], in, 6) == 6, "seed pipe");
  close(pipefd[1]);
  CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0, "socketpair for copy dest");
  CHECK(io_ncopy(pipefd[0], sv[0], 6) == 0, "io_ncopy copies exact bytes");
  memset(out, 0, sizeof(out));
  CHECK(read(sv[1], out, 6) == 6 && !memcmp(out, in, 6), "io_ncopy payload matches");
  close(pipefd[0]);
  close(sv[0]);
  close(sv[1]);
}

static void
test_self(void) {
  char dir[] = "/tmp/ftpsrv-self-XXXXXX";
  char path[128];
  unsigned char junk[8] = {1,2,3,4,5,6,7,8};
  self_head_t head;
  Elf64_Ehdr ehdr;
  Elf64_Phdr phdr;
  unsigned char blob[sizeof(head) + sizeof(ehdr) + sizeof(phdr)];
  size_t elf_size = 0;
  int dfd;

  CHECK(mkdtemp(dir) != NULL, "mkdtemp for SELF fixtures");
  snprintf(path, sizeof(path), "%s/plain.bin", dir);
  write_file(path, junk, sizeof(junk));
  dfd = open(dir, O_RDONLY | O_DIRECTORY);
  CHECK(dfd >= 0, "open SELF fixture directory");
  CHECK(self_probe_at(dfd, "plain.bin", &elf_size) == 0, "self_probe_at rejects a non-SELF file");
  CHECK(self_get_elfsize(path, &elf_size) != 0, "self_get_elfsize fails on a non-SELF file");

  snprintf(path, sizeof(path), "%s/short.self", dir);
  write_file(path, junk, 4);
  CHECK(self_probe_at(dfd, "short.self", &elf_size) == 0, "self_probe_at rejects a truncated header");

  memset(&head, 0, sizeof(head));
  head.magic = 0x11111111;
  snprintf(path, sizeof(path), "%s/bogus.self", dir);
  write_file(path, &head, sizeof(head));
  CHECK(self_probe_at(dfd, "bogus.self", &elf_size) == 0, "self_probe_at rejects a bogus magic");

  memset(&head, 0, sizeof(head));
  memset(&ehdr, 0, sizeof(ehdr));
  memset(&phdr, 0, sizeof(phdr));
  head.magic = SELF_PS5_MAGIC;
  head.num_entries = 0;
  ehdr.e_ident[0] = 0x7f;
  ehdr.e_ident[1] = 'E';
  ehdr.e_ident[2] = 'L';
  ehdr.e_ident[3] = 'F';
  ehdr.e_phoff = sizeof(ehdr);
  ehdr.e_phnum = 1;
  ehdr.e_phentsize = sizeof(phdr);
  phdr.p_offset = 0x40;
  phdr.p_filesz = 0x20;
  memcpy(blob, &head, sizeof(head));
  memcpy(blob + sizeof(head), &ehdr, sizeof(ehdr));
  memcpy(blob + sizeof(head) + sizeof(ehdr), &phdr, sizeof(phdr));
  snprintf(path, sizeof(path), "%s/ok.self", dir);
  write_file(path, blob, sizeof(blob));
  CHECK(self_probe_at(dfd, "ok.self", &elf_size) == 1 && elf_size == 0x60,
	"self_probe_at reports the embedded ELF size");
  CHECK(self_get_elfsize(path, &elf_size) == 0 && elf_size == 0x60,
	"self_get_elfsize reads a synthetic SELF");

  phdr.p_offset = UINT64_MAX - 8;
  phdr.p_filesz = 16;
  memcpy(blob + sizeof(head) + sizeof(ehdr), &phdr, sizeof(phdr));
  snprintf(path, sizeof(path), "%s/overflow.self", dir);
  write_file(path, blob, sizeof(blob));
  CHECK(self_get_elfsize(path, &elf_size) != 0, "self_get_elfsize rejects overflowing segments");

  close(dfd);
  snprintf(path, sizeof(path), "%s/plain.bin", dir); unlink(path);
  snprintf(path, sizeof(path), "%s/short.self", dir); unlink(path);
  snprintf(path, sizeof(path), "%s/bogus.self", dir); unlink(path);
  snprintf(path, sizeof(path), "%s/ok.self", dir); unlink(path);
  snprintf(path, sizeof(path), "%s/overflow.self", dir); unlink(path);
  rmdir(dir);
}

static void
test_sha256(void) {
  SHA256_CTX ctx;
  uint8_t hash[SHA256_BLOCK_SIZE];
  static const uint8_t expect[SHA256_BLOCK_SIZE] = {
    0xba,0x78,0x16,0xbf,0x8f,0x01,0xcf,0xea,0x41,0x41,0x40,0xde,0x5d,0xae,0x22,0x23,
    0xb0,0x03,0x61,0xa3,0x96,0x17,0x7a,0x9c,0xb4,0x10,0xff,0x61,0xf2,0x00,0x15,0xad
  };

  sha256_init(&ctx);
  sha256_update(&ctx, (const uint8_t*)"abc", 3);
  sha256_final(&ctx, hash);
  CHECK(!memcmp(hash, expect, sizeof(expect)), "sha256(\"abc\") matches the FIPS vector");
}

static void
test_poll_and_drain(void) {
  ftp_env_t env;
  char line[64];

  memset(&env, 0, sizeof(env));
  env.active_fd = 9999; /* invalid fd -> POLLNVAL */
  env.data_fd = -1;
  env.passive_fd = -1;
  CHECK(ftp_readline(&env, line, sizeof(line)) == -1,
	"ftp_readline fails cleanly on POLLNVAL instead of spinning");
  CHECK(ftp_drain_clients(100) == 0,
	"ftp_drain_clients returns 0 immediately when no clients are active");
}

int
main(void) {
  printf("path\n");
  test_abspath();
  printf("readline\n");
  test_readline();
  printf("printf\n");
  test_active_printf();
  printf("io\n");
  test_io();
  printf("self\n");
  test_self();
  printf("sha256\n");
  test_sha256();
  printf("poll_and_drain\n");
  test_poll_and_drain();

  if(g_fails) {
    printf("%d check(s) failed\n", g_fails);
    return 1;
  }
  printf("all checks passed\n");
  return 0;
}
