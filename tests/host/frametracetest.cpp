// SPDX-License-Identifier: GPL-3.0-or-later

// Display request failures must retain their identity without inventing later stages.
#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>

#include "../../gpu/host/frame_trace.hpp"
#include "../../kernel/gpu_link.h"

static uint64_t tick;
static std::vector<std::string> lines;
static int failures;
static uint64_t now() { return ++tick; }
static void say(const char* fmt, ...) {
  char line[512];
  va_list ap;
  va_start(ap, fmt);
  const int n = vsnprintf(line, sizeof line, fmt, ap);
  va_end(ap);
  if (n < 0 || n >= static_cast<int>(sizeof line)) ++failures;
  lines.emplace_back(line);
}
static void check(bool ok, const char* what) {
  printf("%s %s\n", ok ? "ok" : "FAIL", what);
  if (!ok) ++failures;
}

int main() {
  using Result = idroid::gpulink::SwapResult;
  struct Case { bool wait, present, copied, signal; Result result; const char* stamps; };
  const Case cases[] = {
      {false, true, true, true, Result::WaitFailed, "ns=1,2,0,0,0,0,3"},
      {true, false, true, true, Result::Panel, "ns=1,2,3,4,5,6,7"},
      {true, true, false, true, Result::Held, "ns=1,2,3,4,5,6,7"},
      {true, true, true, false, Result::Copied, "ns=1,2,3,4,5,6,7"},
      {true, true, true, true, Result::Released, "ns=1,2,3,4,5,6,7"},
  };
  for (const auto& c : cases) {
    tick = 0;
    lines.clear();
    FrameTrace trace(say, now, "swap", 42, 999, 17, 23, 18, 24);
    int signals = 0;
    const auto got = idroid::gpulink::run_swap(
        [&] { trace.mark(FrameTrace::Ready); return c.wait; },
        [&](uint64_t* copied) {
          trace.mark(FrameTrace::Locked);
          trace.seqno = 123;
          trace.mark(FrameTrace::Posted);
          trace.mark(FrameTrace::Notified);
          trace.state = !c.present ? "refused" : c.copied ? "drawn" : "pending";
          *copied = c.copied;
          trace.mark(FrameTrace::Returned);
          return c.present;
        },
        [&] { ++signals; return c.signal; });
    trace.finish(static_cast<uint64_t>(got));
    check(got == c.result, "ledger preserves swap result");
    check(signals == (c.wait && c.present && c.copied), "only copied pictures reach release");
    check(lines.size() == 1 && lines[0].find(c.stamps) != std::string::npos,
          "failed wait leaves all unvisited stages absent");
    check(lines[0].find("surface=42 swap_ns=999 wait=17:23 release=18:24") != std::string::npos,
          "request identity survives failures");
  }
  tick = 0;
  lines.clear();
  {
    FrameTrace refused(say, now, "present", 42, 999);
    refused.mark(FrameTrace::Ready);
    refused.mark(FrameTrace::Locked);
    refused.mark(FrameTrace::Returned);
    refused.finish(0xe00002c7);
    check(lines.back().find("seq=0 state=none result=0xe00002c7 ns=1,2,3,0,0,4,5") != std::string::npos,
          "early present refusal has no posted sequence or copy wait");
  }
  {
    tick = UINT64_MAX - 16;
    FrameTrace trace(say, now, "present", UINT32_MAX, UINT64_MAX, UINT64_MAX, UINT64_MAX, UINT64_MAX, UINT64_MAX);
    trace.seqno = UINT64_MAX;
    for (int i = FrameTrace::Ready; i < FrameTrace::End; ++i)
      trace.mark(static_cast<FrameTrace::Stage>(i));
    trace.finish(UINT64_MAX);
    check(lines.back().find("seq=18446744073709551615") != std::string::npos,
          "full sequence identity fits the host log buffer");
    check(lines.back().find("ns=18446744073709551600,18446744073709551601") != std::string::npos,
          "absolute nanosecond stamps keep all 64 bits");
  }
  return failures ? 1 : 0;
}
