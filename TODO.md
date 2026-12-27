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


* Euclidean rhythms	
* Random pattern generation	
* Conditional transformations	
* Pattern algebra
* a possibility is to add this before a pattern

# a
...
#b 
...
and then ad the end call
sequence a b a b

  -> designed for v1.2.0 as `name:` parts + bare-form patterns + one `sequence` line; see "v1.2.0 design" in PLAN.md

* add note time shifting
