#include "voice.h"

#include <algorithm>

#include "layout.h"
#include "url.h"

namespace tcgd {

namespace {

const char* const kNoAnswer = "No answer from the server. Nothing was printed.";

// The API writes some of its errors in lower case ("not found").
std::string sentence(std::string s) {
  if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = (char)(s[0] - 'a' + 'A');
  return s;
}

const char* outcomeName(PrintOutcome o) {
  switch (o) {
    case PrintOutcome::Waiting: return "waiting";
    case PrintOutcome::Queued: return "queued";
    case PrintOutcome::Refused: return "refused";
    case PrintOutcome::Unknown: return "unknown";
    case PrintOutcome::NotSent: return "not-sent";
  }
  return "?";
}

}  // namespace

// ---- states --------------------------------------------------------------------------

void VoiceFlow::go(VoiceState s, uint64_t nowMs) {
  state_ = s;
  stateAt_ = touchedAt_ = nowMs;
  frameSeen_ = 0;
  touch();
}

// Everything but the revision, the session and a request that is still out.
void VoiceFlow::reset() {
  session_++;
  want_ = Op::None;
  clip_ = nullptr;
  clipSamples_ = 0;
  micMs_ = 0;
  std::fill(levels_, levels_ + kLevels, 0);
  heard_.clear();
  reply_ = AssistReply();
  page_ = 0;
  printer_ = 0;
  reading_ = false;
  lines_.clear();
  line_ = 0;
  stopping_ = false;
  message_.clear();
}

void VoiceFlow::listen(uint64_t nowMs) {
  reset();
  micAt_ = nowMs;
  go(VoiceState::Listening, nowMs);
  log("VOICE_LISTEN game=" + std::to_string(gameId_) + " recording=" + std::to_string(session_));
}

void VoiceFlow::open(long long gameId, uint64_t nowMs) {
  nowMs = latest(nowMs);
  gameId_ = gameId;
  listen(nowMs);
}

void VoiceFlow::close(const char* why) {
  if (!isOpen()) return;
  reset();
  state_ = VoiceState::Closed;
  touch();
  log(std::string("VOICE_CLOSED why=") + why);
}

void VoiceFlow::say(const std::string& m, uint64_t nowMs) {
  session_++;  // nothing that is still on its way counts any more
  want_ = Op::None;
  message_ = m;
  go(VoiceState::Message, nowMs);
  log("VOICE_MESSAGE text=\"" + m + "\"");
}

void VoiceFlow::wifiLost(uint64_t nowMs) {
  nowMs = latest(nowMs);
  if (state_ == VoiceState::Listening || state_ == VoiceState::Transcribing || state_ == VoiceState::Thinking)
    say("Wi-Fi was lost. Nothing was printed.", nowMs);
  // A review can wait for it, and prints are retried for a while.
}

void VoiceFlow::tick(uint64_t nowMs) {
  nowMs = latest(nowMs);
  uint64_t in = nowMs - stateAt_, idle = nowMs - touchedAt_;
  switch (state_) {
    case VoiceState::Closed:
      return;
    case VoiceState::Listening:
      if (nowMs - micAt_ >= cfg_.micStallMs) return onMicFailed(session_, "no sound from the microphone", nowMs);
      return;
    case VoiceState::Transcribing:
      if (want_ == Op::None && out_ == Op::None && in >= cfg_.micStallMs)
        return onMicFailed(session_, "no recording", nowMs);
      [[fallthrough]];
    case VoiceState::Thinking:
      if (in >= cfg_.giveUpMs) return say(kNoAnswer, nowMs);
      break;
    case VoiceState::Review:
      if (idle >= cfg_.reviewIdleMs) return close("idle");
      return;
    case VoiceState::Printing:
      if (out_ == Op::None && want_ == Op::Print) {
        if (stopping_ || nowMs - lineAt_ >= cfg_.printRetryMs)
          return settle(lost_ ? PrintOutcome::Unknown : PrintOutcome::NotSent, "", false, nowMs);
      }
      break;
    case VoiceState::Sent:
      if (in >= cfg_.sentMs) close("done");
      return;
    case VoiceState::Report:
    case VoiceState::Message:
      if (idle >= cfg_.messageIdleMs) close("idle");
      return;
  }
  uint32_t f = frame(nowMs);
  if (f != frameSeen_) {
    frameSeen_ = f;
    touch();
  }
}

// ---- microphone -------------------------------------------------------------------------

void VoiceFlow::onMicLevel(uint32_t recording, uint32_t ms, int level, uint64_t nowMs) {
  nowMs = latest(nowMs);
  if (recording == 0 || recording != mic()) return;
  micAt_ = nowMs;
  micMs_ = ms;
  std::copy(levels_ + 1, levels_ + kLevels, levels_);
  levels_[kLevels - 1] = std::max(0, std::min(100, level));
  touch();
  if (ms >= cfg_.maxListenMs) stopListening("time", nowMs);
}

void VoiceFlow::stopListening(const char* why, uint64_t nowMs) {
  log(std::string("VOICE_STOP why=") + why);
  go(VoiceState::Transcribing, nowMs);  // mic() goes to 0, and the clip arrives
}

void VoiceFlow::onMicClip(uint32_t recording, const int16_t* pcm, size_t samples, bool silent, uint64_t nowMs) {
  nowMs = latest(nowMs);
  if (recording != session_ || (state_ != VoiceState::Listening && state_ != VoiceState::Transcribing)) return;
  if (state_ == VoiceState::Listening) stopListening("full", nowMs);
  uint32_t ms = (uint32_t)(samples / 16);
  log("VOICE_CLIP ms=" + std::to_string(ms) + (silent ? " silent=true" : " silent=false"));
  if (ms < cfg_.minClipMs) return say("That was too short. Tap, speak, then tap again.", nowMs);
  if (silent) return say("Nothing was heard. Speak up, close to the counter.", nowMs);
  clip_ = pcm;
  clipSamples_ = samples;
  want_ = Op::Transcribe;
}

void VoiceFlow::onMicFailed(uint32_t recording, const std::string& why, uint64_t nowMs) {
  nowMs = latest(nowMs);
  if (recording != session_ || (state_ != VoiceState::Listening && state_ != VoiceState::Transcribing)) return;
  log("VOICE_MIC_FAILED why=\"" + why + "\"");
  say("Can't listen: " + why + ". Nothing was printed.", nowMs);
}

// ---- requests --------------------------------------------------------------------------------

bool VoiceFlow::nextRequest(uint64_t nowMs, HttpRequest& req, uint32_t& timeoutMs) {
  nowMs = latest(nowMs);
  if (out_ != Op::None || want_ == Op::None) return false;
  if (want_ == Op::Print && (nowMs < retryAt_ || stopping_)) return false;
  req.method = "POST";
  switch (want_) {
    case Op::Transcribe:
      req.path = voiceTranscribePath(gameId_);
      req.contentType = "audio/pcm";
      req.data = (const uint8_t*)clip_;  // little endian, like every machine this runs on
      req.dataLen = clipSamples_ * 2;
      timeoutMs = cfg_.transcribeTimeoutMs;
      break;
    case Op::Assist:
      req.path = voiceAssistPath(gameId_);
      req.body = assistRequestBody(heard_);
      timeoutMs = cfg_.assistTimeoutMs;
      break;
    default: {
      const PrintLine& l = lines_[line_];
      req.path = voicePrintPath(l.proposal.id);
      req.body = voicePrintBody(printer().id, l.proposal.copies);
      timeoutMs = cfg_.printTimeoutMs;
      break;
    }
  }
  out_ = want_;
  outSession_ = session_;
  want_ = Op::None;  // sent once; only a print is ever wanted again
  return true;
}

std::string VoiceFlow::errorText(const HttpResponse& r) const {
  if (r.status <= 0) return kNoAnswer;
  std::string m = sentence(parseError(r.body.data(), r.body.size()).message);
  if (m.empty()) m = "The server couldn't do it (error " + std::to_string(r.status) + ").";
  if (r.status == 429 && r.retryAfterSec > 0) {
    uint32_t s = r.retryAfterSec;
    m += " Try again in " + (s < 120 ? std::to_string(s) + " s." : std::to_string((s + 59) / 60) + " min.");
  }
  return m;
}

void VoiceFlow::onResponse(const HttpResponse& r, uint64_t nowMs) {
  nowMs = latest(nowMs);
  Op op = out_;
  bool late = outSession_ != session_;
  out_ = Op::None;
  if (op == Op::None) return;
  if (late) {
    log("VOICE_LATE http=" + std::to_string(r.status));  // cancelled meanwhile
    return;
  }
  if (op == Op::Print) return onPrintResponse(r, nowMs);
  if (op == Op::Transcribe) {
    clip_ = nullptr;
    clipSamples_ = 0;
  }
  if (r.status < 200 || r.status > 299) {
    log(std::string("VOICE_FAILED op=") + (op == Op::Assist ? "assist" : "transcribe") +
        " http=" + std::to_string(r.status) + (r.error.empty() ? "" : " error=\"" + r.error + "\""));
    return say(errorText(r), nowMs);
  }
  std::string err;
  if (op == Op::Transcribe) {
    if (!parseTranscribeResponse(r.body.data(), r.body.size(), heard_, err)) {
      log("VOICE_BAD op=transcribe error=\"" + err + "\"");
      return say("The server's answer made no sense. Nothing was printed.", nowMs);
    }
    log("VOICE_HEARD bytes=" + std::to_string(heard_.size()));  // the words themselves stay out of the log
    want_ = Op::Assist;
    return go(VoiceState::Thinking, nowMs);
  }
  AssistReply a;
  if (!parseAssistResponse(r.body.data(), r.body.size(), a, err)) {
    log("VOICE_BAD op=assist error=\"" + err + "\"");
    return say("The server's answer made no sense. Nothing was printed.", nowMs);
  }
  log("VOICE_PROPOSALS n=" + std::to_string(a.proposals.size()) + " printers=" + std::to_string(a.printers.size()));
  a.message = sentence(a.message);
  if (a.proposals.empty()) return say(a.message, nowMs);
  reply_ = a;
  page_ = 0;
  printer_ = 0;
  pageAt_ = nowMs;
  go(VoiceState::Review, nowMs);
}

// ---- printing -----------------------------------------------------------------------------------

int VoiceFlow::toPrint() const {
  int n = 0;
  for (const VoiceProposal& p : reply_.proposals) n += p.copies > 0;
  return n;
}

void VoiceFlow::startPrinting(uint64_t nowMs) {
  lines_.clear();
  for (const VoiceProposal& p : reply_.proposals) {
    if (p.copies <= 0) continue;
    lines_.emplace_back();
    lines_.back().proposal = p;
  }
  if (lines_.empty()) return;
  line_ = 0;
  stopping_ = false;
  lost_ = false;
  tries_ = 0;
  lineAt_ = nowMs;
  retryAt_ = nowMs;
  backoff_.reset();
  want_ = Op::Print;
  log("VOICE_PRINTING n=" + std::to_string(lines_.size()) + " printer=" + std::to_string(printer().id));
  go(VoiceState::Printing, nowMs);
}

// The current line is decided; `goOn`: try the next one too.
void VoiceFlow::settle(PrintOutcome o, const std::string& why, bool goOn, uint64_t nowMs) {
  lines_[line_].outcome = o;
  lines_[line_].why = why;
  log("VOICE_PRINT id=" + lines_[line_].proposal.id + " copies=" + std::to_string(lines_[line_].proposal.copies) +
      " result=" + outcomeName(o));
  want_ = Op::None;
  if (!goOn || stopping_ || line_ + 1 >= (int)lines_.size()) return finishPrinting(nowMs);
  line_++;
  lost_ = false;
  tries_ = 0;
  lineAt_ = nowMs;
  retryAt_ = nowMs;
  backoff_.reset();
  want_ = Op::Print;
  touch();
}

void VoiceFlow::finishPrinting(uint64_t nowMs) {
  int n[5] = {};
  for (PrintLine& l : lines_) {
    if (l.outcome == PrintOutcome::Waiting) l.outcome = PrintOutcome::NotSent;
    n[(int)l.outcome]++;
  }
  bool all = n[(int)PrintOutcome::Queued] == (int)lines_.size();
  log("VOICE_DONE queued=" + std::to_string(n[(int)PrintOutcome::Queued]) +
      " refused=" + std::to_string(n[(int)PrintOutcome::Refused]) +
      " unknown=" + std::to_string(n[(int)PrintOutcome::Unknown]) +
      " not_sent=" + std::to_string(n[(int)PrintOutcome::NotSent]));
  go(all ? VoiceState::Sent : VoiceState::Report, nowMs);
}

void VoiceFlow::onPrintResponse(const HttpResponse& r, uint64_t nowMs) {
  VoicePrintResult pr;
  std::string err;
  if (r.status >= 200 && r.status <= 299 && parseVoicePrintResponse(r.body.data(), r.body.size(), pr, err)) {
    log("VOICE_JOB job=" + std::to_string(pr.jobId) + (pr.duplicate ? " duplicate=true" : " duplicate=false"));
    return settle(PrintOutcome::Queued, "", true, nowMs);
  }
  ApiError ae = parseError(r.body.data(), r.body.size());
  bool ours = !ae.message.empty() || !ae.code.empty();  // the API itself said so, not a proxy in between
  // Anything but the API's own refusal leaves open whether it was queued.
  // print_unknown is the API saying that it doesn't know either.
  bool refused = ae.code != "print_unknown" &&
                 ((r.status >= 300 && r.status <= 499 && r.status != 408) || (r.status >= 500 && ours));
  if (!refused) lost_ = true;
  bool again = !refused || r.status >= 500 || r.status == 429;
  if (!again) {
    // After an unanswered attempt even a refusal (say, the proposal expired in
    // between) doesn't prove that the first one came to nothing.
    if (lost_) return settle(PrintOutcome::Unknown, "", false, nowMs);
    return settle(PrintOutcome::Refused, errorText(r), true, nowMs);
  }
  uint32_t d = r.status == 429 ? std::max(1u, (unsigned)r.retryAfterSec) * 1000 : backoff_.nextDelayMs(rng_.next32());
  log("VOICE_RETRY id=" + lines_[line_].proposal.id + " http=" + std::to_string(r.status) + " delay_ms=" +
      std::to_string(d) + (r.error.empty() ? "" : " error=\"" + r.error + "\""));
  if (stopping_ || nowMs + d - lineAt_ >= cfg_.printRetryMs) {
    if (lost_) return settle(PrintOutcome::Unknown, "", false, nowMs);
    return settle(PrintOutcome::Refused, errorText(r), false, nowMs);
  }
  tries_++;
  retryAt_ = nowMs + d;
  want_ = Op::Print;
  touch();
}

// ---- input -----------------------------------------------------------------------------------------

void VoiceFlow::turnPage(int by, uint64_t nowMs) {
  page_ = std::max(0, std::min(pages() - 1, page_ + by));
  pageAt_ = nowMs;
  touch();
}

void VoiceFlow::onKnob(int steps, uint64_t nowMs) {
  nowMs = latest(nowMs);
  touchedAt_ = nowMs;
  if (state_ != VoiceState::Review || reading_) return;
  int& c = reply_.proposals[page_].copies;
  int v = std::max(0, std::min(kMaxVoiceCopies, c + steps));
  if (v == c) return;
  c = v;
  touch();
}

bool VoiceFlow::printOrRetryAt(int x, int y) const {
  if (reading_) return false;
  int b = voiceButtonAt(x, y);
  return (state_ == VoiceState::Review && lastPage() && b == 1) || (state_ == VoiceState::Message && b == 0);
}

void VoiceFlow::onGesture(const Gesture& g, uint64_t nowMs) {
  nowMs = latest(nowMs);
  touchedAt_ = nowMs;
  bool tap = g.type == GestureType::Tap;
  switch (state_) {
    case VoiceState::Closed:
      return;
    case VoiceState::Listening:
      if (isBack(g)) return close("cancelled");
      if (tap) stopListening("tap", nowMs);
      return;
    case VoiceState::Transcribing:
    case VoiceState::Thinking:
      if (isBack(g)) close("cancelled");
      return;
    case VoiceState::Review: {
      if (reading_) {
        // Whatever it was, it only leads back.
        reading_ = false;
        pageAt_ = nowMs;
        return touch();
      }
      if (g.type == GestureType::SwipeRight && page_ > 0) return turnPage(-1, nowMs);
      if (g.type == GestureType::SwipeLeft && !lastPage()) return turnPage(1, nowMs);
      if (isBack(g)) return close("cancelled");
      if (!tap) return;
      if (reply_.printers.size() > 1 && voicePrinterRowAt(g.x, g.y)) {
        printer_ = (printer_ + 1) % reply_.printers.size();
        return touch();
      }
      if (voiceSaidAt(g.x, g.y) && !reply_.message.empty()) {
        reading_ = true;
        return touch();
      }
      // A second tap meant for the page before mustn't print this one, or lose it.
      int b = nowMs - pageAt_ < cfg_.tapGuardMs ? -1 : voiceButtonAt(g.x, g.y);
      if (b == 0) return close("cancelled");
      if (b != 1) return;
      if (!lastPage()) return turnPage(1, nowMs);
      return startPrinting(nowMs);
    }
    case VoiceState::Printing:
      // What was sent can't be taken back; what wasn't, stays unsent.
      if (isBack(g) && !stopping_) {
        stopping_ = true;
        log("VOICE_STOPPING");
        touch();
      }
      return;
    case VoiceState::Sent:
    case VoiceState::Report:  // comes up by itself: not under a finger that is already down
      if (isBack(g) || (tap && nowMs - stateAt_ >= cfg_.tapGuardMs)) close("done");
      return;
    case VoiceState::Message: {
      if (isBack(g)) return close("done");
      if (!tap) return;
      int b = nowMs - stateAt_ < cfg_.tapGuardMs ? -1 : voiceButtonAt(g.x, g.y);
      if (b == 1) return close("done");
      if (b == 0 && !requestOut()) listen(nowMs);
      return;
    }
  }
}

}  // namespace tcgd
