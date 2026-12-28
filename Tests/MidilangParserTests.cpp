// Unit tests for the MidilangParser.h grammar and program-assembly logic.
//
// The parser is header-only and self-contained, so the tests build as a
// plain executable with no framework:
//
//   clang++ -std=c++17 -I. -IPEGTL/include Tests/MidilangParserTests.cpp -o /tmp/midilang_parser_tests
//   /tmp/midilang_parser_tests
//
// CI runs the same commands before building the plug-ins (see
// .github/workflows/release.yml). The suite is intentionally small; it locks
// in the classification rules (field keys vs. variables vs. parts/patterns)
// and the assembly behaviors that history shows can drift.

#include "MidilangParser.h"

#include <cmath>
#include <cstdio>
#include <cctype>
#include <sstream>
#include <string>
#include <vector>

namespace
{

int g_checks = 0;
int g_failures = 0;

#define CHECK(cond)                                                          \
  do                                                                         \
  {                                                                          \
    ++g_checks;                                                              \
    if (!(cond))                                                             \
    {                                                                        \
      ++g_failures;                                                          \
      std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
    }                                                                        \
  } while (false)

#define CHECK_EQ(a, b)                                                       \
  do                                                                         \
  {                                                                          \
    ++g_checks;                                                              \
    const auto va_ = (a);                                                    \
    const auto vb_ = (b);                                                    \
    if (!(va_ == vb_))                                                       \
    {                                                                        \
      ++g_failures;                                                          \
      std::printf("  FAIL %s:%d: %s == %s (got %lld, want %lld)\n",          \
                  __FILE__, __LINE__, #a, #b,                                \
                  static_cast<long long>(va_), static_cast<long long>(vb_)); \
    }                                                                        \
  } while (false)

// Like CHECK, but bails out of the current test: use it before indexing into
// results whose size was just checked, so a failed expectation cannot turn
// into a crash.
#define REQUIRE(cond)                                                        \
  do                                                                         \
  {                                                                          \
    ++g_checks;                                                              \
    if (!(cond))                                                             \
    {                                                                        \
      ++g_failures;                                                          \
      std::printf("  FAIL %s:%d: %s (skipping the rest of the test)\n",      \
                  __FILE__, __LINE__, #cond);                                \
      return;                                                                \
    }                                                                        \
  } while (false)

#define CHECK_NEAR(a, b)                                                     \
  do                                                                         \
  {                                                                          \
    ++g_checks;                                                              \
    const double va_ = (a);                                                  \
    const double vb_ = (b);                                                  \
    if (std::fabs(va_ - vb_) > 1e-9)                                         \
    {                                                                        \
      ++g_failures;                                                          \
      std::printf("  FAIL %s:%d: %s ~= %s (got %f, want %f)\n",              \
                  __FILE__, __LINE__, #a, #b, va_, vb_);                     \
    }                                                                        \
  } while (false)

std::vector<midilang::ProgramState> Parse(const char* text, std::string* error)
{
  return midilang::ParseProgramSet(text, error);
}

// Mirrors MIDSL.cpp: the deprecated `---` separator splits the text into
// independent blocks before parsing; the parser itself never sees it.
std::vector<midilang::ProgramState> ParseBlocks(const char* text, std::string* error)
{
  std::vector<std::string> blocks;
  std::string current;
  std::istringstream stream(text);
  std::string line;
  while (std::getline(stream, line))
  {
    std::string trimmed = line;
    const auto isSpace = [](unsigned char ch) { return std::isspace(ch) != 0; };
    while (!trimmed.empty() && isSpace(static_cast<unsigned char>(trimmed.front())))
      trimmed.erase(trimmed.begin());
    while (!trimmed.empty() && isSpace(static_cast<unsigned char>(trimmed.back())))
      trimmed.pop_back();

    if (trimmed == "---")
    {
      blocks.push_back(current);
      current.clear();
    }
    else
    {
      current += line + "\n";
    }
  }
  blocks.push_back(current);

  std::vector<midilang::ProgramState> programs;
  for (size_t i = 0; i < blocks.size(); ++i)
  {
    std::string blockError;
    auto blockPrograms = Parse(blocks[i].c_str(), &blockError);
    if (blockPrograms.empty() && error->empty())
      *error = "Block " + std::to_string(i + 1) + ": " + blockError;
    programs.insert(programs.end(), blockPrograms.begin(), blockPrograms.end());
  }
  return programs;
}

// First voice value of a field's first slice, or -999 when absent.
int FirstNote(const midilang::ProgramState& p)
{
  return (p.noteSlices.empty() || p.noteSlices[0].values.empty()) ? -999 : p.noteSlices[0].values[0];
}

int FirstDegree(const midilang::ProgramState& p)
{
  return (p.scaleDegreeSlices.empty() || p.scaleDegreeSlices[0].values.empty())
           ? -999
           : p.scaleDegreeSlices[0].values[0].degree;
}

int FirstVelocity(const midilang::ProgramState& p)
{
  return (p.velocitySlices.empty() || p.velocitySlices[0].values.empty()) ? -999 : p.velocitySlices[0].values[0];
}

int FirstChannel(const midilang::ProgramState& p)
{
  return (p.channelSlices.empty() || p.channelSlices[0].values.empty()) ? -999 : p.channelSlices[0].values[0];
}

// ---------------------------------------------------------------------------
// Regression: 'note' was missing from the field-key lists in ResolveVariables
// and IsSystemKey, so a top-level `note` assignment was collected as a
// variable definition and silently dropped from the program.
// ---------------------------------------------------------------------------

void TestTopLevelNoteNumber()
{
  std::printf("top-level note 36 is honored\n");
  std::string err;
  const auto progs = Parse("rhythm [x o x x]\nnote 36\n", &err);
  REQUIRE(progs.size() == 1);
  CHECK(err.empty());
  CHECK(progs[0].valid);
  CHECK(progs[0].hasNote);
  CHECK_EQ(FirstNote(progs[0]), 36);
}

void TestTopLevelNoteName()
{
  std::printf("top-level note c2 is honored\n");
  std::string err;
  const auto progs = Parse("rhythm [x o x x]\nnote c2\n", &err);
  REQUIRE(progs.size() == 1);
  CHECK(progs[0].hasNote);
  CHECK_EQ(FirstNote(progs[0]), 36); // C2 with the C3 = 48 convention
}

void TestNoteInsidePart()
{
  std::printf("note inside a part is honored\n");
  std::string err;
  const auto progs = Parse("p:\nrhythm [x o x x]\nnote 36\n", &err);
  REQUIRE(progs.size() == 1);
  CHECK(progs[0].hasNote);
  CHECK_EQ(FirstNote(progs[0]), 36);
}

void TestNoteOverridesScaleFields()
{
  std::printf("note overrides scale_degree/key/octave\n");
  std::string err;
  const auto progs = Parse("rhythm [x o x x]\nscale_degree 5\nkey a\noctave 5\nnote 60\n", &err);
  REQUIRE(progs.size() == 1);
  CHECK(progs[0].hasNote);
  CHECK_EQ(FirstNote(progs[0]), 60);
}

void TestFieldKeysAreNotVariables()
{
  std::printf("field keys are not variable definitions\n");
  std::string err;
  // If `note 36` were a variable, `rhythm note` would resolve to 36 and the
  // error would name '36'; as a field key the error must name 'note'.
  const auto progs = Parse("note 36\nrhythm note\n", &err);
  CHECK(progs.empty());
  CHECK(err.find("'note'") != std::string::npos);
}

void TestVariablesStillWork()
{
  std::printf("non-field keys still define variables\n");
  std::string err;
  const auto progs = Parse("a [x o x x]\nrhythm a\n", &err);
  REQUIRE(progs.size() == 1);
  CHECK(progs[0].valid);
  CHECK(err.empty());
}

void TestVariablePartNameCollision()
{
  std::printf("variable/part name collision is still an error\n");
  std::string err;
  const auto progs = Parse("foo 36\nfoo:\nrhythm x\n", &err);
  CHECK(progs.empty());
  CHECK(err.find("already used") != std::string::npos);
}

void TestFieldKeyAsPartNameIsAllowed()
{
  std::printf("a part may share a field key's name\n");
  std::string err;
  const auto progs = Parse("note:\nrhythm x\nnote 36\n", &err);
  REQUIRE(progs.size() == 1);
  CHECK(progs[0].valid);
  CHECK_EQ(FirstNote(progs[0]), 36);
  CHECK(err.empty());
}

// ---------------------------------------------------------------------------
// Core assembly behaviors that the classification change must not disturb.
// ---------------------------------------------------------------------------

void TestTopLevelStack()
{
  std::printf("top-level comma stack groups parallel voices\n");
  std::string err;
  const auto progs = Parse("rhythm [x o x x]\nscale_degree 1,3,5\n", &err);
  REQUIRE(progs.size() == 1);
  CHECK(progs[0].valid);
  CHECK_EQ(progs[0].scaleDegreeSlices[0].values.size(), 3);
}

void TestMultiBarModifiers()
{
  std::printf("multi-bar modifiers stretch the pattern window\n");
  std::string err;
  // The rhythm keeps its one-bar cycle; only the melody window spans 4 bars.
  const auto progs = Parse("rhythm [x o x x]\nscale_degree [1 2 3 5]*2/4\n", &err);
  REQUIRE(progs.size() == 1);
  CHECK(progs[0].valid);
  CHECK_NEAR(progs[0].rhythmPeriodBars, 1.);
  CHECK_NEAR(progs[0].scaleDegreePeriodBars, 4.);
}

void TestSequenceArrangement()
{
  std::printf("sequence arranges parts and orders by first appearance\n");
  std::string err;
  const auto progs = Parse(
    "bd:\nrhythm x\nnote 36\n\n"
    "mel:\nrhythm [x o]\nnote 60\n\n"
    "sequence mel bd\n", &err);
  REQUIRE(progs.size() == 2);
  CHECK(err.empty());
  // mel first, then bd; the whole cycle is two bars.
  CHECK_EQ(FirstNote(progs[0]), 60);
  CHECK_EQ(FirstNote(progs[1]), 36);
  CHECK_NEAR(progs[0].rhythmPeriodBars, 2.);
  CHECK_NEAR(progs[1].rhythmPeriodBars, 2.);
}

void TestMissingRhythm()
{
  std::printf("missing rhythm is an error\n");
  std::string err;
  const auto progs = Parse("octave 4\n", &err);
  CHECK(progs.empty());
  CHECK(err.find("rhythm") != std::string::npos);
}

void TestDefaults()
{
  std::printf("defaults fill in omitted fields\n");
  std::string err;
  const auto progs = Parse("rhythm [x o x x]\n", &err);
  REQUIRE(progs.size() == 1);
  CHECK(progs[0].valid);
  CHECK_EQ(FirstDegree(progs[0]), 1);
  CHECK_EQ(FirstVelocity(progs[0]), 100);
  CHECK_EQ(FirstChannel(progs[0]), 0); // channel 1, stored 0-based
}

void TestDeprecatedBlockSeparator()
{
  std::printf("--- blocks still run in parallel\n");
  std::string err;
  const auto progs = ParseBlocks("rhythm [x o x x]\nnote 60\n---\nrhythm [x o x x]\nnote 36\n", &err);
  REQUIRE(progs.size() == 2);
  CHECK(err.empty());
  CHECK_EQ(FirstNote(progs[0]), 60);
  CHECK_EQ(FirstNote(progs[1]), 36);
}

} // namespace

int main()
{
  // Unbuffered: a crash must not swallow the progress log.
  setvbuf(stdout, nullptr, _IONBF, 0);

  TestTopLevelNoteNumber();
  TestTopLevelNoteName();
  TestNoteInsidePart();
  TestNoteOverridesScaleFields();
  TestFieldKeysAreNotVariables();
  TestVariablesStillWork();
  TestVariablePartNameCollision();
  TestFieldKeyAsPartNameIsAllowed();
  TestTopLevelStack();
  TestMultiBarModifiers();
  TestSequenceArrangement();
  TestMissingRhythm();
  TestDefaults();
  TestDeprecatedBlockSeparator();

  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}
