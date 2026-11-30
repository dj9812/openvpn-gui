/* Functional probe driver for http_relay: starts the relay
 * (127.0.0.1:18081 -> 127.0.0.1:18099) and sends two keep-alive requests
 * through it. The python echo server verifies Host/XFF rewriting. */
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <stdio.h>
#include <process.h>

#include "main.h"
#include "http_relay.h"

int
main(void)
{
    http_relay_t *relay = HttpRelayStart(L"127.0.0.1", 18081, L"127.0.0.1", 18099);
    if (!relay)
    {
        printf("relay start failed\n");
        return 1;
    }
    Sleep(300); /* let the listener settle */

    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    SOCKADDR_IN sa = { 0 };
    sa.sin_family = AF_INET;
    sa.sin_port = htons(18081);
    InetPtonA(AF_INET, "127.0.0.1", &sa.sin_addr);
    if (connect(s, (SOCKADDR *)&sa, sizeof(sa)) != 0)
    {
        printf("connect failed %d\n", WSAGetLastError());
        return 1;
    }

    /* two requests on one keep-alive connection */
    const char *req =
        "GET / HTTP/1.1\r\n"
        "Host: 10.250.1.57:18081\r\n"
        "Connection: keep-alive\r\n"
        "\r\n"
        "GET /second HTTP/1.1\r\n"
        "Host: 10.250.1.57:18081\r\n"
        "Connection: close\r\n"
        "\r\n";
    send(s, req, (int)strlen(req), 0);

    char resp[8192] = { 0 };
    int total = 0, n;
    while ((n = recv(s, resp + total, (int)sizeof(resp) - 1 - total, 0)) > 0)
    {
        resp[total + n] = 0;
        printf("probe recv %d bytes\n", n);
        total += n;
        if (strstr(resp, "xff=") && strstr(strstr(resp, "xff=") + 1, "xff="))
        {
            break; /* got both bodies */
        }
    }
    printf("probe recv loop ended (last=%d)\n", n);
    closesocket(s);
    HttpRelayStop(relay);

    /* naive split of the two response bodies */
    char *first = strstr(resp, "host=");
    char *second = first ? strstr(first + 1, "host=") : NULL;
    int pass = first && second
               && strstr(first, "host=127.0.0.1:18099") != NULL
               && strstr(first, "xff=127.0.0.1") != NULL
               && strstr(second, "host=127.0.0.1:18099") != NULL
               && strstr(second, "xff=127.0.0.1") != NULL;
    printf("first: %.80s\n", first ? first : "(none)");
    printf("second: %.80s\n", second ? second : "(none)");
    printf(pass ? "PASS\n" : "FAIL\n");
    return pass ? 0 : 1;
}
