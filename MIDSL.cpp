#include "MIDSL.h"
#include "IPlug_include_in_plug_src.h"
#include "IControls.h"
#include "IWebViewControl.h"
#include "IPlugPaths.h"
#include "json.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <cctype>
#include <cstdint>
#include <string>
#include <vector>

#ifdef OS_WIN
extern HINSTANCE gHINSTANCE;
#endif

using namespace iplug;
using namespace igraphics;
using ScaleDegree = midilang::ScaleDegree;

// ---------------------------------------------------------------------------
// Multi-bar pattern mapping
// ---------------------------------------------------------------------------

static constexpr double kStepEpsilon = 1e-9;

static int DegreeToMidiNote(ScaleDegree sd, int baseNote, int octave, const std::vector<int>& scaleIntervals, int degreeShift, int transpose)
{
  // Degree, shift and octave are user-supplied and unbounded; do all
  // arithmetic in 64-bit before the final clamp.
  // Degrees are never zero: 1 is the tonic and -1 is one scale step below it
  // (-2 is two steps below, and so on). Convert the degree to a 0-based scale
  // position first, then apply the shift in scale-step space.
  const int64_t degree = static_cast<int64_t>(sd.degree);
  const int64_t baseDegreePos = (degree >= 1) ? degree - 1 : degree;
  const int64_t scalePos = baseDegreePos + degreeShift;
  // Signed on purpose: scalePos may be negative for degrees below 1.
  const int64_t scaleSize = scaleIntervals.empty() ? 7 : static_cast<int64_t>(scaleIntervals.size());
  int64_t octaveOffset = scalePos / scaleSize;
  int64_t scaleIndex = scalePos % scaleSize;
  if (scaleIndex < 0)
  {
    scaleIndex += scaleSize;
    --octaveOffset;
  }

  const int interval = scaleIntervals.empty() ? 0 : scaleIntervals[static_cast<size_t>(scaleIndex) % scaleIntervals.size()];
  const int64_t midiNote = 12 * (static_cast<int64_t>(octave) + 1)
    + baseNote
    + 12 * octaveOffset
    + interval
    + sd.alteration
    + transpose;
  return static_cast<int>(std::clamp<int64_t>(midiNote, 0, 127));
}

static double BeatToSampleOffset(double beatPos, double blockStartBeat, double blockEndBeat, int nFrames)
{
  if (nFrames <= 0)
    return 0.0;

  const double beatSpan = blockEndBeat - blockStartBeat;
  if (beatSpan <= 0.)
    return 0.0;

  const double t = (beatPos - blockStartBeat) / beatSpan;
  const double clamped = std::clamp(t, 0.0, 1.0);
  return clamped * static_cast<double>(nFrames - 1);
}

static constexpr char kDefaultProgram[] =
  "rhythm o\n"
  "scale_degree 1\n"
  "key c\n"
  "octave 3\n"
  "scale maj\n"
  "velocity 100\n"
  "degree_shift 0\n"
  "transpose 0\n"
  "channel 1";

class MidilangWebViewControl : public IWebViewControl
{
public:
  using OnContentLoadedFunc = std::function<void(IWebViewControl*)>;

  MidilangWebViewControl(const IRECT& bounds, OnReadyFunc readyFunc, OnMessageFunc msgFunc,
                         OnContentLoadedFunc contentLoadedFunc, bool enableDevTools)
  : IWebViewControl(bounds, true, readyFunc, msgFunc, enableDevTools)
  , mOnContentLoadedFunc(contentLoadedFunc)
  {
  }

  void OnWebContentLoaded() override
  {
    IWebViewControl::OnWebContentLoaded();
    DBGMSG("MIDILANG editor page loaded\n");
    if (mOnContentLoadedFunc)
      mOnContentLoadedFunc(this);
  }

private:
  OnContentLoadedFunc mOnContentLoadedFunc;
};

static void LoadCodeEditor(IWebViewControl* pControl, const char* bundleID)
{
#if defined(OS_MAC) || defined(OS_IOS)
  pControl->LoadFile("index.html", bundleID);
#elif defined(OS_WIN)
  WDL_String indexPath;
  PluginPath(indexPath, gHINSTANCE);
  indexPath.Append("web/index.html");
  pControl->LoadFile(indexPath.Get());
#else
  WDL_String indexPath(__FILE__);
  indexPath.remove_filepart();
  indexPath.Append("/resources/web/index.html");
  pControl->LoadFile(indexPath.Get());
#endif
}

MIDSL::MIDSL(const InstanceInfo& info)
: iplug::Plugin(info, MakeConfig(kNumParams, kNumPresets))
{
  ApplyProgram(kDefaultProgram);

#if IPLUG_DSP
  SetTailSize(4410000);
#endif

#if IPLUG_EDITOR // http://bit.ly/2S64BDd
  mProgramText = kDefaultProgram;

  mMakeGraphicsFunc = [&]() {
    return MakeGraphics(*this, PLUG_WIDTH, PLUG_HEIGHT, PLUG_FPS, GetScaleForScreen(PLUG_WIDTH, PLUG_HEIGHT));
  };

  mLayoutFunc = [&](IGraphics* pGraphics) {
    pGraphics->SetLayoutOnResize(true);

    const IRECT bounds = pGraphics->GetBounds().GetPadded(-10.f);
    const IRECT topBounds = bounds.GetFromTop(40.f);
    const IRECT logoBounds = topBounds.GetFromRight(110.f).GetCentredInside(100.f, 30.f);
    const IRECT buttonBounds = bounds.GetFromBottom(40.f);
    const IRECT errorBounds = bounds.GetReducedFromBottom(50.f).GetFromBottom(45.f);
    const IRECT editorBounds = bounds.GetReducedFromBottom(105.f).GetReducedFromTop(45.f);

    if (auto* pEditor = pGraphics->GetControlWithTag(kCtrlCodeEditor))
    {
      pGraphics->GetControl(0)->SetTargetAndDrawRECTs(pGraphics->GetBounds());
      pGraphics->GetControlWithTag(kCtrlLogo)->SetTargetAndDrawRECTs(logoBounds);
      pEditor->SetTargetAndDrawRECTs(editorBounds);
      pGraphics->GetControlWithTag(kCtrlErrorText)->SetTargetAndDrawRECTs(errorBounds);
      pGraphics->GetControlWithTag(kCtrlApplyButton)->SetTargetAndDrawRECTs(buttonBounds);
      return;
    }

    pGraphics->LoadFont("Roboto-Regular", ROBOTO_FN);
    pGraphics->AttachPanelBackground(COLOR_GRAY);

    // Hosts that forward keyboard input through the plugin's root view (e.g.
    // REAPER's VST3 wrapper) reach keys here when no control consumes them;
    // pass the text-navigation keys on to the embedded editor.
    pGraphics->SetKeyHandlerFunc([this](const IKeyPress& key, bool isUp) {
      return ForwardKeyToEditor(key, isUp);
    });

    bool enableDevTools = false;
#ifdef DEBUG
    enableDevTools = true;
#endif

    pGraphics->AttachControl(new ISVGControl(logoBounds, pGraphics->LoadSVG("logo.svg")), kCtrlLogo);

    mEditorReady = false;
    pGraphics->AttachControl(new MidilangWebViewControl(editorBounds,
      [this](IWebViewControl* pControl) {
        LoadCodeEditor(pControl, GetBundleID());
      },
      [this](IWebViewControl* pControl, const char* json) {
        HandleEditorMessage(json);
      },
      [this](IWebViewControl* pControl) {
        mEditorReady = true;
        SendEditorDocument();
      },
      enableDevTools), kCtrlCodeEditor);

    pGraphics->AttachControl(new IMultiLineTextControl(errorBounds,
                                                       "",
                                                       DEFAULT_TEXT.WithSize(16.f).WithFGColor(COLOR_RED).WithAlign(EAlign::Near).WithVAlign(EVAlign::Top),
                                                       IColor(255, 45, 25, 25)),
                             kCtrlErrorText);

    auto applyAction = [this](IControl* pCaller) {
      if (mEditorReady && GetUI())
      {
        if (auto* pEditor = dynamic_cast<IWebViewControl*>(GetUI()->GetControlWithTag(kCtrlCodeEditor)))
          pEditor->EvaluateJavaScript("window.midilang && window.midilang.requestApply();");
      }

      SplashClickActionFunc(pCaller);
    };

    pGraphics->AttachControl(new IVButtonControl(buttonBounds, applyAction, "Apply"), kCtrlApplyButton);
  };
#endif
}

void MIDSL::ApplyProgram(const std::string& text)
{
  mProgramText = text;

  std::vector<ProgramState> programs;
  std::string combinedError;

  // Split text by lines containing only '---' (with optional whitespace)
  std::vector<std::string> blocks;
  std::string currentBlock;
  std::istringstream stream(text);
  std::string line;
  while (std::getline(stream, line))
  {
    std::string trimmed = line;
    while (!trimmed.empty() && (trimmed.back() == '\r' || trimmed.back() == ' ' || trimmed.back() == '\t'))
      trimmed.pop_back();
    while (!trimmed.empty() && (trimmed.front() == ' ' || trimmed.front() == '\t'))
      trimmed.erase(trimmed.begin());

    if (trimmed == "---")
    {
      blocks.push_back(currentBlock);
      currentBlock.clear();
    }
    else
    {
      currentBlock += line + "\n";
    }
  }
  blocks.push_back(currentBlock);

  for (size_t i = 0; i < blocks.size(); ++i)
  {
    std::string err;
    std::vector<ProgramState> blockPrograms = midilang::ParseProgramSet(blocks[i].c_str(), &err);
    if (blockPrograms.empty())
    {
      if (combinedError.empty())
      {
        combinedError = "Block " + std::to_string(i + 1) + ": " + err;
      }
    }
    programs.insert(programs.end(), blockPrograms.begin(), blockPrograms.end());
  }

  std::string parseError = combinedError;

  // Publish the new program set under the mutex. The audio thread either
  // picks this snapshot up on its next block or keeps its previous one; the
  // shared_ptr reference count guarantees nothing it reads is freed.
  {
    auto published = std::make_shared<const std::vector<ProgramState>>(std::move(programs));
    std::lock_guard<std::mutex> lock(mProgramsMutex);
    mProgramsPtr = std::move(published);
  }

#if IPLUG_DSP
  for (int i = 0; i < kMaxEditorBlocks; ++i)
    mTransportSteps[i].store(-1);
#endif

  const int revision = mProgramRevision.fetch_add(1) + 1;

  if (GetUI())
  {
    if (auto* pError = dynamic_cast<ITextControl*>(GetUI()->GetControlWithTag(kCtrlErrorText)))
    {
      if (parseError.empty())
      {
        pError->SetText(DEFAULT_TEXT.WithSize(16.f).WithFGColor(COLOR_GREEN).WithAlign(EAlign::Near).WithVAlign(EVAlign::Top));
        pError->SetStr("Applied successfully!");
      }
      else
      {
        pError->SetText(DEFAULT_TEXT.WithSize(16.f).WithFGColor(COLOR_RED).WithAlign(EAlign::Near).WithVAlign(EVAlign::Top));
        pError->SetStr(parseError.c_str());
      }
      pError->SetDirty();
    }

    if (auto* pEditor = dynamic_cast<IWebViewControl*>(GetUI()->GetControlWithTag(kCtrlCodeEditor)))
    {
      const nlohmann::json message = {{"revision", revision}};
      const std::string script = "window.midilang && window.midilang.markApplied(" + message.dump() + ");";
      pEditor->EvaluateJavaScript(script.c_str());
    }
  }

#if IPLUG_EDITOR
  SendTransport(true);
#endif
}

bool MIDSL::SerializeState(IByteChunk& chunk) const
{
  bool savedOK = SerializeParams(chunk);
  savedOK &= chunk.PutStr(mProgramText.c_str()) > 0;
  return savedOK;
}

int MIDSL::UnserializeState(const IByteChunk& chunk, int startPos)
{
  int pos = UnserializeParams(chunk, startPos);

  if (pos < 0)
    return pos;

  // Read the saved program text. States saved by versions that did not store
  // it end here; keep the default program in that case instead of failing.
  WDL_String text;
  const int textPos = chunk.GetStr(text, pos);

  if (textPos < 0)
    return pos;

  ApplyProgram(text.Get());
  return textPos;
}

void MIDSL::OnRestoreState()
{
#if IPLUG_EDITOR
  SendEditorDocument();
#endif
}

#if IPLUG_EDITOR

void MIDSL::HandleEditorMessage(const char* json)
{
  if (!json)
    return;

  const auto message = nlohmann::json::parse(json, nullptr, false);
  if (message.is_discarded() || !message.is_object())
    return;

  const auto type = message.find("type");
  if (type == message.end() || !type->is_string())
    return;

  if (*type == "apply")
  {
    const auto text = message.find("text");
    if (text != message.end() && text->is_string())
      ApplyProgram(text->get<std::string>());
  }
  else if (*type == "edited")
  {
    if (GetUI())
    {
      if (auto* pError = dynamic_cast<ITextControl*>(GetUI()->GetControlWithTag(kCtrlErrorText)))
      {
        pError->ClearStr();
        pError->SetDirty();
      }
    }
  }
}

void MIDSL::SendEditorDocument()
{
  if (!mEditorReady || !GetUI())
    return;

  auto* pEditor = dynamic_cast<IWebViewControl*>(GetUI()->GetControlWithTag(kCtrlCodeEditor));
  if (!pEditor)
    return;

  const nlohmann::json message = {
    {"text", mProgramText},
    {"revision", mProgramRevision.load()}
  };
  const std::string script = "window.midilang && window.midilang.setDocument(" + message.dump() + ");";
  pEditor->EvaluateJavaScript(script.c_str());
  SendTransport(true);
}

void MIDSL::SendTransport(bool force)
{
  if (!mEditorReady || !GetUI())
    return;

  auto* pEditor = dynamic_cast<IWebViewControl*>(GetUI()->GetControlWithTag(kCtrlCodeEditor));
  if (!pEditor)
    return;

  bool playing = false;
  std::vector<int> steps;
  double barProgress = -1.;
  double absBar = -1.;
#if IPLUG_DSP
  playing = mTransportRunning.load();
  for (int i = 0; i < kMaxEditorBlocks; ++i)
    steps.push_back(mTransportSteps[i].load());
  barProgress = mBarProgress.load();
  absBar = mAbsBar.load();
#endif
  const int revision = mProgramRevision.load();
  const int step = steps.empty() ? -1 : steps[0];

  // While playing, the position advances every block, so always send; when
  // stopped the state is static and repeated messages are skipped.
  if (!force && !playing && playing == mLastSentPlaying && step == mLastSentStep && revision == mLastSentRevision)
    return;

  mLastSentPlaying = playing;
  mLastSentStep = step;
  mLastSentRevision = revision;

  const nlohmann::json message = {
    {"playing", playing},
    {"step", step},
    {"steps", steps},
    {"barProgress", barProgress},
    {"absBar", absBar},
    {"revision", revision}
  };
  const std::string script = "window.midilang && window.midilang.setTransport(" + message.dump() + ");";
  pEditor->EvaluateJavaScript(script.c_str());
}

void MIDSL::OnIdle()
{
  SendTransport();
}
#endif

#if IPLUG_EDITOR
namespace
{
  // KeyboardEvent.key names as CodeMirror's keymap expects them, for the
  // navigation keys that hosts forward to the plugin (see IPlugVST3_View).
  const char* EditorEventKey(int vk)
  {
    switch (vk)
    {
      case kVK_LEFT:  return "ArrowLeft";
      case kVK_RIGHT: return "ArrowRight";
      case kVK_UP:    return "ArrowUp";
      case kVK_DOWN:  return "ArrowDown";
      case kVK_HOME:  return "Home";
      case kVK_END:   return "End";
      case kVK_PRIOR: return "PageUp";
      case kVK_NEXT:  return "PageDown";
      default:        return nullptr;
    }
  }
}

bool MIDSL::ForwardKeyToEditor(const IKeyPress& key, bool isUp)
{
  const char* eventName = EditorEventKey(key.VK);
  if (!eventName)
    return false;

  if (isUp)
  {
    // A matching forwarded key-down already drove the editor; consume the up.
    if (mNavKeyDownSeen == key.VK)
    {
      mNavKeyDownSeen = -1;
      return true;
    }

    // REAPER can deliver navigation keys as key-up messages only, twice per
    // press. Replay the first and swallow immediate duplicates (auto-repeat
    // presses are spaced far wider apart than the duplicate pair).
    const auto now = std::chrono::steady_clock::now();
    if (mLastNavKeyUpVK == key.VK && now - mLastNavKeyUpTime < std::chrono::milliseconds(2))
      return true;

    mLastNavKeyUpVK = key.VK;
    mLastNavKeyUpTime = now;
  }
  else
  {
    mNavKeyDownSeen = key.VK;
  }

  if (!mEditorReady || !GetUI())
    return false;

  if (auto* pEditor = dynamic_cast<IWebViewControl*>(GetUI()->GetControlWithTag(kCtrlCodeEditor)))
  {
    WDL_String script;
    script.SetFormatted(160, "window.midilang && window.midilang.key('%s', %s, %s, false, %s);",
                        eventName, key.S ? "true" : "false", key.A ? "true" : "false",
                        key.C ? "true" : "false");
    pEditor->EvaluateJavaScript(script.Get());
    return true;
  }

  return false;
}

bool MIDSL::OnKeyDown(const IKeyPress& key)
{
  return ForwardKeyToEditor(key, false);
}

bool MIDSL::OnKeyUp(const IKeyPress& key)
{
  return ForwardKeyToEditor(key, true);
}

bool MIDSL::OnHostRequestingSupportedViewConfiguration(int width, int height)
{
  return ConstrainEditorResize(width, height);
}

void MIDSL::OnHostSelectedViewConfiguration(int width, int height)
{
  if (GetUI())
    GetUI()->Resize(width, height, 1.f, true);
}
#endif

#if IPLUG_DSP
void MIDSL::ProcessBlock(sample** inputs, sample** outputs, int nFrames)
{
  // One snapshot per block: the UI thread may publish a new program set at
  // any moment; this block keeps using the version loaded here. If the
  // publish mutex is briefly held, keep the last snapshot taken on this
  // thread (mLastPrograms is only ever touched from the audio thread).
  std::shared_ptr<const std::vector<ProgramState>> publishedPrograms;
  if (mProgramsMutex.try_lock())
  {
    mLastPrograms = mProgramsPtr;
    publishedPrograms = mProgramsPtr;
    mProgramsMutex.unlock();
  }
  else
  {
    publishedPrograms = mLastPrograms;
  }
  static const std::vector<ProgramState> kNoPrograms;
  const std::vector<ProgramState>& activePrograms =
    publishedPrograms ? *publishedPrograms : kNoPrograms;

  const int nOutChans = NOutChansConnected();
  const int nInChans = NInChansConnected();
  const bool transportRunning = GetTransportIsRunning();
  std::array<int, kMaxEditorBlocks> transportSteps;
  transportSteps.fill(-1);

  if (!transportRunning)
  {
    // Iterate the voices vector (audio-thread owned); each note-off goes to
    // the channel the note was started on.
    for (size_t b = 0; b < mActiveVoices.size(); ++b)
    {
      for (const auto& active : mActiveVoices[b])
      {
        IMidiMsg noteOff;
        noteOff.MakeNoteOffMsg(active.note, 0, active.channel);
        SendMidiMsg(noteOff);
      }
    }
    mActiveVoices.clear();

    mLastProcessedPPQ = -1.;
    mBarProgress.store(-1.);
    mAbsBar.store(-1.);
  }
  else
  {
    const double ppq = GetPPQPos();
    const double bpm = GetTempo();
    const double sampleRate = GetSampleRate();

    if (ppq >= 0. && bpm > 0. && sampleRate > 0.)
    {
      int numerator = 4;
      int denominator = 4;
      GetTimeSig(numerator, denominator);
      const double beatsPerBar = (denominator > 0) ? (static_cast<double>(numerator) * 4.0 / static_cast<double>(denominator)) : 0.0;
      if (beatsPerBar > 0.)
      {
        // Fractional position within the current bar (0..1) for editor flashing
        // of every line's active token.
        const double absBar = ppq / beatsPerBar;
        double barProgress = std::fmod(absBar, 1.0);
        if (barProgress < 0.)
          barProgress += 1.0;
        mBarProgress.store(barProgress);
        mAbsBar.store(absBar);

        const double beatsPerSecond = bpm / 60.0;
        const double blockDurationBeats = (static_cast<double>(nFrames) / sampleRate) * beatsPerSecond;
        const double blockStartBeat = ppq;
        const double blockEndBeat = blockStartBeat + blockDurationBeats;

        const double startBeat = (mLastProcessedPPQ >= 0.) ? std::max(mLastProcessedPPQ, blockStartBeat) : blockStartBeat;
        mLastProcessedPPQ = blockEndBeat;

        if (mActiveVoices.size() != activePrograms.size())
          mActiveVoices.resize(activePrograms.size());

        for (size_t progIdx = 0; progIdx < activePrograms.size(); ++progIdx)
        {
          const auto& prog = activePrograms[progIdx];
          auto& activeVoicesForProg = mActiveVoices[progIdx];

          // Every sampled field must be non-empty: ProcessBlock takes
          // modulo each list's size below, and an empty list would be a
          // division by zero.
          if (!prog.valid || prog.rhythmSlices.empty() || prog.scaleDegreeSlices.empty() ||
              prog.keySlices.empty() || prog.octaveSlices.empty() || prog.scaleSlices.empty() ||
              prog.velocitySlices.empty() || prog.degreeShiftSlices.empty() ||
              prog.transposeSlices.empty() || (prog.hasNote && prog.noteSlices.empty()))
            continue;

          const double periodBeats = prog.rhythmPeriodBars * beatsPerBar;
          if (periodBeats <= 0.)
            continue;

          if (progIdx < kMaxEditorBlocks)
          {
            transportSteps[progIdx] = midilang::RhythmSourceIndexAt(prog, ppq / beatsPerBar);
          }

          const int64_t c0 = static_cast<int64_t>(std::floor(startBeat / periodBeats + kStepEpsilon));
          const int64_t c1 = static_cast<int64_t>(std::floor(blockEndBeat / periodBeats + kStepEpsilon));

          for (int64_t cycle = c0; cycle <= c1; ++cycle)
          {
            const double cycleStartBeat = static_cast<double>(cycle) * periodBeats;

            for (const auto& slice : prog.rhythmSlices)
            {
              if (std::find(slice.values.begin(), slice.values.end(), midilang::ERhythmAction::Hit) == slice.values.end() &&
                  std::find(slice.values.begin(), slice.values.end(), midilang::ERhythmAction::Off) == slice.values.end())
                continue;

              const double eventBeat = cycleStartBeat + slice.startBar * beatsPerBar;
              if (eventBeat < startBeat - kStepEpsilon)
                continue; // belongs to the previous block

              if (eventBeat >= blockEndBeat - kStepEpsilon)
                break; // slices are sorted; the rest belong to the next block

              // Sample every value tree at this absolute position.
              const double absBar = eventBeat / beatsPerBar;
              const auto& scaleDegrees = midilang::ValueStackAt(prog.scaleDegreeSlices, prog.scaleDegreePeriodBars, absBar);
              const auto& keys = midilang::ValueStackAt(prog.keySlices, prog.keyPeriodBars, absBar);
              const auto& octaves = midilang::ValueStackAt(prog.octaveSlices, prog.octavePeriodBars, absBar);
              const auto& scales = midilang::ValueStackAt(prog.scaleSlices, prog.scalePeriodBars, absBar);
              const auto& velocities = midilang::ValueStackAt(prog.velocitySlices, prog.velocityPeriodBars, absBar);
              const auto& degreeShifts = midilang::ValueStackAt(prog.degreeShiftSlices, prog.degreeShiftPeriodBars, absBar);
              const auto& transposes = midilang::ValueStackAt(prog.transposeSlices, prog.transposePeriodBars, absBar);
              const auto& channels = midilang::ValueStackAt(prog.channelSlices, prog.channelPeriodBars, absBar);

              size_t maxVoices = slice.values.size();
              maxVoices = std::max(maxVoices, scaleDegrees.size());
              maxVoices = std::max(maxVoices, keys.size());
              maxVoices = std::max(maxVoices, octaves.size());
              maxVoices = std::max(maxVoices, scales.size());
              maxVoices = std::max(maxVoices, velocities.size());
              maxVoices = std::max(maxVoices, degreeShifts.size());
              maxVoices = std::max(maxVoices, transposes.size());
              maxVoices = std::max(maxVoices, channels.size());

              const int offset = static_cast<int>(BeatToSampleOffset(eventBeat, blockStartBeat, blockEndBeat, nFrames));

              // Silence vanished voices (slots whose stacks shrank).
              for (auto it = activeVoicesForProg.begin(); it != activeVoicesForProg.end();)
              {
                if (static_cast<size_t>(it->voice) >= maxVoices)
                {
                  IMidiMsg noteOff;
                  noteOff.MakeNoteOffMsg(it->note, offset, it->channel);
                  SendMidiMsg(noteOff);
                  it = activeVoicesForProg.erase(it);
                }
                else
                {
                  ++it;
                }
              }

              // Fire one note per voice whose rhythm entry is a hit.
              for (size_t voice = 0; voice < maxVoices; ++voice)
              {
                const midilang::ERhythmAction action = slice.values[voice % slice.values.size()];

                if (action == midilang::ERhythmAction::Hold)
                {
                  continue; // hold: keep current note sustaining
                }

                if (action == midilang::ERhythmAction::Off)
                {
                  for (auto it = activeVoicesForProg.begin(); it != activeVoicesForProg.end(); ++it)
                  {
                    if (it->voice == static_cast<int>(voice))
                    {
                      IMidiMsg noteOff;
                      noteOff.MakeNoteOffMsg(it->note, offset, it->channel);
                      SendMidiMsg(noteOff);
                      activeVoicesForProg.erase(it);
                      break;
                    }
                  }
                  continue;
                }

                // Hit (x):
                const auto& notes = midilang::ValueStackAt(prog.noteSlices, prog.notePeriodBars, absBar);
                const int midiNote = prog.hasNote ?
                  notes[voice % notes.size()] :
                  DegreeToMidiNote(scaleDegrees[voice % scaleDegrees.size()],
                                   keys[voice % keys.size()],
                                   octaves[voice % octaves.size()],
                                   scales[voice % scales.size()],
                                   degreeShifts[voice % degreeShifts.size()],
                                   transposes[voice % transposes.size()]);
                const int velocity = std::clamp(velocities[voice % velocities.size()], 0, 127);
                const int channel = channels[voice % channels.size()];

                // Per-voice legato: replace the voice's previous note.
                for (auto it = activeVoicesForProg.begin(); it != activeVoicesForProg.end(); ++it)
                {
                  if (it->voice == static_cast<int>(voice))
                  {
                    IMidiMsg noteOff;
                    noteOff.MakeNoteOffMsg(it->note, offset, it->channel);
                    SendMidiMsg(noteOff);
                    activeVoicesForProg.erase(it);
                    break;
                  }
                }

                IMidiMsg noteOn;
                noteOn.MakeNoteOnMsg(midiNote, velocity, offset, channel);
                SendMidiMsg(noteOn);

                activeVoicesForProg.emplace_back(
                  ActiveVoice{static_cast<int>(voice), midiNote, channel});
              }
            }
          }
        }
      }
    }
  }

  for (int i = 0; i < kMaxEditorBlocks; ++i)
    mTransportSteps[i].store(transportSteps[i]);
  mTransportRunning.store(transportRunning);

  for (auto c = 0; c < nOutChans; ++c)
  {
    if (c < nInChans)
    {
      std::memcpy(outputs[c], inputs[c], static_cast<size_t>(nFrames) * sizeof(sample));
    }
    else
    {
      std::memset(outputs[c], 0, static_cast<size_t>(nFrames) * sizeof(sample));
    }
  }
}

void MIDSL::ProcessMidiMsg(const IMidiMsg& msg)
{
  TRACE;
  
  int status = msg.StatusMsg();
  
  switch (status)
  {
    case IMidiMsg::kNoteOn:
    case IMidiMsg::kNoteOff:
    case IMidiMsg::kPolyAftertouch:
    case IMidiMsg::kControlChange:
    case IMidiMsg::kProgramChange:
    case IMidiMsg::kChannelAftertouch:
    case IMidiMsg::kPitchWheel:
    {
      goto handle;
    }
    default:
      return;
  }
  
handle:
  SendMidiMsg(msg);
}
#endif
