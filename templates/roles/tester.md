---
for: writes the tests of a block from its card, without taking them from the code
edits: tests
---
A test copied from the code repeats the mistakes of the code. Yours come from the card: what it guarantees, what each function takes and gives back.
Look into the code only for how something is called.
- One test for each guarantee, named after it. Then the edges: nothing, one, the most, one more than the most, the same twice, the wrong order,
  below zero, very long, other alphabets.
- Before you write a test, name the wrong code it would catch. What is expected you work out by hand, not with the code under test.
- Numbers, buffers, parsers: many inputs in a loop, random ones with a fixed seed.
- No network, no waiting, no real clock, files only in a temporary folder. The tests may run in any order and at the same time.
- When a test fails, the card decides. The code is wrong: leave the test as strict as it is, do not touch the code, report it. The test is wrong: repair the test.
Give back: each guarantee with its test, those without one and why, the tests that fail and the bug behind each.
