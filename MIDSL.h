#pragma once

#include "IPlug_include_in_plug_hdr.h"
#include "MidilangParser.h"
#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

const int kNumPresets = 1;

enum EParams
{
  kNumParams
};

enum EControlTags
{
  kCtrlCodeEditor = 0,
  kCtrlApplyButton,
  kCtrlErrorText,
  kCtrlLogo,
  kNumCtrlTags
};

using namespace iplug;
using namespace igraphics;

class MIDSL final : public Plugin
{
public:
  MIDSL(const InstanceInfo& info);

#if IPLUG_EDITOR
  bool OnHostRequestingSupportedViewConfiguration(int width, int height) override;
  void OnHostSelectedViewConfiguration(int width, int height) override;
  void OnIdle() override;
  bool OnKeyDown(const IKeyPress& key) override;
  bool OnKeyUp(const IKeyPress& key) override;
  bool ForwardKeyToEditor(const IKeyPress& key, bool isUp);
  int mNavKeyDownSeen = -1;   // VK of a forwarded key-down awaiting its key-up
  int mLastNavKeyUpVK = -1;   // last key-up forwarded (REAPER double-send dedupe)
  std::chrono::steady_clock::time_point mLastNavKeyUpTime{};
#endif

  // The DSL data model and parser live in MidilangParser.h (PEGTL-based).
  using ScaleDegree = midilang::ScaleDegree;
  using ProgramState = midilang::ProgramState;

#if IPLUG_DSP // http://bit.ly/2S64BDd
public:
  void ProcessBlock(sample** inputs, sample** outputs, int nFrames) override;
  void ProcessMidiMsg(const IMidiMsg& msg) override;
#endif

private:
  // The UI thread publishes program sets through a short critical section.
  // The audio thread copies the shared_ptr under a try_lock and falls back
  // to its previous snapshot when the lock is briefly held, so it never
  // blocks. Published vectors are immutable (const), and the audio thread's
  // shared_ptr copy keeps the data alive for the whole block.
  std::mutex mProgramsMutex;
  std::shared_ptr<const std::vector<ProgramState>> mProgramsPtr;   // guarded by mProgramsMutex
  std::shared_ptr<const std::vector<ProgramState>> mLastPrograms;  // audio thread only

  std::string mProgramText;
  std::atomic<int> mProgramRevision {1};

  bool SerializeState(IByteChunk& chunk) const override;
  int UnserializeState(const IByteChunk& chunk, int startPos) override;
  void OnRestoreState() override;
  void ApplyProgram(const std::string& text);

#if IPLUG_EDITOR
  void HandleEditorMessage(const char* json);
  void SendEditorDocument();
  void SendTransport(bool force = false);

  bool mEditorReady = false;
  int mLastSentStep = -1;
  bool mLastSentPlaying = false;
  int mLastSentRevision = 0;
#endif

#if IPLUG_DSP
  // Programs (--- blocks, parallel parts, or sequenced parts) tracked for the
  // editor transport flash; extra programs still play, without a flash.
  static constexpr int kMaxEditorBlocks = 32;
  std::atomic<bool> mTransportRunning {false};
  std::atomic<int> mTransportSteps[kMaxEditorBlocks] {}; // per-block active rhythm leaf (-1 = none)
  std::atomic<double> mBarProgress {-1.};
  std::atomic<double> mAbsBar {-1.};
  // Active stacked voices per block. The channel is captured at note-on so
  // time-varying channels still turn notes off where they started.
  struct ActiveVoice
  {
    int voice;   // stacked voice index
    int note;    // sounding MIDI note number
    int channel; // 0-based MIDI channel of the note-on
  };
  std::vector<std::vector<ActiveVoice>> mActiveVoices;
  double mLastProcessedPPQ = -1.;
#endif
};
