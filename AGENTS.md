# ftpsrv

PS5 FTP payload (`ftpsrv-ps5.elf`) for fleet file transfer. Listens on port 2121.

- Layout: root C sources, `tests/c/` host unit tests, `tests/test_ftp.py` protocol suite, `docs/`.
- Companion depends on `MLSD` after `CWD`, `STOR`/`RETR`/`APPE`, `RNFR`/`RNTO`, `DELE`, `MKD`, and `CHMOD`. Keep those commands working for both current and previous payload builds.
- Internal SSD uploads may use BFS preallocation and an async writer. `STOR`/`APPE`/`RNTO` on that filesystem flush the file and parent directory. A missing `sceFsBfsExtendFile` export must not prevent startup.
- `SIGTERM` stops the listener, wakes idle sessions, and drains in-flight clients for a bounded window so a replacement payload can take over.
- Warnings are errors (`-Wall -Wextra -Werror`). Release builds use `-O2`.
- The supported PS5 build is `docker buildx build --output type=local,dest=dist .`.
- Host checks: `make -f Makefile.linux check` (`tests/c` under ASan/UBSan, then `python3 tests/test_ftp.py`).
- Workflow rules: `.cursor/rules/feature-workflow.mdc`. C daemon rules: `.cursor/rules/c-daemon-safety.mdc`.
