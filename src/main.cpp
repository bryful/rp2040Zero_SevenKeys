#include <Arduino.h>
#include <Keyboard.h>
#include <Mouse.h>
#include <CoreMutex.h>
#include <RP2040USB.h>
#include <tusb.h>
#include "class/hid/hid.h"
#include "class/hid/hid_device.h"
#include "USBHIDKeyboard_JIS.h"
#include <LittleFS.h>

/*
====================================================================
RP2040-Zero 9Key Keypad (単一レイヤー・LED制御なし)
ピン配置:
  KEY 0: GP0 (Esc)
  KEY 1: GP1 (Undo: Ctrl+Z)
  KEY 2: GP2 (Shift)
  KEY 3: GP3 (Ctrl)
  KEY 4: GP4 (Alt)
  KEY 5: GP5 (Space)
  KEY 6: GP6 (Mouse Right Click)
  KEY 7: GP7 (BackSpace)
  KEY 8: GP8 (Enter)
====================================================================
*/

// ============================================
// スクリーンセーバー対策
// ============================================
constexpr uint32_t SCREENSAVER_TIMEOUT_MS = 60000 * 3;
uint32_t lastInputTime = 0;

// ============================================
// 定数・ピン定義
// ============================================
#define NUM_KEYS 9
const uint8_t keyPins[NUM_KEYS] = {0, 1, 2, 3, 4, 5, 6, 7, 8}; // GP0 〜 GP8

enum ClickType
{
  NONE = 0,
  MOUSE_L = MOUSE_LEFT,
  MOUSE_R = MOUSE_RIGHT,
  MOUSE_M = MOUSE_MIDDLE
};

struct __attribute__((packed)) KeyConfig
{
  uint8_t modifier;
  uint8_t keycode;
  ClickType mouse;
};

#define CONFIG_FILE_PATH "/keymap.bin"

// 固定1レイヤー構成
struct __attribute__((packed)) ConfigData
{
  char configName[16];
  KeyConfig keys[NUM_KEYS];
};

// ============================================
// グローバル変数
// ============================================
ConfigData currentConfig;
bool keyState[NUM_KEYS] = {false};

uint8_t currentReportModifier = 0;
uint8_t currentReportKeys[6] = {0};

bool currentMouseL = false;
bool currentMouseR = false;
bool currentMouseM = false;

// ============================================
// レポートバッファ追加関数
// ============================================
void addKeyToReport(uint8_t keycode)
{
  if (keycode == HID_KEY_NONE)
    return;
  for (int i = 0; i < 6; i++)
  {
    if (currentReportKeys[i] == keycode)
      return;
    if (currentReportKeys[i] == 0)
    {
      currentReportKeys[i] = keycode;
      return;
    }
  }
}

void addMouseToReport(ClickType mouseButton)
{
  if (mouseButton == MOUSE_L)
    currentMouseL = true;
  if (mouseButton == MOUSE_R)
    currentMouseR = true;
  if (mouseButton == MOUSE_M)
    currentMouseM = true;
}

// ============================================
// LittleFS 読み書き・シリアル通信処理
// ============================================
void loadConfigFromFlash()
{
  if (!LittleFS.begin())
    return;
  if (LittleFS.exists(CONFIG_FILE_PATH))
  {
    File f = LittleFS.open(CONFIG_FILE_PATH, "r");
    if (f)
    {
      f.read((uint8_t *)&currentConfig, sizeof(currentConfig));
      f.close();
    }
  }
}

void handleSerialCommunication()
{
  if (Serial.available() > 0)
  {
    String cmd = Serial.readStringUntil('\n');
    cmd.trim();

    if (cmd == "SAVE_CONFIG")
    {
      Serial.println("READY");

      uint8_t *buf = (uint8_t *)&currentConfig;
      size_t totalSize = sizeof(currentConfig);
      size_t received = 0;
      while (received < totalSize)
      {
        tud_task();
        if (Serial.available() > 0)
        {
          size_t amt = Serial.readBytes(buf + received, totalSize - received);
          received += amt;
        }
      }

      File f = LittleFS.open(CONFIG_FILE_PATH, "w");
      if (f)
      {
        f.write((uint8_t *)&currentConfig, sizeof(currentConfig));
        f.close();
        Serial.println("SUCCESS");
      }
      else
      {
        Serial.println("ERROR_FILE_OPEN");
      }
    }
    else if (cmd == "LOAD_CONFIG")
    {
      Serial.write((uint8_t *)&currentConfig, sizeof(currentConfig));
      Serial.flush();
    }
  }
}

// ============================================
// HID送信コア関数
// ============================================
void sendReportFinal()
{
  CoreMutex m(&__usb_mutex);
  tud_task();
  if (!__USBHIDReady())
    return;

  tud_hid_keyboard_report(__USBGetKeyboardReportID(), currentReportModifier, currentReportKeys);

  if (currentMouseL)
    Mouse.press(MOUSE_LEFT);
  else
    Mouse.release(MOUSE_LEFT);

  if (currentMouseR)
    Mouse.press(MOUSE_RIGHT);
  else
    Mouse.release(MOUSE_RIGHT);

  if (currentMouseM)
    Mouse.press(MOUSE_MIDDLE);
  else
    Mouse.release(MOUSE_MIDDLE);

  tud_task();
}

// ============================================
// キー監視ロジック (9キー ダイレクトスキャン)
// ============================================
void updateKeys()
{
  for (int i = 0; i < NUM_KEYS; i++)
  {
    bool isPressed = (digitalRead(keyPins[i]) == LOW);

    if (isPressed)
    {
      KeyConfig cfg = currentConfig.keys[i];

      currentReportModifier |= cfg.modifier;
      addKeyToReport(cfg.keycode);
      if (cfg.mouse != NONE)
        addMouseToReport(cfg.mouse);
      lastInputTime = millis();
    }
    keyState[i] = isPressed;
  }
}

// ============================================
// スクリーンセーバー対策
// ============================================
void sendMouseJiggle()
{
  Mouse.move(10, 0, 0);
  delay(10);
  Mouse.move(-10, 0, 0);
}

void handleScreensaver()
{
  if ((millis() - lastInputTime) >= SCREENSAVER_TIMEOUT_MS)
  {
    sendMouseJiggle();
    lastInputTime = millis();
  }
}

// ============================================
// デフォルトキーマップ初期化 (指定の9キー)
// ============================================
void initDefaultKeymap()
{
  strcpy(currentConfig.configName, "Default");
  currentConfig.keys[0] = {0, HID_KEY_ESCAPE, NONE};                         // GP0: Esc
  currentConfig.keys[1] = {KEYBOARD_MODIFIER_LEFTCTRL, HID_KEY_Z, NONE};     // GP1: Undo (Ctrl+Z)
  currentConfig.keys[2] = {KEYBOARD_MODIFIER_LEFTSHIFT, HID_KEY_NONE, NONE}; // GP2: Shift
  currentConfig.keys[3] = {KEYBOARD_MODIFIER_LEFTCTRL, HID_KEY_NONE, NONE};  // GP3: Ctrl
  currentConfig.keys[4] = {KEYBOARD_MODIFIER_LEFTALT, HID_KEY_NONE, NONE};   // GP4: Alt
  currentConfig.keys[5] = {0, HID_KEY_SPACE, NONE};                          // GP5: Space
  currentConfig.keys[6] = {0, HID_KEY_NONE, MOUSE_R};                        // GP6: Mouse Right Click
  currentConfig.keys[7] = {0, HID_KEY_BACKSPACE, NONE};                      // GP7: BackSpace
  currentConfig.keys[8] = {0, HID_KEY_ENTER, NONE};                          // GP8: Enter
}

// ============================================
// Setup / Loop
// ============================================
void setup()
{
  Serial.begin(115200);

  initDefaultKeymap();
  loadConfigFromFlash();

  for (uint8_t p : keyPins)
  {
    pinMode(p, INPUT_PULLUP);
  }

  Keyboard.begin();
  Mouse.begin();

  Serial.println("RP2040-Zero 9Key Single Layer Ready");
}

void loop()
{
  handleSerialCommunication();

  currentReportModifier = 0;
  memset(currentReportKeys, 0, sizeof(currentReportKeys));
  currentMouseL = false;
  currentMouseR = false;
  currentMouseM = false;

  updateKeys();
  sendReportFinal();
  handleScreensaver();

  delay(1);
}