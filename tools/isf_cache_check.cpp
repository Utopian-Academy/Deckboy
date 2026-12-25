// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// The actual cache helper, independent of SDL and shader compiler. Begin and
// finish ticket order explicitly models deterministic concurrent completions.
#include "engine/isf_cache.hpp"
#include <iostream>
#include <string>

namespace isf = deckboy::isf;
using isf::detail::ShaderCache;
static std::shared_ptr<isf::Shader> make(const std::string& label, std::size_t bytes = 0, bool ok = true) {
  auto sh = std::make_shared<isf::Shader>();
  sh->description = label;
  sh->compiled = ok;
  if (!ok) sh->problem = "fixture compile failure";
  if (bytes) { isf::ImportedImage image; image.rgba.resize(bytes); sh->imported.push_back(std::move(image)); }
  return sh;
}
int main() {
  unsigned checks = 0, fails = 0;
  auto expect = [&](bool ok, const char* label) {
    ++checks;
    if (!ok) ++fails;
    std::cout << (ok ? "ok    " : "FAIL  ") << label << '\n';
  };
  ShaderCache cache;
  {
    auto slow = cache.begin("same", "1");
    auto fast = cache.begin("same", "1");
    auto current = cache.finish(fast, make("new"));
    auto late = cache.finish(slow, make("duplicate"));
    expect(current == late && current->id != 0, "concurrent same revision keeps one shader identity");
    expect(cache.begin("same", "1").cachedShader() == current, "duplicate completion leaves exact published pointer");
  }
  {
    auto slow = cache.begin("ordered", "old");
    auto fast = cache.begin("ordered", "new");
    auto current = cache.finish(fast, make("new"));
    cache.finish(slow, make("old"));
    expect(cache.begin("ordered", "new").cachedShader() == current, "old file stamp cannot replace newer completion");
  }
  {
    auto before = cache.begin("reload", "same stamp");
    cache.forget("reload");
    auto after = cache.begin("reload", "same stamp");
    auto current = cache.finish(after, make("new asset"));
    auto old = cache.finish(before, make("old asset"));
    expect(current->id != old->id && old->description == "old asset", "old in-flight frame retains immutable revision");
    expect(cache.begin("reload", "same stamp").cachedShader() == current, "late decode cannot undo targeted reload");
  }
  {
    auto old = cache.begin("clear", "1");
    cache.clear();
    cache.finish(old, make("before clear"));
    expect(!cache.begin("clear", "1").cachedShader(), "clear invalidates pending publication without new lookup");
  }
  {
    auto slow = cache.begin("independent", "1");
    cache.forget("other");
    auto result = cache.finish(slow, make("same"));
    expect(cache.begin("independent", "1").cachedShader() == result, "unrelated targeted reload preserves pending publication");
  }
  {
    { auto abandoned = cache.begin("abandoned", "1"); }
    auto live = cache.begin("abandoned", "1");
    auto result = cache.finish(live, make("success"));
    expect(cache.begin("abandoned", "1").cachedShader() == result, "abandoned ticket safely releases pending record");
  }
  {
    auto failure = cache.begin("retry", "1");
    auto success = cache.begin("retry", "1");
    auto failed = cache.finish(failure, make("failure", 0, false));
    auto good = cache.finish(success, make("success"));
    expect(!failed->ok() && good->ok() && cache.begin("retry", "1").cachedShader() == good,
           "success replaces a concurrent failure of same stamp");
    auto failureLate = cache.begin("late-failure", "1");
    auto successFirst = cache.begin("late-failure", "1");
    auto valid = cache.finish(successFirst, make("success"));
    auto bad = cache.finish(failureLate, make("failure", 0, false));
    expect(valid == bad && valid->ok(), "late failure cannot replace concurrently published success");
  }
  {
    ShaderCache tiny(4);
    auto a = tiny.begin("a", "1");
    auto pinned = tiny.finish(a, make("a", 4));
    auto b = tiny.begin("b", "1");
    auto other = tiny.finish(b, make("b", 4));
    expect(tiny.begin("a", "1").cachedShader() == pinned, "active imported shader retained above idle cache budget");
    pinned.reset();
    expect(tiny.begin("b", "1").cachedShader() == other && !tiny.begin("a", "1").cachedShader(),
           "released idle imported shader evicted when budget exceeded, live hit retained");
  }
  {
    ShaderCache tiny(4);
    auto slow = tiny.begin("a", "old");
    auto fast = tiny.begin("a", "new");
    auto newest = tiny.finish(fast, make("new", 4));
    newest.reset();
    auto b = tiny.begin("b", "1");
    auto other = tiny.finish(b, make("b", 4)); // newer a gets evicted under pressure
    auto old = tiny.finish(slow, make("old"));
    expect(other->ok() && old->description == "old" && !tiny.begin("a", "old").cachedShader(),
           "older stamp cannot resurrect even after newer cache entry was evicted");
  }
  std::cout << checks - fails << '/' << checks << " cache checks passed\n";
  return fails ? 1 : 0;
}
