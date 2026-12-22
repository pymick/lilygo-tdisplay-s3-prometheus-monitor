#include "console.h"
#include <Arduino.h>
#include <WiFi.h>
#include <nvs_flash.h>
#include "cfg.h"
#include "improv.h"
#include "fwupdate.h"
#include "portal.h"
#include "prometheus.h"

namespace {

char s_line[512];
size_t s_len = 0;

void help() {
  Serial.print(
      "\ncommands:\n"
      "  get                  list all settings\n"
      "  get <key>            show one setting\n"
      "  set <key> <value>    save a setting (applied after reboot)\n"
      "  unset <key>          back to the build default\n"
      "  reset                remove the saved settings (Wi-Fi stays)\n"
      "  factory-reset        erase the settings AND the saved Wi-Fi, then restart\n"
      "  reboot               restart and apply saved settings\n"
      "  wifi-setup           open the setup hotspot (QR code on the display)\n"
      "examples:\n"
      "  set prom_host 192.168.1.20\n"
      "  set prom_job node-exporter\n"
      "  set nodes 192.168.1.10:9100=router,192.168.1.21:9100=pve-01\n"
      "  set tz CET-1CEST,M3.5.0,M10.5.0/3\n\n");
}

void printOne(size_t i) {
  const cfg_store::Field& f = cfg_store::field(i);
  const char* mark = cfg_store::isPending(i) ? "  (changed, reboot to apply)"
                     : cfg_store::isSaved(i) ? "  (saved)"
                                             : "";
  Serial.printf("  %-14s = %s%s\n", f.key, cfg_store::valueText(i).c_str(), mark);
}

void printOneVerbose(size_t i) {
  printOne(i);
  Serial.printf("  %-14s   %s\n", "", cfg_store::field(i).help);
}

void list() {
  const char* group = "";
  for (size_t i = 0; i < cfg_store::count(); i++) {
    const cfg_store::Field& f = cfg_store::field(i);
    if (strcmp(group, f.group) != 0) {
      group = f.group;
      Serial.printf("[%s]\n", group);
    }
    printOne(i);
  }
  Serial.println("(\"saved\" = set on this device, otherwise the build default)");
}

void run(char* line) {
  // command, key, rest of the line as value (values may contain spaces)
  char* cmd = strtok(line, " \t");
  if (!cmd) return;
  char* key = strtok(nullptr, " \t");
  char* value = key ? strtok(nullptr, "") : nullptr;
  if (value) {
    while (*value == ' ' || *value == '\t') value++;
  }
  // Echo the command (serial monitors usually don't), without passwords
  const int ki = key ? cfg_store::indexOf(key) : -1;
  const bool secret = ki >= 0 && cfg_store::field(ki).type == cfg_store::Type::Secret;
  Serial.printf("> %s%s%s%s%s\n", cmd, key ? " " : "", key ? key : "", value ? " " : "",
                value ? (secret ? "********" : value) : "");

  if (!strcmp(cmd, "help") || !strcmp(cmd, "?")) {
    help();
  } else if (!strcmp(cmd, "get")) {
    if (!key) {
      list();
      return;
    }
    const int i = cfg_store::indexOf(key);
    if (i < 0) Serial.printf("unknown setting: %s (type \"get\" for the list)\n", key);
    else printOneVerbose(i);
  } else if (!strcmp(cmd, "set")) {
    if (!key) {
      Serial.println("usage: set <key> <value>");
      return;
    }
    String err;
    if (cfg_store::set(key, value ? value : "", err)) {
      printOne(cfg_store::indexOf(key));
      Serial.println("saved. type \"reboot\" to apply");
    } else {
      Serial.printf("not saved: %s\n", err.c_str());
    }
  } else if (!strcmp(cmd, "unset")) {
    if (key && cfg_store::unset(key)) Serial.printf("%s: back to build default after reboot\n", key);
    else Serial.println("usage: unset <key>");
  } else if (!strcmp(cmd, "reset")) {
    cfg_store::resetAll();
    Serial.println("all saved settings removed. type \"reboot\" to apply");
  } else if (!strcmp(cmd, "factory-reset")) {
    // Everything the display keeps lives in NVS: our settings, the machine
    // list, update state and, in the Wi-Fi driver's own namespace, the Wi-Fi
    // password. Erase the whole partition. Wi-Fi is stopped first, as it
    // writes there. Values compiled into an own build (user_config.h) stay.
    Serial.println("erasing all settings and the saved Wi-Fi, then restarting");
    Serial.flush();
    prom::pause(true);
    fwupdate::beforeRestart();
    WiFi.mode(WIFI_OFF);
    const esp_err_t err = nvs_flash_erase();
    if (err != ESP_OK) Serial.printf("erase failed: %s\n", esp_err_to_name(err));
    Serial.flush();
    delay(100);
    ESP.restart();
  } else if (!strcmp(cmd, "wifi-setup")) {
    Serial.println("opening the setup hotspot, see the display");
    portal::start(true);
  } else if (!strcmp(cmd, "reboot")) {
    Serial.println("rebooting");
    fwupdate::beforeRestart();
    Serial.flush();
    delay(100);
    ESP.restart();
  } else {
    Serial.printf("unknown command: %s (type \"help\")\n", cmd);
  }
}

void typed(uint8_t c) {
  if (c == '\r' || c == '\n') {
    if (s_len == 0) return;                   // empty line, or the \n after \r
    s_line[s_len] = '\0';
    s_len = 0;
    run(s_line);
  } else if (c == 8 || c == 127) {            // backspace
    if (s_len) s_len--;
  } else if (s_len < sizeof(s_line) - 1 && c >= 32) {
    s_line[s_len++] = (char)c;
  }
}

}  // namespace

namespace console {

void loop() {
  while (Serial.available() > 0) {
    // Improv packets (Wi-Fi setup from the browser installer) share the port
    uint8_t pass[8];
    const size_t n = improv::feed((uint8_t)Serial.read(), pass);
    for (size_t i = 0; i < n; i++) typed(pass[i]);
  }
}

}  // namespace console
