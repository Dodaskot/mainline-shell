/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Private headless test helper. The child may create only UNIX sockets. */
#define _GNU_SOURCE
#include <errno.h>
#include <limits.h>
#include <seccomp.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <unistd.h>
int
main (int argc, char **argv)
{
  if (argc < 2 || geteuid () == 0)
    return 77;
  if (close_range (3, UINT_MAX, 0) != 0)
    return 77;
  if (prctl (PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0)
    return 77;
  scmp_filter_ctx filter = seccomp_init (SCMP_ACT_ALLOW);
  if (!filter)
    return 77;
  uint32_t deny = SCMP_ACT_ERRNO (EPERM);
  if (seccomp_rule_add (filter, deny, SCMP_SYS (socket), 1,
                        SCMP_A0 (SCMP_CMP_NE, AF_UNIX))
      || seccomp_rule_add (filter, deny, SCMP_SYS (socketpair), 1,
                           SCMP_A0 (SCMP_CMP_NE, AF_UNIX))
      || seccomp_rule_add (filter, deny, SCMP_SYS (io_uring_setup), 0)
      || seccomp_load (filter))
    return 77;
  seccomp_release (filter);
  if (socket (AF_INET, SOCK_STREAM, 0) != -1 || errno != EPERM
      || socket (AF_INET6, SOCK_DGRAM, 0) != -1 || errno != EPERM)
    return 77;
  int pair[2];
  if (socketpair (AF_UNIX, SOCK_STREAM, 0, pair))
    return 77;
  close (pair[0]);
  close (pair[1]);
  fprintf (stderr, "PASS test process tree confined to local UNIX sockets\n");
  execvp (argv[1], &argv[1]);
  return 127;
}
