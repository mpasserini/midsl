* Other types of parameters

probability = [100 75 50 100]

* Pattern transformations: Rotation, reversal, transposition, repetition, and concatenation.

* add tritone subs, v/v, voicings, alterations etc


* Basic Boolean operators

Suppose we define two rhythms:

a = [x o x o x o x o]
b = [x x o o x x o o]

We could introduce four operators:

Operator	Meaning	Result
a | b	OR: trigger if either triggers	[x x x o x x x o]
a & b	AND: trigger only if both trigger	[x o o o x o o o]
a ^ b	XOR: trigger if exactly one triggers	[o x x o o x x o]
a - b	Difference: trigger in A but not B	[o o x o o o x o]

I would use !a for NOT.

For example:

rhythm = a & !b

This is equivalent to a - b.

One syntax consideration: your DSL already uses - for holds and negative numbers, so I would initially implement &, |, ^, and !, leaving subtraction as an optional convenience operator.



* 
Before you cut v1.0.0:
1. Bump PLUG_VERSION_STR/PLUG_VERSION_HEX in config.h per release — bundles always report the constant, not your tag (1.0.0 right now, which matches — just remember it for later releases).
2. The full release pipeline has only been exercised as far as the build — the tag→release-upload path hasn't run end-to-end yet. Recommend one manual workflow_dispatch run (produces artifacts without publishing), then the real tag.
3. macOS only — the release page will offer VST3/AU zips for macOS; Windows isn't built in CI. The README's Download section implicitly says macOS, but worth keeping in mind for the release notes.
One quirk worth knowing from this session: config.h is not tracked as a project file, so Xcode incremental builds ignore edits to it — touch MIDSL.cpp (or clean) after changing it, or you'll ship stale metadata. That also explains why the first Mpas build looked correct but auval couldn't find the component.
Commit and tag when ready — git tag v1.0.0 && git push origin v1.0.0 will produce the first public release.
