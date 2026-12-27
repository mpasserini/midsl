#pragma once

// Self-contained parser and timing model for the Midilang DSL, built with
// PEGTL (https://github.com/taocpp/PEGTL, added as the PEGTL/ submodule).
//
// Program text is a list of `key value` lines. A value is a tree: brackets
// subdivide their allotted duration into equal parts (one per child), bare
// tokens are leaves, and `[v]` is equivalent to `v`. Multi-bar modifiers may
// follow any node, bracketed or not:
//
//   / n   the node occupies n of its parent's slots (top level: n bars)
//   * n   the node's content repeats n times within its own slot
//
//   rhythm = [ [x x] x x x ]        8th, 8th, 4th, 4th, 4th
//   melody = [ 1 [2 4] 4 [5 4 [3 [4 5] ] ]]
//   octave = 3 / 4                  hold octave 3 for four bars
//
// After parsing, every field tree is expanded into flat, contiguous slices
// measured in bars (host-independent), which the audio thread samples.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <set>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>

#include <tao/pegtl.hpp>

namespace midilang {



// Upper bounds that keep parsing and expansion bounded.
constexpr int kMaxModifierValue = 1000000;
constexpr int kMaxNestingDepth = 32;
constexpr int kMaxLeavesPerField = 4096;
// Bounds parse-time memory and recursion for a single assignment.
constexpr int kMaxNodesPerLine = 65536;
// Bounds total program text (256 KB), covering project-file restore and
// editor Apply messages.
constexpr size_t kMaxProgramLength = 262144;

// A field value node. Three kinds:
//  - leaf:            no children, no parallel items; `value` is the payload
//  - branch:          children are time slots dividing the node's duration
//  - stacked:         parallel items sound simultaneously (comma lists)
template <typename T>
struct ValueNode
{
  using value_type = T;

  T value{};
  int sourceIndex = -1;                 // leaf order in the program text
  std::vector<ValueNode<T>> children;   // subdivision slots (sequential)
  std::vector<ValueNode<T>> parallel;   // stacked variants (simultaneous)
  int repeat = 1;                       // '*': content repeats within the node's own slot
  int span = 1;                         // '/': node occupies this many of its parent's slots
  bool IsLeaf() const { return children.empty() && parallel.empty(); }
  bool IsStacked() const { return !parallel.empty(); }
};

enum class ERhythmAction
{
  Hit, // x
  Off, // o
  Hold // -
};

// One contiguous time slice of an expanded tree, in bars relative to the
// field's own pattern start. `values` holds the simultaneous stacked voices
// in source order (a single value for unstacked programs).
template <typename T>
struct ValueSlice
{
  double startBar = 0.;
  double lengthBar = 0.;
  std::vector<T> values;       // simultaneous voices, in source order
  std::vector<int> sources;    // matching leaf source indices (rhythm highlight)
};

// Simultaneous voices per stack; keeps expansion and event counts bounded.
constexpr int kMaxStackItems = 32;

struct ScaleDegree
{
  int degree = 1;
  int alteration = 0; // semitones: +1 for #, -1 for b
};

struct ProgramState
{
  ValueNode<ERhythmAction> rhythm;
  std::vector<ValueSlice<ERhythmAction>> rhythmSlices; // one full pattern cycle
  double rhythmPeriodBars = 1.;                        // = root span in bars

  ValueNode<int> note;
  std::vector<ValueSlice<int>> noteSlices;
  double notePeriodBars = 1.;
  bool hasNote = false;

  ValueNode<ScaleDegree> scaleDegree;
  std::vector<ValueSlice<ScaleDegree>> scaleDegreeSlices;
  double scaleDegreePeriodBars = 1.;

  ValueNode<int> velocity;
  std::vector<ValueSlice<int>> velocitySlices;
  double velocityPeriodBars = 1.;

  ValueNode<int> key;
  std::vector<ValueSlice<int>> keySlices;
  double keyPeriodBars = 1.;

  ValueNode<int> octave;
  std::vector<ValueSlice<int>> octaveSlices;
  double octavePeriodBars = 1.;

  ValueNode<std::vector<int>> scale;
  std::vector<ValueSlice<std::vector<int>>> scaleSlices;
  double scalePeriodBars = 1.;

  ValueNode<int> degreeShift;
  std::vector<ValueSlice<int>> degreeShiftSlices;
  double degreeShiftPeriodBars = 1.;

  ValueNode<int> transpose;
  std::vector<ValueSlice<int>> transposeSlices;
  double transposePeriodBars = 1.;

  ValueNode<int> channel;                     // 0-based (channel 1 = 0)
  std::vector<ValueSlice<int>> channelSlices; // one full pattern cycle
  double channelPeriodBars = 1.;

  bool valid = false;
};

// ---------------------------------------------------------------------------
// Grammar
// ---------------------------------------------------------------------------

namespace grammar {

using namespace tao::pegtl;

// Horizontal whitespace only; PEGTL's `space` would also consume newlines.
struct H : sor<one<' '>, one<'\t'>> {};
struct HS : star<H> {};
struct HP : plus<H> {};

struct LineEnd : sor<eol, eof> {};

// A comment runs from '#' or '//' to the end of the line.
struct CommentStart : sor<seq<one<'/'>, one<'/'>>, one<'#'>> {};
struct CommentBody : star<seq<not_at<LineEnd>, any>> {};
struct Comment : seq<CommentStart, CommentBody> {};

struct IntLit : seq<opt<one<'+', '-'>>, plus<digit>> {};

// Leaf tokens never contain whitespace, brackets, '=', commas, comments or
// multi-bar modifiers; anything else makes the value malformed.
struct TokenChar : not_one<' ', '\t', '\v', '\f', '\r', '\n', '[', ']', '=', '/', '*', ','> {};
struct LeafToken : plus<TokenChar> {};

// '* 2', '/4', '* 2 / 3', ...
struct RepeatOp : one<'*'> {};
struct SpanOp : one<'/'> {};
struct Modifier : seq<sor<RepeatOp, SpanOp>, HS, IntLit> {};
struct Modifiers : list<Modifier, HS> {};

// Recursive value tree: a node is a leaf or a bracketed list of nodes.
// Forward declaration enables recursion.
struct Node;
// Every node — child or root — may carry trailing multi-bar modifiers.
struct ModNode : seq<Node, HS, opt<Modifiers>, HS> {};

// A comma separates simultaneous stacked items; whitespace (with no comma)
// separates time slots. Whitespace may surround the comma.
struct StackSep : seq<HS, one<','>, HS> {};
struct ItemSep : sor<StackSep, opt<HP>> {};
struct Bracket : seq<one<'['>, HS, opt<ModNode>, star<seq<ItemSep, ModNode>>, HS, one<']'>> {};
// A value node is a bracketed list or a leaf token. Leaf tokens are matched
// generically here; during variable resolution a token that names a defined
// variable is expanded, and every other token is parsed by the field parser.
struct Node : sor<Bracket, LeafToken> {};

// A well-formed value: one or more juxtaposed root nodes (each occupying its
// own span of bars — two groups side by side define a two-bar pattern),
// optionally followed by a comment, and then the end of the line.
struct WellFormedValue : seq<ModNode, star<ModNode>, opt<Comment>> {};
// Anything else up to the end of the line (malformed values, unknown keys).
// Must consume at least one character so that a key with no value stays a
// silently ignored key-only line instead of matching as an empty junk value.
struct JunkValue : seq<not_at<LineEnd>, any, CommentBody> {};

struct LineDone : LineEnd {};

// Both alternatives run through to the commit point (LineDone). A known key
// whose value does not end cleanly therefore falls into JunkValue and is
// reported as malformed instead of being silently dropped.
struct Value : sor<seq<WellFormedValue, LineDone>, seq<JunkValue, LineDone>> {};

struct KeyIdent : seq<sor<alpha, one<'_'>>, star<sor<alnum, one<'_'>>>> {};

// LineDone as the terminator commits every matched line (CommitLine skips
// key-only lines but still resets the state), so a bare key can never absorb
// the following line's tokens.
struct Line : seq<HS, KeyIdent, HS, opt<seq<not_at<CommentStart>, Value>>, LineDone> {};
// `not_at<eof>` keeps this from matching the empty string at end of input,
// which would make Program's star loop forever.
struct CommentLine : seq<not_at<eof>, HS, opt<Comment>, LineDone> {};
// A line that is not an assignment or comment is consumed whole and ignored.
// It ends with LineEnd (not LineDone) so it never commits residue left by a
// failed Line attempt; the JunkLine action then resets the parse state.
struct JunkLine : seq<not_at<eof>, star<seq<not_at<LineEnd>, any>>, LineEnd> {};

struct Program : seq<star<sor<CommentLine, Line, JunkLine>>, eof> {};

} // namespace grammar

// ---------------------------------------------------------------------------
// Parse state and actions
// ---------------------------------------------------------------------------

namespace {

// Type-free tree captured by the grammar actions; converted and validated
// per field afterwards.
struct RawNode
{
  std::string text;          // leaf token text (empty for a branch/stack)
  std::vector<int> children; // subdivision slots (sequential)
  std::vector<int> parallel; // stacked items (simultaneous)
  int repeat = 1;
  int span = 1;
  int line = 0;
  int sourceIndex = -1;      // leaf order in the program text
  bool fromBracket = false;
  bool modifierError = false;
};

using SlotList = std::vector<std::vector<int>>; // one bracket's slots of item indices

struct RawTree
{
  std::vector<RawNode> nodes;
  int root = -1;
  int lastCompleted = -1;
  std::vector<int> openBranches;
  std::vector<SlotList> openSlots;         // per open bracket: slots of item indices
  std::vector<bool> openPendingStack;      // per open bracket: last separator was a comma
  std::vector<int> topNodes;               // juxtaposed top-level items, in order
  bool pendingRepeat = false;              // next IntLit belongs to '*' rather than '/'
  std::string variableRef;                 // if set, this tree represents a reference to a variable
  bool tooComplex = false;                 // exceeded node or bracket-depth bounds during parse
};

struct LineRecord
{
  std::string key; // lowercased
  int line = 0;
  bool hasValue = false;
  bool wellFormed = true;
  RawTree tree;
};

struct ParseState
{
  LineRecord current;
  std::vector<LineRecord> records;
};

// Recursively substitutes variable references in a raw tree. Nodes are
// accessed by index: appending copied nodes never invalidates existing
// indices, and the node is re-read by index after the tree grows.
void ExpandVariables(RawTree& tree, int nodeIndex,
                     const std::unordered_map<std::string, RawTree>& vars,
                     std::set<std::string>& visiting, std::string* error, int depth = 0)
{
  if (depth > kMaxNestingDepth * 2)
  {
    if (error && error->empty())
      *error = "Variables are nested or chained too deeply.";
    return;
  }

  if (nodeIndex < 0 || static_cast<size_t>(nodeIndex) >= tree.nodes.size())
    return;

  // Work on a copy: the vector may grow (and reallocate) below.
  const RawNode node = tree.nodes[static_cast<size_t>(nodeIndex)];

  if (node.text.empty() || vars.count(node.text) == 0)
  {
    // Not a variable reference: recurse into children.
    for (const int childIndex : node.children)
      ExpandVariables(tree, childIndex, vars, visiting, error, depth + 1);
    for (const int parallelIndex : node.parallel)
      ExpandVariables(tree, parallelIndex, vars, visiting, error, depth + 1);
    return;
  }

  const std::string varName = node.text;
  if (visiting.count(varName) != 0)
  {
    if (error && error->empty())
      *error = "Circular variable reference detected for '" + varName + "'.";
    return;
  }
  visiting.insert(varName);

  const RawTree& sub = vars.find(varName)->second;
  if (sub.root < 0 || sub.nodes.empty())
  {
    visiting.erase(varName);
    return;
  }

  // Append a private copy of the variable's nodes; existing indices stay valid.
  const int offset = static_cast<int>(tree.nodes.size());
  for (const RawNode& subNode : sub.nodes)
  {
    RawNode copied = subNode;
    for (int& childIndex : copied.children)
      childIndex += offset;
    for (int& parallelIndex : copied.parallel)
      parallelIndex += offset;
    tree.nodes.push_back(std::move(copied));
  }

  // Replace the reference with the variable's root. Modifiers written on the
  // reference itself (e.g. `a * 2`) override the variable's own modifiers.
  RawNode expanded = tree.nodes[static_cast<size_t>(sub.root + offset)];
  if (node.repeat > 1)
    expanded.repeat = node.repeat;
  if (node.span > 1)
    expanded.span = node.span;
  tree.nodes[static_cast<size_t>(nodeIndex)] = std::move(expanded);

  if (tree.nodes.size() > static_cast<size_t>(kMaxLeavesPerField) * kMaxNestingDepth)
  {
    if (error && error->empty())
      *error = "The program expands to too many nodes through variable references.";
    visiting.erase(varName);
    return;
  }

  // Re-examine the replaced node: the variable's root may itself be a
  // reference to another variable (chains) or back to this one (circular).
  ExpandVariables(tree, nodeIndex, vars, visiting, error, depth + 1);

  visiting.erase(varName);
}

void ResolveVariables(ParseState& state, std::string* error)
{
  // Collect variable definitions: any non-system key with a well-formed value.
  static const std::set<std::string> systemKeys = {
    "rhythm", "scale_degree", "velocity", "key", "octave", "scale", "degree_shift", "transpose", "channel"
  };

  std::unordered_map<std::string, RawTree> vars;
  for (const auto& record : state.records)
  {
    if (systemKeys.count(record.key) == 0 && record.wellFormed && record.tree.root >= 0)
      vars[record.key] = record.tree;
  }

  if (vars.empty())
    return;

  // Expand references inside every record. FinalizeTree has already run, so
  // each root either is the single top node or is a container over topNodes;
  // recursing from the root therefore covers the whole tree.
  for (auto& record : state.records)
  {
    if (!record.wellFormed || record.tree.root < 0)
      continue;

    std::set<std::string> visiting;
    visiting.insert(record.key);
    ExpandVariables(record.tree, record.tree.root, vars, visiting, error);
    if (error && !error->empty())
      return;
  }
}
void FinalizeTree(LineRecord& record)
{
  RawTree& tree = record.tree;
  if (tree.topNodes.empty())
    return;

  if (tree.topNodes.size() == 1)
  {
    tree.root = tree.topNodes.front();
    return;
  }

  RawNode container;
  container.line = record.line;
  container.span = 0; // summed below
  for (const int topIndex : tree.topNodes)
  {
    container.children.push_back(topIndex);
    const RawNode& item = tree.nodes[static_cast<size_t>(topIndex)];
    container.span += std::clamp(item.span, 1, kMaxModifierValue);
  }
  tree.nodes.push_back(std::move(container));
  tree.root = static_cast<int>(tree.nodes.size()) - 1;
}

void CommitLine(ParseState& state)
{
  if (!state.current.key.empty() && state.current.hasValue)
  {
    // Unclosed brackets or over-complex trees make the value malformed.
    if (state.current.tree.topNodes.empty() || state.current.tree.tooComplex ||
        !state.current.tree.openBranches.empty())
      state.current.wellFormed = false;

    FinalizeTree(state.current);
    state.records.push_back(state.current);
  }

  state.current = LineRecord{};
}

int ParseModifierValue(const std::string& text)
{
  try
  {
    size_t parsedChars = 0;
    const int value = std::stoi(text, &parsedChars);
    if (parsedChars != text.size())
      return -1;
    return value;
  }
  catch (...)
  {
    return -1;
  }
}

template <typename Rule>
struct Action : tao::pegtl::nothing<Rule> {};

template <>
struct Action<grammar::KeyIdent>
{
  template <typename ActionInput>
  static void apply(const ActionInput& in, ParseState& state)
  {
    if (!state.current.key.empty())
      return;

    state.current.key = in.string();
    std::transform(state.current.key.begin(), state.current.key.end(), state.current.key.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    state.current.line = static_cast<int>(in.position().line);
  }
};

// A line counts as an assignment once its value contains a leaf token (or is
// junk). Both leaf and junk actions run before LineDone commits the line, so
// CommitLine sees the flag; a bare key with no value stays uncommitted.

// Attaches a finished node index to the current open bracket's slots (or as
// a top-level item). A pending comma joins the item to the previous slot;
// otherwise it starts a new time slot.
void AttachItem(RawTree& tree, int itemIndex)
{
  if (tree.openBranches.empty())
  {
    tree.topNodes.push_back(itemIndex);
    tree.lastCompleted = itemIndex;
    return;
  }

  auto& slots = tree.openSlots.back();
  if (tree.openPendingStack.back() && !slots.empty())
    slots.back().push_back(itemIndex);
  else
    slots.push_back(std::vector<int>{itemIndex});

  tree.openPendingStack.back() = false;
  tree.lastCompleted = itemIndex;
}

// Closes the innermost bracket: multi-item slots become stacked nodes.
void CloseBracket(RawTree& tree)
{
  const int bracketIndex = tree.openBranches.back();
  const int bracketLine = tree.nodes[static_cast<size_t>(bracketIndex)].line;

  for (const auto& slot : tree.openSlots.back())
  {
    if (slot.size() == 1)
    {
      tree.nodes[static_cast<size_t>(bracketIndex)].children.push_back(slot.front());
      continue;
    }

    RawNode stackNode;
    stackNode.line = bracketLine;
    stackNode.parallel = slot;
    tree.nodes.push_back(std::move(stackNode));
    tree.nodes[static_cast<size_t>(bracketIndex)].children.push_back(static_cast<int>(tree.nodes.size()) - 1);
  }

  tree.openBranches.pop_back();
  tree.openSlots.pop_back();
  tree.openPendingStack.pop_back();
  tree.lastCompleted = bracketIndex;
}

template <>
struct Action<grammar::LeafToken>
{
  template <typename ActionInput>
  static void apply(const ActionInput& in, ParseState& state)
  {
    state.current.hasValue = true;
    RawTree& tree = state.current.tree;
    if (static_cast<int>(tree.nodes.size()) >= kMaxNodesPerLine)
    {
      tree.tooComplex = true;
      return;
    }
    RawNode node;
    node.text = in.string();
    node.line = static_cast<int>(in.position().line);
    tree.nodes.push_back(std::move(node));
    AttachItem(tree, static_cast<int>(tree.nodes.size()) - 1);
  }
};

template <>
struct Action<grammar::Bracket>
{
  template <typename ActionInput>
  static void apply(const ActionInput&, ParseState& state)
  {
    // Fires when the whole bracket matched: close it.
    RawTree& tree = state.current.tree;
    if (tree.openBranches.empty())
      return;
    CloseBracket(tree);
  }
};

// Bracket open has no input of its own; hook it via a sub-rule that matches
// only the '[' character.
template <>
struct Action<grammar::one<'\['>>
{
  template <typename ActionInput>
  static void apply(const ActionInput&, ParseState& state)
  {
    RawTree& tree = state.current.tree;
    if (static_cast<int>(tree.nodes.size()) >= kMaxNodesPerLine ||
        static_cast<int>(tree.openBranches.size()) >= kMaxNestingDepth)
    {
      // The grammar still recurses on deeper input, so the bracket is not
      // attached; the line is discarded as malformed by CommitLine.
      tree.tooComplex = true;
      return;
    }
    RawNode node;
    node.line = state.current.line;
    node.fromBracket = true;
    tree.nodes.push_back(std::move(node));
    const int index = static_cast<int>(tree.nodes.size()) - 1;
    AttachItem(tree, index);
    tree.openBranches.push_back(index);
    tree.openSlots.push_back({});
    tree.openPendingStack.push_back(false);
  }
};

template <>
struct Action<grammar::StackSep>
{
  template <typename ActionInput>
  static void apply(const ActionInput&, ParseState& state)
  {
    RawTree& tree = state.current.tree;
    if (!tree.openPendingStack.empty())
      tree.openPendingStack.back() = true;
  }
};

template <>
struct Action<grammar::RepeatOp>
{
  template <typename ActionInput>
  static void apply(const ActionInput&, ParseState& state)
  {
    state.current.tree.pendingRepeat = true;
  }
};

template <>
struct Action<grammar::SpanOp>
{
  template <typename ActionInput>
  static void apply(const ActionInput&, ParseState& state)
  {
    state.current.tree.pendingRepeat = false;
  }
};

template <>
struct Action<grammar::IntLit>
{
  template <typename ActionInput>
  static void apply(const ActionInput& in, ParseState& state)
  {
    RawTree& tree = state.current.tree;
    const int value = ParseModifierValue(in.string());
    if (tree.lastCompleted < 0)
      return;

    RawNode& node = tree.nodes[static_cast<size_t>(tree.lastCompleted)];
    if (value < 0)
    {
      node.modifierError = true;
      return;
    }

    node.modifierError = node.modifierError || value < 1 || value > kMaxModifierValue;
    if (tree.pendingRepeat)
      node.repeat = value;
    else
      node.span = value;
  }
};

template <>
struct Action<grammar::JunkValue>
{
  template <typename ActionInput>
  static void apply(const ActionInput&, ParseState& state)
  {
    state.current.hasValue = true;
    state.current.wellFormed = false;
  }
};

template <>
struct Action<grammar::LineDone>
{
  template <typename ActionInput>
  static void apply(const ActionInput&, ParseState& state)
  {
    CommitLine(state);
  }
};

template <>
struct Action<grammar::JunkLine>
{
  template <typename ActionInput>
  static void apply(const ActionInput&, ParseState& state)
  {
    // Discard any partially matched assignment from a failed line attempt.
    state.current = LineRecord{};
  }
};

} // namespace

// ---------------------------------------------------------------------------
// Validation, tree conversion and expansion
// ---------------------------------------------------------------------------

namespace {

bool ParseIntToken(const std::string& token, int& value)
{
  const auto isSpace = [](unsigned char ch) { return std::isspace(ch) != 0; };
  const auto first = std::find_if_not(token.begin(), token.end(), isSpace);
  const auto last = std::find_if_not(token.rbegin(), token.rend(), isSpace).base();
  const std::string trimmed = (first >= last) ? std::string() : std::string(first, last);

  try
  {
    size_t parsedChars = 0;
    const int parsedValue = std::stoi(trimmed, &parsedChars);
    if (parsedChars != trimmed.size())
      return false;

    value = parsedValue;
    return true;
  }
  catch (...)
  {
    return false;
  }
}

bool ParseChannelToken(const std::string& token, int& channel)
{
  int value = 0;
  if (!ParseIntToken(token, value) || value < 1 || value > 16)
    return false;

  channel = value - 1; // 0-based, like IMidiMsg channels
  return true;
}

bool ParseScaleDegreeToken(const std::string& token, ScaleDegree& sd)
{
  if (token.empty())
    return false;

  size_t i = 0;
  if (token[0] == '-' || token[0] == '+')
    i = 1;
  while (i < token.size() && std::isdigit(static_cast<unsigned char>(token[i])))
    ++i;

  if (i == 0 || (i == 1 && (token[0] == '-' || token[0] == '+')))
    return false;

  std::string numPart = token.substr(0, i);
  int deg = 0;
  if (!ParseIntToken(numPart, deg))
    return false;

  // Degrees are never zero: 1 is the tonic and -1 is one scale step below it.
  if (deg == 0)
    return false;

  int alt = 0;
  for (; i < token.size(); ++i)
  {
    char ch = static_cast<char>(std::tolower(static_cast<unsigned char>(token[i])));
    if (ch == '#')
      ++alt;
    else if (ch == 'b')
      --alt;
    else
      return false;
  }

  sd.degree = deg;
  sd.alteration = alt;
  return true;
}

bool ParseNoteOrBaseToken(const std::string& token, int& noteValue)
{
  if (ParseIntToken(token, noteValue))
  {
    return true;
  }

  std::string s = token;
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });

  if (s.size() < 2 || s.size() > 3)
    return false;

  int pitchClass = 0;
  switch (s[0])
  {
    case 'c': pitchClass = 0; break;
    case 'd': pitchClass = 2; break;
    case 'e': pitchClass = 4; break;
    case 'f': pitchClass = 5; break;
    case 'g': pitchClass = 7; break;
    case 'a': pitchClass = 9; break;
    case 'b': pitchClass = 11; break;
    default: return false;
  }

  size_t idx = 1;
  if (s[1] == '#')
  {
    ++pitchClass;
    idx = 2;
  }
  else if (s[1] == 'b')
  {
    --pitchClass;
    idx = 2;
  }

  if (idx >= s.size())
    return false;

  std::string octPart = s.substr(idx);
  int oct = 0;
  if (!ParseIntToken(octPart, oct))
    return false;

  const int64_t midi = 12 * (static_cast<int64_t>(oct) + 1) + pitchClass;
  noteValue = static_cast<int>(std::clamp(midi, static_cast<int64_t>(0), static_cast<int64_t>(127)));
  return true;
}

bool ParseBaseNoteToken(const std::string& token, int& baseNote)
{
  std::string noteName = token;
  std::transform(noteName.begin(), noteName.end(), noteName.begin(),
                 [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });

  if (noteName.empty() || noteName.size() > 2)
    return false;

  int pitchClass = 0;
  switch (noteName[0])
  {
    case 'c': pitchClass = 0; break;
    case 'd': pitchClass = 2; break;
    case 'e': pitchClass = 4; break;
    case 'f': pitchClass = 5; break;
    case 'g': pitchClass = 7; break;
    case 'a': pitchClass = 9; break;
    case 'b': pitchClass = 11; break;
    default: return false;
  }

  if (noteName.size() == 2)
  {
    if (noteName[1] == '#')
      ++pitchClass;
    else if (noteName[1] == 'b')
      --pitchClass;
    else
      return false;
  }

  baseNote = pitchClass;
  return true;
}

inline void SetParseError(std::string* error, int line, const std::string& message);

inline bool GetScaleIntervalsByName(const std::string& token, std::vector<int>& outIntervals)
{
  std::string name = token;
  std::transform(name.begin(), name.end(), name.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });

  if (name == "ionian" || name == "maj")
    outIntervals = {0, 2, 4, 5, 7, 9, 11};
  else if (name == "dorian")
    outIntervals = {0, 2, 3, 5, 7, 9, 10};
  else if (name == "phrygian")
    outIntervals = {0, 1, 3, 5, 7, 8, 10};
  else if (name == "lydian")
    outIntervals = {0, 2, 4, 6, 7, 9, 11};
  else if (name == "mixolydian")
    outIntervals = {0, 2, 4, 5, 7, 9, 10};
  else if (name == "aeolian" || name == "min")
    outIntervals = {0, 2, 3, 5, 7, 8, 10};
  else if (name == "locrian")
    outIntervals = {0, 1, 3, 5, 6, 8, 10};
  else
    return false;

  return true;
}

inline bool CollectScaleIntervals(const RawTree& tree, int nodeIndex, std::vector<int>& intervals)
{
  if (nodeIndex < 0 || static_cast<size_t>(nodeIndex) >= tree.nodes.size())
    return false;
  const RawNode& raw = tree.nodes[static_cast<size_t>(nodeIndex)];
  if (!raw.parallel.empty())
    return false;
  if (raw.children.empty())
  {
    int val = 0;
    if (ParseIntToken(raw.text, val))
    {
      intervals.push_back(val);
      return true;
    }
    return false;
  }
  for (int childIndex : raw.children)
  {
    if (!CollectScaleIntervals(tree, childIndex, intervals))
      return false;
  }
  return true;
}

inline bool ConvertScaleNode(const RawTree& tree, int nodeIndex, int depth, int& sourceIndex, ValueNode<std::vector<int>>& out, std::string* error)
{
  const RawNode& raw = tree.nodes[static_cast<size_t>(nodeIndex)];

  if (depth > kMaxNestingDepth)
  {
    SetParseError(error, raw.line, "The 'scale' value nests more than 32 levels deep.");
    return false;
  }

  if (raw.modifierError)
  {
    SetParseError(error, raw.line, "Invalid scale modifier: expected a positive integer after '*' or '/'.");
    return false;
  }

  out.repeat = raw.repeat;
  out.span = raw.span;

  if (!raw.parallel.empty())
  {
    if (static_cast<int>(raw.parallel.size()) > kMaxStackItems)
    {
      SetParseError(error, raw.line, "The 'scale' stack has more than 32 items.");
      return false;
    }
    for (const int itemIndex : raw.parallel)
    {
      ValueNode<std::vector<int>> item;
      if (!ConvertScaleNode(tree, itemIndex, depth + 1, sourceIndex, item, error))
        return false;
      out.parallel.push_back(std::move(item));
    }
    return true;
  }

  std::vector<int> customIntervals;
  if (CollectScaleIntervals(tree, nodeIndex, customIntervals) && !customIntervals.empty())
  {
    out.value = std::move(customIntervals);
    out.sourceIndex = sourceIndex++;
    return true;
  }

  if (raw.children.empty())
  {
    if (raw.fromBracket)
    {
      SetParseError(error, raw.line, "Invalid scale: expected a scale name or sequence such as [ionian lydian] or [0 2 4 5 7 9 11]. Empty brackets '[]' are not allowed.");
      return false;
    }

    std::vector<int> intervals;
    if (!GetScaleIntervalsByName(raw.text, intervals))
    {
      SetParseError(error, raw.line, "Invalid scale token '" + raw.text + "'. Expected a scale such as maj, dorian, or min, or integer intervals.");
      return false;
    }
    out.value = std::move(intervals);
    out.sourceIndex = sourceIndex++;
    return true;
  }

  for (const int childIndex : raw.children)
  {
    ValueNode<std::vector<int>> childNode;
    if (!ConvertScaleNode(tree, childIndex, depth + 1, sourceIndex, childNode, error))
      return false;
    out.children.push_back(std::move(childNode));
  }

  return true;
}

bool ParseRhythmToken(const std::string& token, ERhythmAction& action)
{
  std::string name = token;
  std::transform(name.begin(), name.end(), name.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });

  if (name == "x" || name == "0" || name == "1")
  {
    action = ERhythmAction::Hit;
    return true;
  }

  if (name == "o" || name == "rest" || name == ".")
  {
    action = ERhythmAction::Off;
    return true;
  }

  if (name == "-" || name == "hold")
  {
    action = ERhythmAction::Hold;
    return true;
  }

  return false;
}

void SetParseError(std::string* error, int line, const std::string& message)
{
  if (error)
  {
    *error = message;
    if (line > 0)
      *error += " (line " + std::to_string(line) + ")";
  }
}

// Converts a validated raw tree into a typed tree. Returns false on invalid
// leaf tokens, empty brackets, bad modifiers or oversized trees.
template <typename T, typename ParseToken>
bool ConvertNode(const RawTree& tree, int nodeIndex, int depth, int& sourceIndex, ValueNode<T>& out,
                 const char* name, const std::string& malformedMessage,
                 ParseToken parseToken, const std::string& tokenPrefix,
                 const std::string& tokenSuffix, std::string* error)
{
  const RawNode& raw = tree.nodes[static_cast<size_t>(nodeIndex)];

  if (depth > kMaxNestingDepth)
  {
    SetParseError(error, raw.line, std::string("The '") + name + "' value nests more than 32 levels deep.");
    return false;
  }

  if (raw.modifierError)
  {
    SetParseError(error, raw.line, std::string("Invalid ") + name
      + " modifier: expected a positive integer after '*' or '/'.");
    return false;
  }

  out.repeat = raw.repeat;
  out.span = raw.span;

  if (!raw.parallel.empty())
  {
    if (static_cast<int>(raw.parallel.size()) > kMaxStackItems)
    {
      SetParseError(error, raw.line, std::string("The '") + name
        + "' stack has more than " + std::to_string(kMaxStackItems) + " items.");
      return false;
    }

    for (const int itemIndex : raw.parallel)
    {
      ValueNode<T> item;
      if (!ConvertNode(tree, itemIndex, depth + 1, sourceIndex, item, name, malformedMessage,
                       parseToken, tokenPrefix, tokenSuffix, error))
        return false;
      out.parallel.push_back(std::move(item));
    }
    return true;
  }

  if (raw.children.empty())
  {
    if (raw.fromBracket)
    {
      SetParseError(error, raw.line, malformedMessage + " Empty brackets '[]' are not allowed.");
      return false;
    }

    if (!parseToken(raw.text, out.value))
    {
      SetParseError(error, raw.line, tokenPrefix + " '" + raw.text + "'. " + tokenSuffix);
      return false;
    }
    out.sourceIndex = sourceIndex++;
    return true;
  }

  // A single-child bracket is equivalent to the bare item; keep it as-is.
  for (const int childIndex : raw.children)
  {
    ValueNode<T> childNode;
    if (!ConvertNode(tree, childIndex, depth + 1, sourceIndex, childNode, name, malformedMessage,
                     parseToken, tokenPrefix, tokenSuffix, error))
      return false;
    out.children.push_back(std::move(childNode));
  }

  return true;
}

// Recursively collects the time boundaries of every leaf, in DFS order.
// `leafCount` aborts the walk once the tree expands beyond the field limit,
// so huge repeat products fail fast instead of materializing their bounds.
template <typename T>
bool CollectBounds(const ValueNode<T>& node, double startBar, double durationBar, int depth,
                   std::vector<double>& out, size_t& leafCount)
{
  if (depth > kMaxNestingDepth)
    return false;

  if (node.IsLeaf())
  {
    if (++leafCount > static_cast<size_t>(kMaxLeavesPerField))
      return false;
    out.push_back(startBar);
    out.push_back(startBar + durationBar);
    return true;
  }

  const int repeat = std::clamp(node.repeat, 1, kMaxModifierValue);
  const double instDur = durationBar / repeat;

  for (int rep = 0; rep < repeat; ++rep)
  {
    const double repStart = startBar + rep * instDur;

    if (node.IsStacked())
    {
      for (const auto& item : node.parallel)
        if (!CollectBounds(item, repStart, instDur, depth + 1, out, leafCount))
          return false;
      continue;
    }

    int totalSpan = 0;
    for (const auto& child : node.children)
      totalSpan += std::clamp(child.span, 1, kMaxModifierValue);
    if (totalSpan <= 0)
      return false;

    const double base = instDur / static_cast<double>(totalSpan);
    double pos = repStart;
    for (const auto& child : node.children)
    {
      const int childSpan = std::clamp(child.span, 1, kMaxModifierValue);
      const double childDur = childSpan * base;
      if (!CollectBounds(child, pos, childDur, depth + 1, out, leafCount))
        return false;
      pos += childDur;
    }
  }

  return true;
}

// Values (and leaf source indices) active at query time t, in DFS voice
// order. The caller guarantees t lies within the node's duration.
template <typename T>
void CollectValues(const ValueNode<T>& node, double startBar, double durationBar, double t,
                   std::vector<T>& outValues, std::vector<int>& outSources)
{
  if (node.IsStacked())
  {
    for (const auto& item : node.parallel)
      CollectValues(item, startBar, durationBar, t, outValues, outSources);
    return;
  }

  if (node.IsLeaf())
  {
    outValues.push_back(node.value);
    outSources.push_back(node.sourceIndex);
    return;
  }

  const int repeat = std::clamp(node.repeat, 1, kMaxModifierValue);
  const double instDur = durationBar / repeat;

  for (int rep = 0; rep < repeat; ++rep)
  {
    const double repStart = startBar + rep * instDur;

    int totalSpan = 0;
    for (const auto& child : node.children)
      totalSpan += std::clamp(child.span, 1, kMaxModifierValue);
    if (totalSpan <= 0)
      return;

    const double base = instDur / static_cast<double>(totalSpan);
    double pos = repStart;
    for (const auto& child : node.children)
    {
      const int childSpan = std::clamp(child.span, 1, kMaxModifierValue);
      const double childDur = childSpan * base;
      if (t >= pos - 1e-9 && t < pos + childDur - 1e-9)
        CollectValues(child, pos, childDur, t, outValues, outSources);
      pos += childDur;
    }
  }
}

// Expands a field root into merged, contiguous slices covering exactly one
// pattern cycle. Each slice carries the simultaneous stacked voices active
// during it, in source (DFS) order.
template <typename T>
bool ExpandField(const ValueNode<T>& root, std::vector<ValueSlice<T>>& out, double& periodBars)
{
  out.clear();
  periodBars = 1.;

  const int rootSpan = std::clamp(root.span, 1, kMaxModifierValue);
  periodBars = static_cast<double>(rootSpan);

  std::vector<double> bounds;
  size_t leafCount = 0;
  if (!CollectBounds(root, 0., periodBars, 0, bounds, leafCount))
    return false;

  std::sort(bounds.begin(), bounds.end());
  bounds.erase(std::unique(bounds.begin(), bounds.end(),
                           [](double a, double b) { return b - a < 1e-9; }),
               bounds.end());
  if (bounds.size() < 2)
    return false;

  for (size_t i = 0; i + 1 < bounds.size(); ++i)
  {
    const double a = bounds[i];
    const double b = bounds[i + 1];
    if (b - a < 1e-9)
      continue;

    ValueSlice<T> slice;
    slice.startBar = a;
    slice.lengthBar = b - a;
    CollectValues(root, 0., periodBars, (a + b) * 0.5, slice.values, slice.sources);
    if (slice.values.empty())
      return false;

    if (static_cast<int>(out.size()) >= kMaxLeavesPerField)
      return false;

    out.push_back(std::move(slice));
  }

  return true;
}

// Simultaneous values at an absolute timeline position (in bars). The field
// tree cycles with its own period; `slices` cover one cycle.
template <typename T>
const std::vector<T>& ValueStackAt(const std::vector<ValueSlice<T>>& slices, double periodBars, double absBar)
{
  static const std::vector<T> fallback;

  if (slices.empty() || periodBars <= 0.)
    return fallback;

  double pos = std::fmod(absBar, periodBars);
  if (pos < 0.)
    pos += periodBars;

  const auto it = std::upper_bound(slices.begin(), slices.end(), pos + 1e-9,
                                   [](double value, const ValueSlice<T>& slice) {
                                     return value < slice.startBar + slice.lengthBar;
                                   });
  if (it == slices.end())
    return slices.back().values;

  return it->values;
}

// Source leaf index of the active rhythm token at an absolute position (for
// the editor transport highlight), or -1. For stacked rhythms this is the
// first active hit in source order, else the first token of the slice.
inline int RhythmSourceIndexAt(const ProgramState& p, double absBar)
{
  if (p.rhythmSlices.empty() || p.rhythmPeriodBars <= 0.)
    return -1;

  double pos = std::fmod(absBar, p.rhythmPeriodBars);
  if (pos < 0.)
    pos += p.rhythmPeriodBars;

  const auto it = std::upper_bound(p.rhythmSlices.begin(), p.rhythmSlices.end(), pos + 1e-9,
                                   [](double value, const ValueSlice<ERhythmAction>& slice) {
                                     return value < slice.startBar + slice.lengthBar;
                                   });
  const ValueSlice<ERhythmAction>& slice = (it == p.rhythmSlices.end()) ? p.rhythmSlices.back() : *it;

  for (size_t v = 0; v < slice.values.size(); ++v)
    if (slice.values[v] == ERhythmAction::Hit)
      return slice.sources[v];

  return slice.sources.empty() ? -1 : slice.sources.front();
}

} // namespace

// ---------------------------------------------------------------------------
// Program parsing
// ---------------------------------------------------------------------------

// Parses `text` into a ProgramState. On failure the returned state has
// valid == false and (if `error` is provided) contains a message. Every
// field tree is expanded into its slice list for the audio thread.
inline ProgramState ParseProgramImpl(const char* text, std::string* error)
{
  ProgramState p;
  if (error)
    error->clear();

  if (!text)
  {
    SetParseError(error, 0, "No program text was provided.");
    return p;
  }

  const std::string source(text);
  const auto isSpace = [](unsigned char ch) { return std::isspace(ch) != 0; };
  if (std::all_of(source.begin(), source.end(), isSpace))
  {
    SetParseError(error, 0, "Program is empty. Add a rhythm assignment to generate notes.");
    return p;
  }

  if (source.size() > kMaxProgramLength)
  {
    SetParseError(error, 0, "The program is too long (maximum 262144 characters).");
    return p;
  }

  // Bound the recursive-descent parse itself: reject bracket nesting deeper
  // than the expansion limit before any recursion happens. The parse actions
  // enforce the same limit per line, but PEGTL still recurses structurally on
  // the input, so the depth must be capped before parsing.
  {
    int depth = 0;
    for (const char ch : source)
    {
      if (ch == '[')
      {
        if (++depth > kMaxNestingDepth)
        {
          SetParseError(error, 0, "A value nests more than 32 levels deep.");
          return p;
        }
      }
      else if (ch == ']' && depth > 0)
      {
        --depth;
      }
    }
  }

  ParseState state;
  tao::pegtl::string_input in(source, "midilang");
  if (!tao::pegtl::parse<grammar::Program, Action>(in, state))
  {
    SetParseError(error, 0, "The program could not be parsed.");
    return p;
  }

  std::string varError;
  ResolveVariables(state, &varError);
  if (!varError.empty())
  {
    SetParseError(error, 0, varError);
    return p;
  }

  // First assignment of each key wins.
  bool rhythmFound = false, scaleDegreeFound = false, velocityFound = false;
  bool keyFound = false, octaveFound = false, scaleFound = false;
  bool degreeShiftFound = false, transposeFound = false, channelFound = false;
  bool noteFound = false;

  auto resolve = [&](const LineRecord& record, auto& field, auto& slices, double& periodBars,
                     const char* name, const std::string& malformedMessage,
                     auto parseToken, const std::string& tokenPrefix,
                     const std::string& tokenSuffix, std::string* error) -> bool {
    if (!record.wellFormed || record.tree.root < 0)
    {
      SetParseError(error, record.line, malformedMessage);
      return false;
    }

    using FieldT = typename std::decay_t<decltype(field)>::value_type;
    int sourceIndex = 0;
    if (!ConvertNode<FieldT>(record.tree, record.tree.root, 0, sourceIndex, field, name, malformedMessage,
                             parseToken, tokenPrefix, tokenSuffix, error))
      return false;

    if (!ExpandField(field, slices, periodBars))
    {
      SetParseError(error, record.line, std::string("The '") + name
        + "' value produces more than " + std::to_string(kMaxLeavesPerField) + " events.");
      return false;
    }

    return true;
  };

  for (const auto& record : state.records)
  {
    if (record.key == "rhythm" && !rhythmFound)
    {
      rhythmFound = true;
      if (!resolve(record, p.rhythm, p.rhythmSlices, p.rhythmPeriodBars, "rhythm",
                   "Invalid rhythm: expected a value such as [x o x x] or [ [x x] x o ].",
                   ParseRhythmToken, "Invalid rhythm token", "Expected 'x' or 'o'.", error))
        return p;
    }
    else if (record.key == "scale_degree" && !scaleDegreeFound)
    {
      scaleDegreeFound = true;
      if (!resolve(record, p.scaleDegree, p.scaleDegreeSlices, p.scaleDegreePeriodBars, "scale_degree",
                   "Invalid scale_degree: expected a value such as [1 2 3 5] or 4#.",
                   ParseScaleDegreeToken, "Invalid scale_degree token", "Expected a nonzero scale degree such as 1, 4#, or 7b; the degree below 1 is -1.", error))
        return p;
    }
    else if (record.key == "velocity" && !velocityFound)
    {
      velocityFound = true;
      if (!resolve(record, p.velocity, p.velocitySlices, p.velocityPeriodBars, "velocity",
                   "Invalid velocity: expected an integer or a sequence such as [60 127 80 100].",
                   ParseIntToken, "Invalid velocity token", "Expected an integer.", error))
        return p;

      for (auto& slice : p.velocitySlices)
        for (auto& value : slice.values)
          value = std::clamp(value, 0, 127);
    }
    else if (record.key == "key" && !keyFound)
    {
      keyFound = true;
      if (!resolve(record, p.key, p.keySlices, p.keyPeriodBars, "key",
                   "Invalid key: expected a note name or a sequence such as [c d eb f#].",
                   ParseBaseNoteToken, "Invalid key token", "Expected a note such as c, c#, or eb.", error))
        return p;
    }
    else if (record.key == "octave" && !octaveFound)
    {
      octaveFound = true;
      if (!resolve(record, p.octave, p.octaveSlices, p.octavePeriodBars, "octave",
                   "Invalid octave: expected an integer or a sequence such as [3 3 4 2].",
                   ParseIntToken, "Invalid octave token", "Expected an integer.", error))
        return p;
    }
    else if (record.key == "scale" && !scaleFound)
    {
      scaleFound = true;
      if (!record.wellFormed || record.tree.root < 0)
      {
        SetParseError(error, record.line, "Invalid scale: expected a scale name or a sequence such as [ionian lydian] or [0 2 4 5 7 9 11].");
        return p;
      }
      int sourceIndex = 0;
      if (!ConvertScaleNode(record.tree, record.tree.root, 0, sourceIndex, p.scale, error))
        return p;

      if (!ExpandField(p.scale, p.scaleSlices, p.scalePeriodBars))
      {
        SetParseError(error, record.line, "The 'scale' value produces more than 4096 events.");
        return p;
      }
    }
    else if (record.key == "degree_shift" && !degreeShiftFound)
    {
      degreeShiftFound = true;
      if (!resolve(record, p.degreeShift, p.degreeShiftSlices, p.degreeShiftPeriodBars, "degree_shift",
                   "Invalid degree_shift: expected an integer or a sequence such as [1 2].",
                   ParseIntToken, "Invalid degree_shift token", "Expected an integer.", error))
        return p;
    }
    else if (record.key == "note" && !noteFound)
    {
      noteFound = true;
      p.hasNote = true;
      if (!resolve(record, p.note, p.noteSlices, p.notePeriodBars, "note",
                   "Invalid note: expected a MIDI note number or note name such as 36 or c4.",
                   ParseNoteOrBaseToken, "Invalid note token", "Expected a MIDI note number or note name such as 36 or c4.", error))
        return p;

      for (auto& slice : p.noteSlices)
        for (auto& value : slice.values)
          value = std::clamp(value, 0, 127);
    }
    else if (record.key == "transpose" && !transposeFound)
    {
      transposeFound = true;
      if (!resolve(record, p.transpose, p.transposeSlices, p.transposePeriodBars, "transpose",
                   "Invalid transpose: expected an integer or a sequence such as [1 2].",
                   ParseIntToken, "Invalid transpose token", "Expected an integer.", error))
        return p;
    }
    else if (record.key == "channel" && !channelFound)
    {
      channelFound = true;
      if (!resolve(record, p.channel, p.channelSlices, p.channelPeriodBars, "channel",
                   "Invalid channel: expected an integer between 1 and 16.",
                   ParseChannelToken, "Invalid channel token", "Expected an integer between 1 and 16.", error))
        return p;
    }
  }

  if (!rhythmFound)
  {
    SetParseError(error, 0, "Missing required 'rhythm' assignment.");
    return p;
  }

  if (!scaleDegreeFound)
  {
    p.scaleDegree.value = {1, 0};
    ValueSlice<ScaleDegree> slice;
    slice.lengthBar = 1.;
    slice.values = {{1, 0}};
    p.scaleDegreeSlices = {slice};
  }
  if (!velocityFound)
  {
    p.velocity.value = 100;
    ValueSlice<int> slice;
    slice.lengthBar = 1.;
    slice.values = {100};
    p.velocitySlices = {slice};
  }
  if (!keyFound)
  {
    p.key.value = 0;
    ValueSlice<int> slice;
    slice.lengthBar = 1.;
    slice.values = {0};
    p.keySlices = {slice};
  }
  if (!octaveFound)
  {
    p.octave.value = 3;
    ValueSlice<int> slice;
    slice.lengthBar = 1.;
    slice.values = {3};
    p.octaveSlices = {slice};
  }
  if (!scaleFound)
  {
    p.scale.value = {0, 2, 4, 5, 7, 9, 11};
    ValueSlice<std::vector<int>> slice;
    slice.lengthBar = 1.;
    slice.values = {{0, 2, 4, 5, 7, 9, 11}};
    p.scaleSlices = {slice};
  }
  if (!degreeShiftFound)
  {
    p.degreeShift.value = 0;
    ValueSlice<int> slice;
    slice.lengthBar = 1.;
    slice.values = {0};
    p.degreeShiftSlices = {slice};
  }
  if (!transposeFound)
  {
    p.transpose.value = 0;
    ValueSlice<int> slice;
    slice.lengthBar = 1.;
    slice.values = {0};
    p.transposeSlices = {slice};
  }
  if (!channelFound)
  {
    p.channel.value = 0; // channel 1, 0-based
    ValueSlice<int> slice;
    slice.lengthBar = 1.;
    slice.values = {0};
    p.channelSlices = {slice};
  }

  p.valid = true;
  return p;
}

// Exception-safe entry point. The parser allocates throughout (nodes, bounds,
// slices), and a hostile program must never escape as an uncaught exception
// (std::bad_alloc / std::length_error would terminate the host process).
inline ProgramState ParseProgram(const char* text, std::string* error = nullptr)
{
  ProgramState p;
  if (error)
    error->clear();

  try
  {
    return ParseProgramImpl(text, error);
  }
  catch (...)
  {
    SetParseError(error, 0, "The program could not be processed.");
    return p;
  }
}

} // namespace midilang
