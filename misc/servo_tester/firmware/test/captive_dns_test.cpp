#include "captive_dns.h"
#include <cassert>
#include <iostream>
#include <vector>

namespace {
const uint8_t Ip[4] = {192, 168, 4, 1};

std::vector<uint8_t> query(uint16_t type, bool edns,
                           std::initializer_list<const char *> labels = {"connectivitycheck",
                                                                         "gstatic", "com"}) {
  std::vector<uint8_t> q = {0x12, 0x34, 0x01, 0x00, 0, 1, 0, 0, 0, 0, 0, uint8_t(edns ? 1 : 0)};
  for (const char *label : labels) {
    q.push_back(uint8_t(strlen(label)));
    q.insert(q.end(), label, label + strlen(label));
  }
  q.insert(q.end(), {0, uint8_t(type >> 8), uint8_t(type), 0, 1});
  if (edns) // OPT pseudo-record, as Android sends it
    q.insert(q.end(), {0, 0, 41, 0x04, 0xD0, 0, 0, 0, 0, 0, 0});
  return q;
}
} // namespace

int main() {
  uint8_t out[CaptiveDns::MaxPacketBytes];
  const size_t questionEnd = query(1, false).size();

  // A query with EDNS (the Android case): answered, EDNS not echoed.
  auto q = query(1, true);
  size_t n = CaptiveDns::reply(q.data(), q.size(), out, sizeof(out), Ip);
  assert(n == questionEnd + 16);
  assert(out[0] == 0x12 && out[1] == 0x34);              // same id
  assert(out[2] == (0x80 | 0x04 | 0x01) && out[3] == 0); // response, AA, RD, NOERROR
  assert(out[5] == 1 && out[7] == 1 && out[11] == 0);
  assert(memcmp(out + 12, q.data() + 12, questionEnd - 12) == 0);
  assert(out[questionEnd] == 0xC0 && out[questionEnd + 1] == 0x0C);
  assert(out[questionEnd + 3] == 1 && out[questionEnd + 11] == 4);
  assert(memcmp(out + questionEnd + 12, Ip, 4) == 0);

  // Plain A query without EDNS still works.
  q = query(1, false);
  assert(CaptiveDns::reply(q.data(), q.size(), out, sizeof(out), Ip) == questionEnd + 16);

  // AAAA: empty NOERROR so the client uses IPv4 at once.
  q = query(28, true);
  n = CaptiveDns::reply(q.data(), q.size(), out, sizeof(out), Ip);
  assert(n == questionEnd && out[3] == 0 && out[7] == 0);

  // Only probe names are answered, whatever the case; anything else is
  // REFUSED so a computer also on another network keeps its Internet access.
  q = query(1, true, {"CaptivE", "apple", "COM"});
  assert(CaptiveDns::reply(q.data(), q.size(), out, sizeof(out), Ip) == q.size() - 11 + 16);
  q = query(1, false, {"servotester"});
  assert(CaptiveDns::reply(q.data(), q.size(), out, sizeof(out), Ip) == q.size() + 16);
  for (auto labels : {std::initializer_list<const char *>{"wikipedia", "org"},
                      {"gstatic", "com"},                           // suffix of a probe name
                      {"x", "connectivitycheck", "gstatic", "com"}, // longer
                      {"connectivitycheck", "gstatic", "co"},       // prefix
                      {"connectivitycheckgstatic", "com"}}) {       // dots matter
    q = query(1, true, labels);
    n = CaptiveDns::reply(q.data(), q.size(), out, sizeof(out), Ip);
    assert(n == q.size() - 11 && (out[3] & 0x0F) == 5 && out[7] == 0 && out[11] == 0);
  }

  // Responses, truncated and malformed packets: no reply.
  q = query(1, false);
  q[2] |= 0x80;
  assert(!CaptiveDns::reply(q.data(), q.size(), out, sizeof(out), Ip));
  q = query(1, false);
  assert(!CaptiveDns::reply(q.data(), q.size() - 3, out, sizeof(out), Ip));
  assert(!CaptiveDns::reply(q.data(), 5, out, sizeof(out), Ip));
  q[12] = 0xC0; // compression pointer in the question
  assert(!CaptiveDns::reply(q.data(), q.size(), out, sizeof(out), Ip));
  q = query(1, false);
  q[12] = 200; // label runs past the end
  assert(!CaptiveDns::reply(q.data(), q.size(), out, sizeof(out), Ip));
  q = query(1, false);
  assert(!CaptiveDns::reply(q.data(), q.size(), out, questionEnd + 15, Ip)); // no room
  std::cout << "PASS: captive DNS answers probe names (EDNS, any case), empty AAAA, refuses other "
               "names, rejects malformed\n";
}
