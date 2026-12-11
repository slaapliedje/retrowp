/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The gateway on the network (--tcp-listen): a machine with no serial
   port -- a Vampire -- reaches the Pi over TCP. The test mode every other
   case uses (no flag) takes one connection on loopback and exits; a
   listening gateway must serve one client after another, and a client
   that connects and says nothing must not keep the next one waiting. */
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include "test.h"
#include "offload.h"
#include "gateway_harness.h"

#define TCP_GATEWAY "offload/gateway/odt_gateway.py"

/* A full session: the handshake, the capabilities, the end. */
static void one_session(const char *endpoint)
{
    offload_capabilities caps;

    ASSERT_TRUE(offload_init(endpoint) == WP_OK);
    ASSERT_TRUE(offload_available());
    ASSERT_TRUE(offload_query(&caps) == WP_OK);
    ASSERT_EQ_STR((const char *)caps.gateway_name, "odt-gateway");
    offload_shutdown();
}

void test_gateway_tcp_serves_one_client_after_another(void)
{
    static const char *const args[] = { "--tcp-listen", "127.0.0.1:0", NULL };
    gateway_handle gw;

    ASSERT_TRUE(gateway_start_bin(TCP_GATEWAY, args, &gw) == WP_OK);
    ASSERT_TRUE(gw.port > 0);
    one_session(gw.endpoint);
    one_session(gw.endpoint);       /* the test mode would be gone by now */
    one_session(gw.endpoint);
    gateway_stop(&gw);
}

void test_gateway_tcp_a_silent_client_blocks_no_one(void)
{
    /* A handshake wait far longer than the client's own: served one
       after another, the second client would time out behind the first. */
    static const char *const args[] = { "--tcp-listen", "127.0.0.1:0",
                                        "--hello-timeout-ms", "60000", NULL };
    gateway_handle gw;
    struct sockaddr_in sa;
    int quiet;

    ASSERT_TRUE(gateway_start_bin(TCP_GATEWAY, args, &gw) == WP_OK);
    quiet = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_TRUE(quiet >= 0);
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons((unsigned short)gw.port);
    sa.sin_addr.s_addr = inet_addr("127.0.0.1");
    ASSERT_TRUE(connect(quiet, (struct sockaddr *)&sa, sizeof(sa)) == 0);
    one_session(gw.endpoint);       /* while `quiet` holds its connection */
    close(quiet);
    one_session(gw.endpoint);
    gateway_stop(&gw);
}
