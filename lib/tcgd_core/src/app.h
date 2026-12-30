// The life counter's whole behaviour as one pure state machine: pairing,
// the game list, starting a game, the game screen (knob -> buffered deltas),
// the long poll, every error path of the device contract, and the offline game.
//
// It never does I/O itself. The platform layer (src/ on the device,
// tools/sim/ on the host):
//   * feeds it inputs: setWifi(), setServer(), onGesture(), onKnob(), tick();
//   * runs two network workers, one per Channel, each in a loop:
//       nextRequest(ch) -> Transport::send() -> onResponse();
//     Main carries pairing, the game list, starts, reads and life writes;
//     Poll carries only the 25 s long poll - a separate connection, so a
//     knob turn never waits behind it;
//   * with a microphone, records while voice().mic() says so and runs a third
//     worker, for Voice, but only while voiceBusy();
//   * renders it (screens.h) whenever revision() changes.
// Calls must be serialised (one mutex); nothing here blocks.
#pragma once
#include <stdint.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "backoff.h"
#include "battery.h"
#include "game_sync.h"
#include "input.h"
#include "layout.h"
#include "offline_game.h"
#include "platform.h"
#include "protocol.h"
#include "voice.h"

namespace tcgd {

enum class Channel { Main = 0, Poll = 1, Voice = 2 };
constexpr int kChannels = 3;

enum class WifiState { Connecting, Portal, Up };

enum class Screen {
  WifiSetup,       // the captive portal is open
  WifiConnecting,  // connecting to the saved network (never been online yet)
  Pairing,         // getting / showing a pairing code
  Picker,          // the account's active games + "New game"
  NewGame,         // players / starting life / format, then Start
  Game,            // every seat's total; tap a seat, turn the knob
  Finished,        // a finished game's results
  Settings,        // Wi-Fi setup / brightness, dimming / forget pairing / back
  // The offline game's own screens: an overlay over whichever is underneath.
  // On screen it is always a "local game"; "offline" is its name in the code.
  OfflineMenu,     // a game is saved: resume it / start another / back
  OfflineNew,      // players / starting life, then Start
  OfflineReplace,  // starting would delete the saved game: keep / replace
  OfflineGame,     // the game screen, on the counter alone
  // Voice print (voice.h): an overlay over the game screen.
  VoiceListening,
  VoiceWorking,    // the recording is being written down, then the assistant thinks
  VoiceReview,     // what it would print: copies, printer, Print / Cancel
  VoicePrinting,
  VoiceResult,     // sent, or what became of each print
  VoiceMessage,    // something the server or the assistant has to say
};
const char* screenName(Screen s);
// Has the "Local game" button (layout.h: offlineButtonAt()).
bool hasOfflineButton(Screen s);

struct AppConfig {
  std::string model = "jc3636k718c";  // reported at /pair (<= 40 chars)
  std::string firmware = "0.0.0";
  bool ledRing = false;  // there is an LED ring: offer its brightness in the settings
  bool mic = false;      // there is a microphone: offer voice prints if the server does
  VoiceConfig voice;
  int listLimit = 12;
  uint32_t listRefreshMs = 15000;  // re-list while the picker is shown
  uint32_t messageMs = 4000;       // how long a toast stays up
  uint32_t minWriteSpacingMs = 250;  // <= ~4 writes a second in all
  uint32_t editMs = 30000;           // an untouched setting stops being edited
  uint32_t mainTimeoutMs = 15000;
  uint32_t pollTimeoutMs = 40000;  // > the 25 s wait
  // Saving the offline game (flash wears): this long after the last turn, or
  // during continuous turning this long after the first; a failed save waits.
  uint32_t offlineSaveQuietMs = 2000;
  uint32_t offlineSaveMaxMs = 10000;
  uint32_t offlineSaveRetryMs = 30000;
};

// The New-game form.
struct NewGameForm {
  enum Field { Players = 0, Life = 1, Format = 2, Start = 3 };
  int players = 4;
  int life = 40;
  int formatIndex = 1;  // into kFormats
  int focus = Players;
};

// The new offline game's form: no format, nothing would use it.
struct OfflineForm {
  enum Field { Players = 0, Life = 1, Start = 2 };
  int players = 4;
  int life = 40;
  int focus = Players;
};
extern const char* const kFormats[];  // "" (none), "Commander", "Standard", "Brawl"
constexpr int kFormatCount = 4;
// Knob step for the starting life: 1 up to 10, then 5.
int stepLife(int life, int steps);

// The rows of the settings screen, top to bottom.
enum class SettingsRow { Wifi, ScreenBrightness, DimAfter, ScreenOff, LedBrightness, Forget, Back };
constexpr int kBrightnessStep = 5;        // percent per detent, screen and LEDs
constexpr int kScreenBrightnessMin = 10;  // never dark: the screen has to show the way back
// Seconds, one per detent; 0 = never.
constexpr int kDimAfterChoices[] = {15, 30, 60, 120, 300, 0};
constexpr int kScreenOffChoices[] = {60, 120, 300, 600, 1800, 0};

struct LogLine {
  std::string text;
};

class App {
 public:
  using Logger = std::function<void(const std::string&)>;

  App(const AppConfig& cfg, Storage& storage, Rng& rng, Logger log = nullptr);

  // ---- inputs ---------------------------------------------------------------
  // Stored settings at boot (server already normalised).
  void begin(const StoredSettings& s, uint64_t nowMs);
  // A new server URL (normalised) from the setup portal. A token belongs to
  // the server it was issued by: another server means pairing again.
  void setServer(const std::string& url, uint64_t nowMs);
  void setWifi(WifiState st, uint64_t nowMs);
  // What the battery indicator shows (BatteryMonitor::status()).
  void setBattery(const BatteryStatus& s);
  void setPortalInfo(const std::string& ssid, const std::string& password, const std::string& ip);
  void onGesture(const Gesture& g, uint64_t nowMs);
  void onKnob(int steps, uint64_t nowMs);
  void tick(uint64_t nowMs);

  // ---- network ----------------------------------------------------------------
  // The next request for a channel, or false (nothing to do / gated / one
  // already outstanding on that channel).
  // `out.server` is filled in either way.
  bool nextRequest(Channel ch, uint64_t nowMs, HttpRequest& out, uint32_t& timeoutMs);
  // The answer to the outstanding request of `ch`.
  void onResponse(Channel ch, const HttpResponse& resp, uint64_t nowMs);

  // ---- platform hooks -----------------------------------------------------------
  // The settings screen asked for the Wi-Fi/server portal.
  bool takePortalRequest();
  // The setup screen can be left on the device (there is a saved Wi-Fi to go
  // back to), and the user did. If it can't, holding it opens the settings.
  void setPortalClosable(bool closable);
  bool portalClosable() const { return portalClosable_; }
  bool takePortalCloseRequest();
  // The setup form had a server URL we can't use; the old one stays.
  void serverRejected(const std::string& why, uint64_t nowMs);
  const std::string& serverError() const { return serverError_; }  // for the setup screen

  // ---- state for rendering / tests ---------------------------------------------
  uint32_t revision() const { return revision_ + voice_.revision(); }  // bumps on any visible change
  Screen screen() const;
  WifiState wifi() const { return wifi_; }
  const BatteryStatus& battery() const { return battery_; }
  bool everOnline() const { return everOnline_; }
  bool paired() const;
  const std::string& server() const { return settings_.server; }
  const std::string& deviceName() const { return settings_.deviceName; }
  long long deviceId() const { return settings_.deviceId; }
  const std::string& token() const { return settings_.token; }
  const std::string& portalSsid() const { return portalSsid_; }
  const std::string& portalPassword() const { return portalPassword_; }
  const std::string& portalIp() const { return portalIp_; }
  const AppConfig& config() const { return cfg_; }

  // Pairing screen
  bool havePairing() const { return pairing_.active; }
  const PairInfo& pairInfo() const { return pairing_.info; }
  // Seconds left on the code by the device's own count (0 = shown as expired;
  // polling continues until the server's 401).
  uint32_t pairSecondsLeft(uint64_t nowMs) const;

  // Picker
  const std::vector<DeviceGame>& games() const { return games_; }
  bool gamesLoaded() const { return gamesLoaded_; }
  // games().size() -> "New game", one more -> "Local game" (both there before the list is).
  int pickerFocus() const { return pickerFocus_; }
  int pickerItems() const { return (int)games_.size() + 2; }
  bool starting() const { return start_.pending || start_.inFlight; }

  // New game form
  const NewGameForm& form() const { return form_; }

  // Settings
  int settingsFocus() const { return settingsFocus_; }
  int settingsRows() const { return cfg_.ledRing ? 7 : 6; }  // no LED row without a ring
  SettingsRow settingsRow(int i) const;
  int ledBrightness() const { return settings_.ledBrightness; }  // percent, live while editing
  int screenBrightness() const { return settings_.screenBrightness; }  // likewise
  int dimAfter() const { return settings_.dimAfter; }  // seconds, 0 = never; likewise
  int screenOff() const { return settings_.screenOff; }  // likewise
  bool editing() const { return editing_.has_value(); }  // the knob changes a setting
  bool editing(SettingsRow r) const { return editing_ == r; }

  // Game / Finished
  const GameSync* openSync() const;
  long long openGameId() const { return openGameId_; }
  long long selectedPlayer() const { return selected_; }
  int selectedSeatIndex() const;
  const Layout& layout() const { return layout_; }
  bool finishedFocusRematch() const { return finishedRematch_; }

  // Offline game. Open: one of its screens covers the others, and stays whatever
  // Wi-Fi, the pairing or the server do meanwhile.
  bool offlineOpen() const { return offlineOpen_; }
  const OfflineGame& offlineGame() const { return offline_; }
  const OfflineForm& offlineForm() const { return offlineForm_; }
  int offlineMenuFocus() const { return offlineMenuFocus_; }
  static constexpr int kOfflineMenuItems = 3;  // Resume, New game, Back
  bool offlineReplaceFocused() const { return offlineReplaceFocus_; }  // false: "Keep"

  // Voice print. Available: the server offers it, there is a microphone, Wi-Fi is
  // up and a server game is on screen. Only then does the game screen show it.
  bool voiceAvailable() const;
  const VoiceFlow& voice() const { return voice_; }
  // Something is open, or a request is still out: the platform keeps the
  // recording and the Voice worker until this ends.
  bool voiceBusy() const { return voice_.isOpen() || voice_.requestOut(); }
  // The microphone's side of it, see VoiceFlow.
  void onMicLevel(uint32_t recording, uint32_t ms, int level, uint64_t nowMs) {
    voice_.onMicLevel(recording, ms, level, nowMs);
  }
  void onMicClip(uint32_t recording, const int16_t* pcm, size_t samples, bool silent, uint64_t nowMs) {
    voice_.onMicClip(recording, pcm, samples, silent, nowMs);
  }
  void onMicFailed(uint32_t recording, const std::string& why, uint64_t nowMs) {
    voice_.onMicFailed(recording, why, nowMs);
  }
  // The screen stays lit whatever the idle time: both end by themselves.
  bool keepAwake() const { return editing() || voice_.isOpen(); }

  // Status line
  bool backingOff(uint64_t nowMs) const;  // the server is unreachable / erroring
  size_t unsentChanges() const;           // frozen + accumulating, every game
  const std::string& message(uint64_t nowMs) const;  // current toast ("" = none)

 private:
  enum class Op { None, Pair, Token, List, Start, Read, Write, Poll, Voice };
  struct Outstanding {
    Op op = Op::None;
    uint32_t credGen = 0;
    long long gameId = 0;
    uint32_t epoch = 0;
    WriteRequest write;
  };
  struct Pairing {
    bool active = false;
    PairInfo info;
    uint64_t startedMs = 0;
    uint64_t nextPollMs = 0;
  };
  struct StartRequest {
    bool pending = false;   // queued, not sent yet
    bool inFlight = false;  // sent, no answer yet
    std::string body;
    uint64_t notBeforeMs = 0;
  };

  void log(const std::string& s);
  void touch() { revision_++; }
  void toast(const std::string& m, uint64_t nowMs);
  void setScreen(Screen s);
  void wipeCredential(const std::string& why, uint64_t nowMs);
  void netOk(Channel ch);
  void netFail(Channel ch, const char* what, const HttpResponse& r, uint64_t nowMs);
  GameSync* syncFor(long long gameId);
  GameSync& ensureSync(long long gameId);
  void openGame(long long gameId, const DeviceGame* known, uint64_t nowMs);
  void leaveGame(uint64_t nowMs);
  void toPicker(uint64_t nowMs);
  void gameGone(long long gameId, uint64_t nowMs);
  void adopted(GameSync& s, const char* src, uint64_t nowMs);
  void drainNotices(GameSync& s, uint64_t nowMs);
  void reapSyncs();
  void requestStart(const std::string& body, uint64_t nowMs);
  void handleMain(Outstanding& o, const HttpResponse& r, uint64_t nowMs);
  void handlePoll(Outstanding& o, const HttpResponse& r, uint64_t nowMs);
  void onGameGesture(const Gesture& g, uint64_t nowMs);
  void closeVoice(const char* why, uint64_t nowMs);
  void onVoiceGesture(const Gesture& g, uint64_t nowMs);
  void onPickerGesture(const Gesture& g, uint64_t nowMs);
  void onNewGameGesture(const Gesture& g, uint64_t nowMs);
  void onFinishedGesture(const Gesture& g, uint64_t nowMs);
  void onSettingsGesture(const Gesture& g, uint64_t nowMs);
  bool pollWanted() const;
  void setGames(std::vector<DeviceGame> list);
  void openOffline(uint64_t nowMs);
  void closeOffline(uint64_t nowMs);
  void showOffline(Screen s);
  void startOffline(uint64_t nowMs);
  void saveOffline(uint64_t nowMs, bool retry = false);
  void onOfflineKnob(int steps, uint64_t nowMs);
  void onOfflineGesture(const Gesture& g, uint64_t nowMs);
  int& setting(SettingsRow r);
  void finishEdit();
  void openSettings();
  void leaveSettings();

  AppConfig cfg_;
  Storage& storage_;
  Rng& rng_;
  Logger log_;
  ChangeIdGen ids_;

  StoredSettings settings_;
  uint32_t credGen_ = 1;
  WifiState wifi_ = WifiState::Connecting;
  bool everOnline_ = false;
  BatteryStatus battery_;
  bool portalClosable_ = false;
  bool portalCloseRequested_ = false;
  std::string serverError_;
  std::string portalSsid_, portalPassword_, portalIp_;
  bool portalRequested_ = false;

  Screen screen_ = Screen::Pairing;
  uint32_t revision_ = 1;
  std::string message_;
  uint64_t messageUntil_ = 0;

  Outstanding out_[kChannels];
  // Not for Voice: it never retries but for prints, which it times itself.
  Backoff backoff_[2] = {Backoff(2000, 300000), Backoff(2000, 300000)};
  uint64_t gate_[2] = {0, 0};  // no request on the channel before this
  bool failing_[2] = {false, false};
  uint64_t lastWriteMs_ = 0;
  bool anyWrite_ = false;

  Pairing pairing_;

  std::vector<DeviceGame> games_;
  bool gamesLoaded_ = false;
  bool listStale_ = true;
  uint64_t listAtMs_ = 0;
  int pickerFocus_ = 0;

  NewGameForm form_;
  StartRequest start_;
  int settingsFocus_ = 0;
  // The settings, opened from the setup screen: they cover it, and stay when the
  // hotspot closes. Not screen_: a hotspot that opens by itself covers that.
  bool setupSettings_ = false;
  std::optional<SettingsRow> editing_;  // the knob changes this row's setting(), not saved yet
  int editFrom_ = 0;                    // its value before, as in flash
  uint64_t editUntil_ = 0;

  std::vector<std::unique_ptr<GameSync>> syncs_;
  long long openGameId_ = 0;
  bool needRead_ = false;
  long long selected_ = 0;
  Layout layout_;
  int layoutSeats_ = 0;
  bool finishedRematch_ = false;

  OfflineGame offline_;
  bool offlineOpen_ = false;
  Screen offlineScreen_ = Screen::OfflineMenu;
  OfflineForm offlineForm_;
  int offlineMenuFocus_ = 0;
  bool offlineReplaceFocus_ = false;
  VoiceFlow voice_;
  bool voicePrint_ = false;  // the last game list said the server can do it
  std::string offlineSaved_;      // as in flash
  bool offlineUnsaved_ = false;   // turned (or a save failed) since the last save
  uint64_t offlineFirstTurnMs_ = 0, offlineLastTurnMs_ = 0;
  uint64_t offlineRetryAtMs_ = 0;  // after a failed save: not before this

  uint64_t lastSecond_ = 0;
  std::string noMessage_;
};

}  // namespace tcgd
