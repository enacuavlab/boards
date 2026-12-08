#pragma once
#include <Arduino.h>
#include <WebServer.h>
#include <WebSocketsServer.h>
#include <WiFiUdp.h>

// Network lifecycle and wire delivery only; commands and operation ownership
// are handled by the instrument controller.
class Transport {
public:
  using MessageHandler = void (*)(uint8_t, uint8_t *, size_t);
  using ClientHandler = void (*)(uint8_t);
  MessageHandler onMessage = nullptr;
  ClientHandler onConnect = nullptr, onDisconnect = nullptr;
  void startAP(const String &name);
  void startSTA(const String &ssid, const String &password);
  void loop();
  void stop();
  bool send(int client, String &message);
  // `frame` starts with WEBSOCKETS_MAX_HEADER_SIZE spare bytes followed by
  // `length` payload bytes: header and payload leave in a single TCP write.
  bool sendFramed(uint8_t client, uint8_t *frame, size_t length);
  uint8_t clientCount() const;
  bool isAP() const {
    return ap;
  }
  bool running() const {
    return services;
  }
  bool connected() const;
  String ip() const;

private:
  WebServer http{80};
  WebSocketsServer socket{81};
  WiFiUDP dns; // captive-portal DNS, AP mode only
  bool dnsRunning = false;
  bool ap = false, services = false, clients[WEBSOCKETS_SERVER_CLIENT_MAX] = {};
  void startServices();
  void serviceDns();
  bool foreignHost();
};
