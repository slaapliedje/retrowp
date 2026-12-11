/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_GATEWAY_HARNESS_H
#define WP_GATEWAY_HARNESS_H

#include "types.h"

/* fork/exec helper for driving offload/gateway/mock_gateway (built to
   bin/mock_gateway) from host tests, so test_offload.c can exercise
   engine/src/offload_client.c over a real TCP socket against a real
   (if fixture-backed) peer process -- not just the in-memory framing
   already covered by test_wire.c. */

typedef struct {
    int  pid;         /* -1 once stopped/killed */
    int  port;
    char endpoint[64]; /* "tcp:127.0.0.1:<port>", for offload_init */
} gateway_handle;

/* Spawns bin/mock_gateway with the given extra CLI flags (a NULL-
   terminated array of strings, e.g. {"--delay-ms=500", NULL}; pass NULL
   for no extra flags), waits for it to report its assigned TCP port, and
   fills in handle->endpoint. Returns WP_OK, or WP_ERR if the gateway
   couldn't be started or never reported a port within a few seconds. */
wp_status gateway_start(const char *const *extra_args, gateway_handle *handle);

/* Same as gateway_start, but execs `binary` instead of the hardcoded
   bin/mock_gateway -- lets test_convert.c drive
   offload/gateway/odt_gateway.py (or any other gateway matching the
   same "print a port, then speak the wire protocol" convention) through
   this identical spawn/port-capture/kill machinery. `binary` must be
   directly executable (a compiled binary, or a script with a valid
   #!/usr/bin/env shebang and the executable bit set). */
wp_status gateway_start_bin(const char *binary, const char *const *extra_args, gateway_handle *handle);
/* (A gateway given --serial-rx/--serial-tx prints "serial" instead of a
   port; gateway_start_bin then returns WP_OK with port 0 and an empty
   endpoint, for the caller to fill in with its own end of the line.
   One given --tcp-listen prints "tcp HOST PORT", read as its port.) */

/* SIGKILLs the gateway process immediately and reaps it. Used both as a
   fault-injection tool (simulating a hard crash) and as end-of-test
   cleanup. Safe to call on an already-dead handle. */
void gateway_kill(gateway_handle *handle);

/* Graceful end-of-test cleanup: SIGTERMs and reaps the process if it's
   still running. Safe to call after gateway_kill, or on a gateway that
   already exited on its own (e.g. after its idle-read timeout). */
void gateway_stop(gateway_handle *handle);

#endif /* WP_GATEWAY_HARNESS_H */
