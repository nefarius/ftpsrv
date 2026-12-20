/* Copyright (C) 2025 John Törnblom

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.  */

#include <errno.h>
#include <unistd.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "log.h"
#include "srv.h"


static void
on_stop(int sig) {
  (void)sig;
  ftp_stop();
}


int
main(int argc, char* argv[]) {
  uint16_t port = 2121;
  int notify_user = 1;
  int bind_loopback = 0;
  int c;
  char *end = NULL;
  long parsed;

  while((c=getopt(argc, argv, "p:lbh")) != -1) {
    switch(c) {
    case 'p':
      errno = 0;
      parsed = strtol(optarg, &end, 10);
      if(errno || !end || *end || parsed < 1 || parsed > 65535) {
	fprintf(stderr, "invalid port: %s\n", optarg);
	return 1;
      }
      port = (uint16_t)parsed;
      break;

    case 'l':
    case 'b':
      bind_loopback = 1;
      break;

    case 'h':
    default:
      printf("usage: %s [-p PORT] [-l]\n", argv[0]);
      puts("");
      printf("options:");
      printf("    -p PORT    Bind the socket server to the given PORT (default: 2121)\n");
      printf("    -l         Allow serving when only a loopback address is present\n");
      return 1;
    }
  }

  signal(SIGPIPE, SIG_IGN);

  if(ftp_stop_init()) {
    FTP_LOG_PERROR("pipe");
    return 1;
  }

  signal(SIGTERM, on_stop);
  signal(SIGINT, on_stop);
  ftp_set_bind_loopback(bind_loopback);

  while(!ftp_stop_requested()) {
    ftp_serve(port, notify_user);
    notify_user = 0;
    if(!ftp_stop_requested()) {
      sleep(3);
    }
  }

  ftp_drain_clients(4000);

  return 0;
}


/*
  Local Variables:
  c-file-style: "gnu"
  End:
*/
