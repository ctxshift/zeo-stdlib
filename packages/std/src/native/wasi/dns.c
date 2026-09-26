#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wasi/__generated_wasip3.h>

typedef struct { void *handle; int32_t code; uint16_t port; } NativeOpen;
typedef struct { uintptr_t count; int32_t family; int32_t code; } NativeEntry;
typedef struct { ip_name_lookup_list_ip_address_t addresses; size_t next; } Lookup;

enum { ZSTD_DNS_INVALID_NAME = -10001 };

NativeOpen zstd_dns_start(void *loop, const uint8_t *name, uintptr_t length) {
    (void)loop;
    if (!name || !length || length > 253 || memchr(name, 0, length))
        return (NativeOpen){NULL, ZSTD_DNS_INVALID_NAME, 0};
    wasip3_string_t input = {(uint8_t *)name, length};
    ip_name_lookup_list_ip_address_t addresses = {0};
    ip_name_lookup_error_code_t error = {0};
    if (!ip_name_lookup_resolve_addresses(&input, &addresses, &error)) {
        int32_t code = error.tag == IP_NAME_LOOKUP_ERROR_CODE_INVALID_ARGUMENT
            ? ZSTD_DNS_INVALID_NAME : (int32_t)error.tag + 1;
        ip_name_lookup_error_code_free(&error);
        return (NativeOpen){NULL, code, 0};
    }
    Lookup *lookup = calloc(1, sizeof(*lookup));
    if (!lookup) {
        ip_name_lookup_list_ip_address_free(&addresses);
        return (NativeOpen){NULL, ENOMEM, 0};
    }
    lookup->addresses = addresses;
    return (NativeOpen){lookup, 0, 0};
}

int32_t zstd_dns_status(Lookup *lookup) { return lookup ? 0 : EINVAL; }
int32_t zstd_dns_cancel(Lookup *lookup) { (void)lookup; return 0; }

NativeEntry zstd_dns_next(Lookup *lookup, uint8_t *target, uintptr_t capacity) {
    if (!lookup || !target) return (NativeEntry){0, 0, EINVAL};
    if (lookup->next == lookup->addresses.len) return (NativeEntry){0, 0, 1};
    ip_name_lookup_ip_address_t *address = &lookup->addresses.ptr[lookup->next];
    char text[40];
    int length;
    int32_t family;
    if (address->tag == SOCKETS_IP_ADDRESS_IPV4) {
        sockets_ipv4_address_t ip = address->val.ipv4;
        length = snprintf(text, sizeof(text), "%u.%u.%u.%u", ip.f0, ip.f1, ip.f2, ip.f3);
        family = 4;
    } else if (address->tag == SOCKETS_IP_ADDRESS_IPV6) {
        sockets_ipv6_address_t ip = address->val.ipv6;
        length = snprintf(text, sizeof(text), "%x:%x:%x:%x:%x:%x:%x:%x",
                          ip.f0, ip.f1, ip.f2, ip.f3, ip.f4, ip.f5, ip.f6, ip.f7);
        family = 6;
    } else return (NativeEntry){0, 0, EIO};
    if (length < 0 || (size_t)length >= sizeof(text)) return (NativeEntry){0, 0, EIO};
    if ((size_t)length > capacity) return (NativeEntry){(uintptr_t)length, family, 2};
    memcpy(target, text, (size_t)length);
    ++lookup->next;
    return (NativeEntry){(uintptr_t)length, family, 0};
}

int32_t zstd_dns_release(Lookup *lookup) {
    if (!lookup) return EINVAL;
    ip_name_lookup_list_ip_address_free(&lookup->addresses);
    free(lookup);
    return 0;
}
