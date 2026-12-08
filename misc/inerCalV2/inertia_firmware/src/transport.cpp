#include "transport.h"
#include "captive_dns.h"
#include "web_assets.h"
#include <ESPmDNS.h>
#include <WiFi.h>

namespace {
const IPAddress ApAddress(4, 3, 2, 1);
String portalUrl() {
  return "http://" + WiFi.softAPIP().toString() + "/";
}
} // namespace

uint8_t Transport::clientCount() const {
  uint8_t count = 0;
  for (bool client : clients)
    if (client)
      count++;
  return count;
}
bool Transport::connected() const {
  return ap || WiFi.status() == WL_CONNECTED;
}
String Transport::ip() const {
  return ap ? WiFi.softAPIP().toString() : WiFi.localIP().toString();
}
bool Transport::send(int client, String &message) {
  if (!services)
    return false;
  return client < 0 ? socket.broadcastTXT(message) : socket.sendTXT(client, message);
}
bool Transport::sendFramed(uint8_t client, uint8_t *frame, size_t length) {
  return services && socket.sendTXT(client, frame, length, true);
}
void Transport::stop() {
  socket.close();
  http.stop();
  dns.stop();
  dnsRunning = false;
  MDNS.end();
  services = false;
  for (bool &client : clients)
    client = false;
  WiFi.mode(WIFI_OFF);
}
void Transport::startAP(const String &name) {
  stop();
  WiFi.mode(WIFI_AP);
  ap = true;
  // Not a private (RFC 1918) address on purpose: Android skips its captive
  // portal HTTP probe when the probe host resolves to a private address, and
  // then reports "No internet" instead of offering to open the page. The AP
  // is isolated, so the public range is never routed anywhere else.
  WiFi.softAPConfig(ApAddress, ApAddress, IPAddress(255, 255, 255, 0));
  WiFi.softAP(name.c_str());
  dnsRunning = dns.begin(53);
  startServices();
}
void Transport::startSTA(const String &ssid, const String &password) {
  stop();
  ap = false;
  WiFi.mode(WIFI_STA);
  WiFi.setHostname("inertia");
  WiFi.begin(ssid.c_str(), password.c_str());
}
void Transport::startServices() {
  http.onNotFound([this]() {
    // Probes for another host (connectivitycheck.gstatic.com,
    // captive.apple.com, ...) must get a redirect, never a page: that is what
    // makes the phone offer to open the instrument page.
    if (ap && foreignHost()) {
      http.sendHeader("Location", portalUrl());
      http.send(302, "text/plain", "");
      return;
    }
    String path = http.uri();
    if (path == "/")
      path = "/index.html";
    for (const auto &asset : webAssets)
      if (path == asset.path) {
        http.sendHeader("Content-Encoding", "gzip");
        http.sendHeader("Cache-Control", "no-cache");
        http.send_P(200, asset.mime, reinterpret_cast<const char *>(asset.data), asset.size);
        return;
      }
    if (ap) {
      http.sendHeader("Location", portalUrl());
      http.send(302, "text/plain", "");
    } else
      http.send(404, "text/plain", "Not found");
  });
  socket.onEvent([this](uint8_t id, WStype_t type, uint8_t *payload, size_t length) {
    if (id >= WEBSOCKETS_SERVER_CLIENT_MAX)
      return;
    if (type == WStype_CONNECTED) {
      clients[id] = true;
      if (onConnect)
        onConnect(id);
    } else if (type == WStype_DISCONNECTED) {
      clients[id] = false;
      if (onDisconnect)
        onDisconnect(id);
    } else if (type == WStype_TEXT && onMessage)
      onMessage(id, payload, length);
  });
  http.begin();
  socket.begin();
  socket.enableHeartbeat(15000, 3000, 2);
  MDNS.begin("inertia");
  MDNS.addService("http", "tcp", 80);
  services = true;
}
void Transport::loop() {
  if (!ap && !services && WiFi.status() == WL_CONNECTED)
    startServices();
  if (ap && dnsRunning)
    serviceDns();
  if (services) {
    http.handleClient();
    socket.loop();
  }
}
bool Transport::foreignHost() {
  String host = http.hostHeader();
  const int colon = host.indexOf(':');
  if (colon >= 0)
    host.remove(colon);
  host.toLowerCase();
  return host.length() && host != WiFi.softAPIP().toString() && host != "inertia.local" &&
         host != "inertia";
}
void Transport::serviceDns() {
  static uint8_t query[CaptiveDns::MaxPacketBytes], reply[CaptiveDns::MaxPacketBytes];
  const IPAddress self = WiFi.softAPIP();
  const uint8_t ip[4] = {self[0], self[1], self[2], self[3]};
  // A phone joining fires a burst of lookups: answer all that are waiting.
  for (int i = 0; i < 8; i++) {
    const int size = dns.parsePacket();
    if (size <= 0)
      return;
    const int length = dns.read(query, sizeof(query));
    if (size > int(sizeof(query)) || length <= 0)
      continue; // oversized (dropped by parsePacket's next call) or unreadable
    const size_t n = CaptiveDns::reply(query, size_t(length), reply, sizeof(reply), ip);
    if (!n)
      continue;
    dns.beginPacket(dns.remoteIP(), dns.remotePort());
    dns.write(reply, n);
    dns.endPacket();
  }
}
