// Voice print: say what to print, check it, print it. The whole flow as one
// pure state machine, an overlay over the game screen that App opens and
// closes; the game underneath keeps syncing.
//
//   Listening -> Transcribing -> Thinking -> Review -> Printing -> Sent
//                      any of them -> Message (Try again / Close); Printing -> Report
//
// Transcribe and assist cost money: each is sent once, never again by itself.
// A print may be repeated (the proposal's id makes that harmless), so a lost
// answer or a 5xx is retried, the same id every time, for a bounded while. When
// that runs out without a clear answer the print is "unknown", never "failed".
// Nothing is printed without a tap on "Print".
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <functional>
#include <string>
#include <vector>

#include "backoff.h"
#include "input.h"
#include "platform.h"
#include "protocol.h"

namespace tcgd {

struct VoiceConfig {
  uint32_t maxListenMs = 10000;       // then it stops by itself
  uint32_t minClipMs = 100;
  uint32_t micStallMs = 3000;         // no sound data for this long: the microphone is broken
  uint32_t transcribeTimeoutMs = 45000;
  uint32_t assistTimeoutMs = 60000;   // > the server's 45 s; the device's HTTP client can't do more than 65
  uint32_t printTimeoutMs = 15000;
  uint32_t giveUpMs = 110000;         // no answer at all, connecting included
  uint32_t printRetryMs = 30000;      // a print is retried for this long
  uint32_t reviewIdleMs = 90000;      // an untouched review closes: cancelled, nothing printed
  uint32_t messageIdleMs = 60000;
  uint32_t sentMs = 4000;
  uint32_t tapGuardMs = 700;          // buttons rest this long after a page appears, or comes back, under the finger
};

enum class VoiceState { Closed, Listening, Transcribing, Thinking, Review, Printing, Sent, Report, Message };

// What became of one proposal.
enum class PrintOutcome {
  Waiting,  // not decided yet
  Queued,   // the server has it, once
  Refused,  // the server said no: nothing was queued
  Unknown,  // no clear answer: it may have been queued
  NotSent,  // never tried
};

struct PrintLine {
  VoiceProposal proposal;  // copies as chosen, 1-10
  PrintOutcome outcome = PrintOutcome::Waiting;
  std::string why;  // Refused: the server's sentence
};

class VoiceFlow {
 public:
  using Logger = std::function<void(const std::string&)>;
  VoiceFlow(const VoiceConfig& cfg, Rng& rng, Logger log) : cfg_(cfg), rng_(rng), log_(std::move(log)) {}

  // ---- driven by App -------------------------------------------------------------
  void open(long long gameId, uint64_t nowMs);  // starts listening
  // Closes whatever is open; the answer to a request still out is dropped.
  void close(const char* why);
  void tick(uint64_t nowMs);
  void onGesture(const Gesture& g, uint64_t nowMs);
  // Would a tap here start printing, or listen again? (App checks first that it can.)
  bool printOrRetryAt(int x, int y) const;
  void onKnob(int steps, uint64_t nowMs);
  void wifiLost(uint64_t nowMs);

  // The request to send now, or false; one at a time. Fills in everything but
  // the server and the bearer.
  bool nextRequest(uint64_t nowMs, HttpRequest& req, uint32_t& timeoutMs);
  // Its answer (a 401 is App's business).
  void onResponse(const HttpResponse& r, uint64_t nowMs);
  bool requestOut() const { return out_ != Op::None; }
  // The request that is out was cancelled: drop the connection.
  bool abortRequest() const { return out_ != Op::None && outSession_ != session_; }

  // ---- the microphone ---------------------------------------------------------------
  // The recording the microphone should be on for, 0 = off. A new number is a
  // new recording.
  uint32_t mic() const { return state_ == VoiceState::Listening ? session_ : 0; }
  void onMicLevel(uint32_t recording, uint32_t ms, int level, uint64_t nowMs);
  // The recording ended (mic() went away, or it was full). `pcm` is borrowed
  // while requestOut() or state() != Closed.
  void onMicClip(uint32_t recording, const int16_t* pcm, size_t samples, bool silent, uint64_t nowMs);
  void onMicFailed(uint32_t recording, const std::string& why, uint64_t nowMs);

  // ---- for the screen ------------------------------------------------------------------
  uint32_t revision() const { return revision_; }
  const VoiceConfig& config() const { return cfg_; }
  VoiceState state() const { return state_; }
  bool isOpen() const { return state_ != VoiceState::Closed; }
  bool hearing() const { return micMs_ > 0; }  // Listening: sound is coming in
  uint32_t msLeft() const { return micMs_ >= cfg_.maxListenMs ? 0 : cfg_.maxListenMs - micMs_; }
  static constexpr int kLevels = 24;
  int levelAt(int i) const { return levels_[i]; }  // the last ones, newest at kLevels - 1
  const std::string& heard() const { return heard_; }
  const AssistReply& reply() const { return reply_; }  // copies as chosen, 0 = skip
  int page() const { return page_; }
  int pages() const { return (int)reply_.proposals.size(); }
  const VoicePrinter& printer() const { return reply_.printers[printer_]; }
  bool reading() const { return reading_; }  // the assistant's whole message covers the page
  bool lastPage() const { return page_ + 1 >= pages(); }
  int toPrint() const;  // proposals with copies
  const std::vector<PrintLine>& lines() const { return lines_; }
  int printing() const { return line_; }  // the line being sent
  bool stopping() const { return stopping_; }
  bool retrying() const { return state_ == VoiceState::Printing && tries_ > 0; }  // this line, not the first time
  const std::string& message() const { return message_; }
  uint32_t frame(uint64_t nowMs) const { return nowMs < stateAt_ ? 0 : (uint32_t)((nowMs - stateAt_) / kFrameMs); }
  static constexpr uint32_t kFrameMs = 300;  // the pace of the "working" animation

 private:
  // The callers are different tasks, each with a time read a moment before its
  // call: one may be older than what another has just told us. Every public
  // function goes by the latest time seen, so "how long ago" is never negative
  // (as a uint64_t that would be forever).
  uint64_t latest(uint64_t nowMs) { return clock_ = nowMs > clock_ ? nowMs : clock_; }
  enum class Op { None, Transcribe, Assist, Print };
  void touch() { revision_++; }
  void log(const std::string& s) {
    if (log_) log_(s);
  }
  void go(VoiceState s, uint64_t nowMs);
  void say(const std::string& m, uint64_t nowMs);
  void listen(uint64_t nowMs);
  void reset();
  void stopListening(const char* why, uint64_t nowMs);
  void turnPage(int by, uint64_t nowMs);
  void startPrinting(uint64_t nowMs);
  void onPrintResponse(const HttpResponse& r, uint64_t nowMs);
  void settle(PrintOutcome o, const std::string& why, bool goOn, uint64_t nowMs);
  void finishPrinting(uint64_t nowMs);
  std::string errorText(const HttpResponse& r) const;

  VoiceConfig cfg_;
  Rng& rng_;
  Logger log_;
  uint32_t revision_ = 0;
  uint64_t clock_ = 0;

  VoiceState state_ = VoiceState::Closed;
  uint64_t stateAt_ = 0, touchedAt_ = 0;  // entered; last input since
  long long gameId_ = 0;
  // Counts recordings and cancellations: whatever comes back with another
  // number is late.
  uint32_t session_ = 0;

  uint32_t micMs_ = 0;
  uint64_t micAt_ = 0;
  int levels_[kLevels] = {};

  Op out_ = Op::None;
  uint32_t outSession_ = 0;
  Op want_ = Op::None;  // to be sent
  const int16_t* clip_ = nullptr;
  size_t clipSamples_ = 0;

  std::string heard_;
  AssistReply reply_;
  int page_ = 0;
  size_t printer_ = 0;
  bool reading_ = false;
  uint64_t pageAt_ = 0;

  std::vector<PrintLine> lines_;
  int line_ = 0;
  bool stopping_ = false;     // the user has had enough: no more after this one
  bool lost_ = false;         // an attempt at this line went unanswered
  int tries_ = 0;             // answers so far that settled nothing
  uint64_t lineAt_ = 0;       // its first attempt
  uint64_t retryAt_ = 0;
  Backoff backoff_{1000, 8000};
  std::string message_;
  uint32_t frameSeen_ = 0;
};

}  // namespace tcgd
