#ifndef ZSTD_WASI_SOCKET_ADDRESS_H
#define ZSTD_WASI_SOCKET_ADDRESS_H

#include <arpa/inet.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <wasi/__generated_wasip3.h>

static bool zstd_socket_address(const uint8_t *host, uintptr_t length, uint16_t port,
                                sockets_ip_socket_address_t *result) {
    if (!host || !length || length >= 64 || memchr(host, 0, length)) return false;
    char text[64];
    memcpy(text, host, length);
    text[length] = 0;
    uint8_t bytes[16];
    if (inet_pton(AF_INET, text, bytes) == 1) {
        result->tag = SOCKETS_IP_SOCKET_ADDRESS_IPV4;
        result->val.ipv4.port = port;
        result->val.ipv4.address = (sockets_ipv4_address_t){bytes[0], bytes[1], bytes[2], bytes[3]};
        return true;
    }
    if (inet_pton(AF_INET6, text, bytes) == 1) {
        result->tag = SOCKETS_IP_SOCKET_ADDRESS_IPV6;
        result->val.ipv6.port = port;
        result->val.ipv6.flow_info = 0;
        result->val.ipv6.scope_id = 0;
        sockets_ipv6_address_t *ip = &result->val.ipv6.address;
#define PART(i) (((uint16_t)bytes[(i) * 2] << 8) | bytes[(i) * 2 + 1])
        *ip = (sockets_ipv6_address_t){PART(0), PART(1), PART(2), PART(3),
                                        PART(4), PART(5), PART(6), PART(7)};
#undef PART
        return true;
    }
    return false;
}

static int32_t zstd_socket_error(sockets_error_code_t *error) {
    int32_t code = (int32_t)error->tag + 1;
    sockets_error_code_free(error);
    return code;
}

#endif
