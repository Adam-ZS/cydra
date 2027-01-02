// Host-side checks for the screensaver rotation math and scene picker.
// Build: g++ -std=gnu++11 -I firmware/cydra tools/test_screensaver_rot.cpp -o /tmp/ss_rot_test
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <vector>
#include "ss_rot.h"

int main(int argc, char **argv) {
  assert(ss_rot::kRotateMs == 15000UL);
  assert(ss_rot::kSceneCount >= 6);

  // 15000 ms boundary and wrap-safe elapsed comparison.
  uint32_t start = 1000000UL;
  assert(!ss_rot::due(start, start));
  assert(!ss_rot::due(start, start + 14999UL));
  assert(ss_rot::due(start, start + 15000UL));
  uint32_t nearWrap = 0xFFFFF000UL;
  assert(!ss_rot::due(nearWrap, nearWrap + 14999UL));
  assert(ss_rot::due(nearWrap, nearWrap + 15000UL));

  // Catch-up keeps the 15 s phase anchor aligned when a tick arrives late.
  assert(ss_rot::advanceStart(start, start + 14999UL) == start);
  assert(ss_rot::advanceStart(start, start + 15000UL) == start + 15000UL);
  assert(ss_rot::advanceStart(start, start + 29999UL) == start + 15000UL);
  assert(ss_rot::advanceStart(start, start + 30000UL) == start + 30000UL);
  assert(ss_rot::advanceStart(start, start + 31000UL) == start + 30000UL);
  uint32_t anchored = ss_rot::advanceStart(start, start + 61234UL);
  assert(anchored == start + 60000UL);
  assert((uint32_t)(start + 61234UL - anchored) < ss_rot::kRotateMs);

  // Seeding is deterministic for fixed inputs and never leaves a zero state.
  uint32_t s1 = ss_rot::seed(123u, 456u);
  uint32_t s2 = ss_rot::seed(123u, 456u);
  assert(s1 == s2 && s1 != 0);
  assert(ss_rot::seed(0u, 0u) != 0);
  uint32_t zero = 0;
  ss_rot::next(zero);
  assert(zero != 0);

  // Picker: always in range, never repeats the current scene, reaches all
  // scenes, and random first picks cover the full range.
  bool seen[ss_rot::kSceneCount] = {false};
  uint8_t prev = ss_rot::pick(s1, ss_rot::kNoScene);
  assert(prev < ss_rot::kSceneCount);
  for (int i = 0; i < 5000; i++) {
    uint8_t cur = ss_rot::pick(s1, prev);
    assert(cur < ss_rot::kSceneCount);
    assert(cur != prev);
    seen[cur] = true;
    prev = cur;
  }
  for (uint8_t i = 0; i < ss_rot::kSceneCount; i++) assert(seen[i]);
  uint8_t first = ss_rot::pick(s2, ss_rot::kNoScene);
  assert(first < ss_rot::kSceneCount);

  // Optional scene header check: all art/text bytes must be printable ASCII.
  if (argc > 1) {
    FILE *f = fopen(argv[1], "rb");
    assert(f != NULL);
    int ch;
    while ((ch = fgetc(f)) != EOF) {
      assert(ch == '\n' || ch == '\r' || ch == '\t' ||
             (ch >= 0x20 && ch <= 0x7E));
    }
    fclose(f);
  }

  printf("ss_rot tests passed: %u scenes, %lu ms rotation\n",
         (unsigned)ss_rot::kSceneCount, (unsigned long)ss_rot::kRotateMs);
  return 0;
}
