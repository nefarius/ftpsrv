# Changes in this fork

This tree tracks [ps5-payload-dev/ftpsrv](https://github.com/ps5-payload-dev/ftpsrv) [v0.23](https://github.com/ps5-payload-dev/ftpsrv/releases/tag/v0.23) and adds the behaviour below. Upstream v0.23 already includes kernel offsets for firmware 14.00 through 14.23, active-mode transfers, `PASV`/`PORT` switching, FTP bounce rejection, `APPE` creating a missing file, and partial-transfer recovery. Releases of this fork are tagged `v<upstream>-nefarius.N` (for example `v0.23-nefarius.1`).

Uploads to the app sandbox, an M.2 drive, and USB still use ordinary writes.

## Protocol and path handling

Control lines are read in bounded chunks and rejected with `500` when they exceed `PATH_MAX + 128` bytes. Paths are normalized: duplicate slashes, `.`, `..`, and a trailing slash are collapsed before the command runs. `REST` rejects a negative or non-numeric offset. `RETR` rejects a directory and a restart offset past EOF.

The server advertises `SIZE`, `REST STREAM`, `UTF8`, `MLST`, `MDTM`, and `EPSV` in addition to `MLSD`, `KILL`, `MTRW`, and `SELF`. `MLSD` accepts an optional path. `SELF ON` and `SELF OFF` set the mode; a bare `SELF` still toggles it.

`DELE`, `RMD`, and `RNTO` reply `250`. `MKD` replies `257` with the created path. `SELF` replies `200`. `MLSD` marks `.` as `cdir` and `..` as `pdir`. A failed `LIST` or `MLSD` data write replies `426` and keeps the control session. `TYPE L` is accepted as binary.

A failed SELF open no longer reports `SIZE_MAX`. `SIZE` rejects a non-regular file.

## Internal SSD uploads

A `STOR` that starts at offset zero on the internal SSD (`bfs` mounted at `/user` from `ssd0.user`, including the `/data` nullfs view of `/user/data`) preallocates with `sceFsBfsExtendFile` and receives from the network while another thread writes. That work is [ps5-payload-dev/ftpsrv#34](https://github.com/ps5-payload-dev/ftpsrv/pull/34) by [owendswang](https://github.com/owendswang). Offset-zero `STOR` truncates the target after the data connection opens, so an overwrite of an existing file uses the same path.

The receive thread reads directly into the writer buffer. `sceFsBfsExtendFile` is looked up with `dlopen` and `dlsym` from `libSceFsInternalForVsh.sprx`. Linking that library in would abort the process before `main` on firmware that does not export the symbol. When the lookup fails, the upload continues with ordinary writes.

Data sockets set `SO_SNDBUF` and `SO_RCVBUF` before `listen` or `connect` so TCP window scaling can be negotiated. Builds use `-O2`.

## Durable internal SSD mutations

`STOR` and `APPE` on the internal SSD flush the file and its parent directory before the command reports success. `RNTO` flushes the source and destination directories, or one directory when both names share a parent. The directory descriptors used for the mutation and the flush are the same ones. A file `fsync` failure, and a directory `fsync` failure other than the three below, is reported as `451`.

A directory `fsync` that returns `EINVAL`, `EOPNOTSUPP`, or `ENOSYS` is treated as success. On a filesystem that rejects directory flushes, the command can still report success without the directory having been synced.

A `STOR` path that ends in `/` is rejected with `EISDIR`, including after a symlink component has been resolved. When either side of a rename ends in `/`, the source must be a directory; that check uses `fstatat` with `AT_SYMLINK_NOFOLLOW` after the path is split.

`APPE` reads the file size after the file is open and, on PS5, locked, so a missing file is not recorded as size zero before open. Error cleanup truncates a partial overwrite down to the bytes known to be on disk and does not extend a file (a `REST` past EOF that received no data keeps the existing length).

## Replacing a running server

On startup the PS5 payload asks any other `ftpsrv.elf` to exit with `SIGTERM`, waits up to five seconds, and sends `SIGKILL` if that pid is still there. The running process handles `SIGTERM` by stopping its listener, waking idle sessions, and waiting up to four seconds for in-flight clients. A transfer that is still running after that window can be cut off. A replacement can take over while a title is running, without a reboot.

`KILL` replies `221` and requests the same stop path. The listener is non-blocking and shares a poll set with the stop pipe, so the accept loop notices the signal. Idle control sessions time out after 300 seconds. At most 32 clients are accepted at once; a further connection receives `421`.
