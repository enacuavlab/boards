#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

// Captive-portal DNS for the device's own access point: the operating
// systems' connectivity-check names resolve to the device, so phones and
// laptops detect a portal and offer to open the instrument page ("Sign in to
// network") instead of reporting "No internet".
//
// Only those names are answered. Every other name is REFUSED: a computer that
// joins the AP while keeping another connection (Ethernet, second WiFi) sends
// its lookups to both networks and uses the first successful reply, so a
// wildcard answer would break its Internet access.
//
// Replaces the framework DNSServer, which rejects any query carrying an EDNS
// OPT record. Android's resolver always adds one.
//
// reply() builds the reply to one query; returns its length, or 0 to stay
// silent.
// - Known name, A/IN (or ANY): one answer with `ip` (4 bytes, network order).
// - Known name, other type (AAAA, HTTPS, ...): NOERROR with no answer, so the
//   client falls back to IPv4 instead of waiting.
// - Any other name: REFUSED.
// - Additional records (EDNS) are ignored, not echoed.
// - Non-queries and malformed packets get no reply.
namespace CaptiveDns {
constexpr size_t HeaderBytes = 12, MaxPacketBytes = 512;
constexpr uint32_t TtlSeconds = 10; // short: the phone moves to other networks later

// Connectivity-check hosts (HTTP probes, which the web server redirects), and
// the device's own names. Deliberately not www.google.com: Android's probe of
// it is HTTPS, which cannot be redirected anyway, and a dual-homed computer
// would lose the real site.
constexpr const char *PortalNames[] = {
    "connectivitycheck.gstatic.com", // Android
    "connectivitycheck.android.com", // Android (older)
    "clients3.google.com",           // Android / ChromeOS (older)
    "captive.apple.com",             // iOS, macOS
    "www.apple.com",                 // iOS (older)
    "www.msftconnecttest.com",       // Windows 10+
    "www.msftncsi.com",              // Windows (older)
    "detectportal.firefox.com",      // Firefox
    "connectivity-check.ubuntu.com", // Ubuntu NetworkManager
    "nmcheck.gnome.org",             // Fedora / GNOME NetworkManager
    "network-test.debian.org",       // Debian NetworkManager
    "inertia",                       // the device itself
};

inline char lower(char c) {
  return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c;
}
// Compares the wire-format QNAME at `name` with a dotted name, ignoring case.
inline bool nameIs(const uint8_t *name, const char *dotted) {
  const char *d = dotted;
  for (uint8_t len = *name++; len; len = *name++) {
    if (d != dotted && *d++ != '.')
      return false;
    for (; len; len--)
      if (!*d || lower(char(*name++)) != lower(*d++))
        return false;
  }
  return !*d;
}
inline bool portalName(const uint8_t *name) {
  for (const char *candidate : PortalNames)
    if (nameIs(name, candidate))
      return true;
  return false;
}

inline size_t reply(const uint8_t *query, size_t length, uint8_t *out, size_t capacity,
                    const uint8_t ip[4]) {
  if (length < HeaderBytes || length > MaxPacketBytes)
    return 0;
  const bool isResponse = query[2] & 0x80;
  const uint8_t opcode = (query[2] >> 3) & 0x0F;
  const uint16_t questions = uint16_t(query[4] << 8 | query[5]);
  if (isResponse || opcode != 0 || questions != 1)
    return 0;
  // Walk QNAME: plain labels only (compression is not valid in a question).
  size_t pos = HeaderBytes;
  while (pos < length && query[pos] != 0) {
    if (query[pos] & 0xC0)
      return 0;
    pos += size_t(query[pos]) + 1;
  }
  if (pos + 5 > length) // terminating zero + QTYPE + QCLASS
    return 0;
  const size_t questionEnd = pos + 5;
  const uint16_t type = uint16_t(query[pos + 1] << 8 | query[pos + 2]);
  const uint16_t cls = uint16_t(query[pos + 3] << 8 | query[pos + 4]);
  const bool known = portalName(query + HeaderBytes);
  const bool answer = known && (type == 1 || type == 255) && (cls == 1 || cls == 255);
  const size_t total = questionEnd + (answer ? 16 : 0);
  if (total > capacity)
    return 0;

  memcpy(out, query, questionEnd);
  out[2] = uint8_t(0x80 | 0x04 | (query[2] & 0x01)); // QR, AA, copy RD
  out[3] = known ? 0 : 5;                            // RA=0, NOERROR or REFUSED
  out[6] = 0;
  out[7] = answer ? 1 : 0; // ANCOUNT
  out[8] = out[9] = 0;     // NSCOUNT
  out[10] = out[11] = 0;   // ARCOUNT: EDNS record dropped
  if (answer) {
    uint8_t *a = out + questionEnd;
    const uint8_t record[12] = {0xC0,
                                0x0C, // name: pointer to the question
                                0,
                                1, // A
                                0,
                                1, // IN
                                uint8_t(TtlSeconds >> 24),
                                uint8_t(TtlSeconds >> 16),
                                uint8_t(TtlSeconds >> 8),
                                uint8_t(TtlSeconds),
                                0,
                                4};
    memcpy(a, record, sizeof(record));
    memcpy(a + 12, ip, 4);
  }
  return total;
}
} // namespace CaptiveDns
