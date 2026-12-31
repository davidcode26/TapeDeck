/* See dns_all.h. RFC 1035 */
#include "net/dns_all.h"
#include <string.h>

size_t dns_all(uint8_t *b, size_t n, size_t cap, const uint8_t ip[4])
{
    if (n < 12 || b[2] & 0x80 || b[2] & 0x78 || b[4] || b[5] != 1) return 0;     /* a plain question, and one */
    size_t at = 12;
    while (at < n && b[at]) { if (b[at] > 63) return 0; at += b[at] + 1u; }
    at += 5;                                                /* the 0, the type, the class */
    if (at > n || at + 16 > cap) return 0;
    const uint8_t *q = b + at - 4;
    const int a = !q[0] && (q[1] == 1 || q[1] == 255) && !q[2] && q[3] == 1;      /* of other kinds, as IPv6's, it has none */
    b[2] = (uint8_t)(0x84 | (b[2] & 1));
    b[3] = 0;
    memset(b + 6, 0, 6);
    if (!a) return at;
    b[7] = 1;
    static const uint8_t k[12] = { 0xC0, 12, 0, 1, 0, 1, 0, 0, 0, 5, 0, 4 };        /* that name, for 5 s: the phone will be on other networks */
    memcpy(b + at, k, 12);
    memcpy(b + at + 12, ip, 4);
    return at + 16;
}
