#include "BleKeyboardService.h"

#include <HalStorage.h>
#include <HidLayout.h>
#include <KeyInput.h>
#include <Logging.h>

#include <algorithm>
#include <cstring>

#if defined(FREEINK_CAP_BLE_HID_HOST) && FREEINK_CAP_BLE_HID_HOST && !defined(SIMULATOR)
#define CROSSSMUDGE_BLE_KEYBOARD 1
#include <BleKeyboardHost.h>
#include <WiFi.h>
#include <esp_wifi.h>
#else
#define CROSSSMUDGE_BLE_KEYBOARD 0
#endif

namespace blekbd {

namespace {

constexpr const char* kDir = "/.crosssmudge/keyboard";
constexpr const char* kConf = "/.crosssmudge/keyboard/keyboard.conf";
constexpr const char* kDefaultLayout = "us";

bool g_loaded = false;
std::string g_layoutId;
keyinput::HidLayout g_layout;
keyinput::HidKeyTranslator g_translator;
bool g_pairingOpen = false;
// Whether a keyboard has been paired. BleKeyboardHost only reads its bonds
// when the stack starts, so this is remembered in keyboard.conf to know
// whether starting the radio is worth it.
bool g_hasPairing = false;

void saveConf() {
  Storage.ensureDirectoryExists(kDir);
  const std::string conf = "layout=" + g_layoutId + "\npaired=" + (g_hasPairing ? "1" : "0") + "\n";
  if (!Storage.writeFile(kConf, String(conf.c_str()))) LOG_ERR("BLEKBD", "Could not save %s", kConf);
}

std::string confValue(const String& conf, const char* key) {
  const std::string k = std::string(key) + "=";
  const char* p = std::strstr(conf.c_str(), k.c_str());
  if (!p) return "";
  p += k.size();
  const char* e = p;
  while (*e && *e != '\n' && *e != '\r' && *e != ' ') e++;
  return std::string(p, static_cast<size_t>(e - p));
}

std::string layoutPath(const std::string& id) { return std::string(kDir) + "/" + id + ".layout"; }

bool validId(const std::string& id) {
  if (id.empty() || id.size() > 32) return false;
  return std::all_of(id.begin(), id.end(), [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
  });
}

bool loadLayout(const std::string& id, keyinput::HidLayout& into, std::string* error) {
  if (!validId(id)) {
    if (error) *error = "bad layout id";
    return false;
  }
  const std::string path = layoutPath(id);
  if (Storage.exists(path.c_str())) {
    const String text = Storage.readFile(path.c_str());
    std::string err;
    if (into.parse(text.c_str(), text.length(), &err)) return true;
    if (error) *error = path + ": " + err;
    LOG_ERR("BLEKBD", "%s: %s", path.c_str(), err.c_str());
    return false;
  }
  if (into.loadBuiltin(id.c_str())) return true;
  if (error) *error = "no layout named " + id;
  return false;
}

void ensureLoaded() {
  if (g_loaded) return;
  g_loaded = true;
  std::string id = kDefaultLayout;
  if (Storage.exists(kConf)) {
    const String conf = Storage.readFile(kConf);
    const std::string v = confValue(conf, "layout");
    if (!v.empty()) id = v;
    g_hasPairing = confValue(conf, "paired") == "1";
  }
  if (!loadLayout(id, g_layout, nullptr)) {
    id = kDefaultLayout;
    g_layout.loadBuiltin(kDefaultLayout);
  }
  g_layoutId = id;
  g_translator.setLayout(&g_layout);
}

#if CROSSSMUDGE_BLE_KEYBOARD
bool g_wasConnected = false;

void postFromHid(const freeink::KeyEvent& hid) { injectHidKey(hid.keycode, hid.mods); }
#endif

}  // namespace

bool available() { return CROSSSMUDGE_BLE_KEYBOARD != 0; }

void loop(uint32_t nowMs) {
  (void)nowMs;
#if CROSSSMUDGE_BLE_KEYBOARD
  ensureLoaded();
  // A keyboard is worth listening for while something takes keys. With no
  // pairing yet, only the pairing screen turns the radio on.
  const bool want = g_pairingOpen || (keyinput::captureEnabled() && g_hasPairing);
  if (want && !BleHid.isRunning()) {
    // An SSH session may have turned Wi-Fi power saving off. Turn it back on:
    // running Bluetooth without it has not been tried on a device.
    if (WiFi.getMode() != WIFI_MODE_NULL) esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    if (!BleHid.begin("CrossSmudge")) {
      LOG_ERR("BLEKBD", "BLE start failed");
    } else {
      LOG_INF("BLEKBD", "BLE on, %u paired", BleHid.pairedCount());
    }
  }
  if (!want) {
    stop();
    return;
  }
  if (!BleHid.isRunning()) return;
  BleHid.poll();
  const bool hasPairing = BleHid.pairedCount() > 0;
  if (hasPairing != g_hasPairing) {
    g_hasPairing = hasPairing;
    saveConf();
  }
  freeink::KeyEvent hid;
  while (BleHid.popKey(hid)) postFromHid(hid);
  const bool isConnected = BleHid.isConnected();
  if (isConnected != g_wasConnected) {
    keyinput::setSourceConnected(keyinput::SOURCE_BLE, isConnected);
    LOG_INF("BLEKBD", "%s %s", isConnected ? "Connected to" : "Disconnected from",
            isConnected ? BleHid.connectedName() : "keyboard");
    g_wasConnected = isConnected;
  }
#endif
}

bool radioOn() {
#if CROSSSMUDGE_BLE_KEYBOARD
  return BleHid.isRunning();
#else
  return false;
#endif
}

void stop() {
#if CROSSSMUDGE_BLE_KEYBOARD
  if (BleHid.isRunning()) {
    BleHid.end();
    LOG_INF("BLEKBD", "BLE off");
  }
  if (g_wasConnected) keyinput::setSourceConnected(keyinput::SOURCE_BLE, false);
  g_wasConnected = false;
#endif
}

void setPairingScreenOpen(bool open) { g_pairingOpen = open; }

const std::string& layoutId() {
  ensureLoaded();
  return g_layoutId;
}

const std::string& layoutName() {
  ensureLoaded();
  return g_layout.name();
}

std::vector<std::string> layoutIds() {
  std::vector<std::string> ids;
  for (const char* const* id = keyinput::HidLayout::builtinIds(); *id; id++) ids.emplace_back(*id);
  if (Storage.exists(kDir)) {
    for (const String& f : Storage.listFiles(kDir)) {
      std::string name = f.c_str();
      const size_t slash = name.find_last_of('/');
      if (slash != std::string::npos) name = name.substr(slash + 1);
      const std::string ext = ".layout";
      if (name.size() <= ext.size() || name.compare(name.size() - ext.size(), ext.size(), ext) != 0) continue;
      name.resize(name.size() - ext.size());
      if (validId(name) && std::find(ids.begin(), ids.end(), name) == ids.end()) ids.push_back(name);
    }
  }
  return ids;
}

bool setLayout(const std::string& id, std::string* error) {
  ensureLoaded();
  keyinput::HidLayout next;
  if (!loadLayout(id, next, error)) return false;
  g_layout = next;
  g_layoutId = id;
  g_translator.setLayout(&g_layout);
  saveConf();
  return true;
}

bool capsLock() { return g_translator.capsLock(); }

void injectHidKey(uint8_t usage, uint8_t hidMods) {
  ensureLoaded();
  keyinput::KeyEvent out[2];
  const int n = g_translator.translate(usage, hidMods, out);
  for (int i = 0; i < n; i++) keyinput::post(out[i]);
}

bool connected() {
#if CROSSSMUDGE_BLE_KEYBOARD
  return BleHid.isRunning() && BleHid.isConnected();
#else
  return false;
#endif
}

bool connecting() {
#if CROSSSMUDGE_BLE_KEYBOARD
  return BleHid.isRunning() && BleHid.isConnecting();
#else
  return false;
#endif
}

std::string connectedName() {
#if CROSSSMUDGE_BLE_KEYBOARD
  return connected() ? BleHid.connectedName() : "";
#else
  return "";
#endif
}

}  // namespace blekbd
