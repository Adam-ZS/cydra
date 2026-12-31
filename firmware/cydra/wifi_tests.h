#pragma once

#include <stddef.h>
#include <stdint.h>

class UI;

namespace wifi_tests {
struct ClientRef {
  uint8_t mac[6];
  uint8_t ap[6];
  uint8_t ch;
};
void sniffStart(const uint8_t *ap, uint8_t ch);
void sniffStop();
int sniffCopy(ClientRef *out, int max);
void sniffSetCloneMac(const uint8_t *mac);
bool sniffAssocPending();
void wifiSetProbeLearning(bool on);
bool sniffGuardProtected(const uint8_t *mac);
void sendDeauth(const ClientRef &c);
void openConnect(UI &ui);
void deauth(UI &ui);
void beaconTest(UI &ui);
void portalTest(UI &ui);
void credTest(UI &ui);
void wpsScan(UI &ui);
void wpsPixie(UI &ui);
void authLoad(UI &ui);
void probeLoad(UI &ui);
void probeSniff(UI &ui);
void channelMap(UI &ui);
void deauthIds(UI &ui);
void savedLogins(UI &ui);
// Push one recorded pair onto the live four-row rail (shared with webui).
void railPush(const char *ssid, const char *pass);
void railClear();
int railNewest(char *ssid, size_t sl, char *pass, size_t pl);
}
