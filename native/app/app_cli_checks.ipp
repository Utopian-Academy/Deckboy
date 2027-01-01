// Part of class App — included inside the class body in main.cpp.
// Do NOT compile this file separately.
//
// ═══════════════════════════════════════════════════════════════════════════════
// app_cli_checks.ipp — command-line checks and benches
// ═══════════════════════════════════════════════════════════════════════════════
//
// Self-contained checks and benchmarks run from the command line and in CI:
// pattern dumps, --code-check, --colour-check, --audio-fx-check, effect and
// pattern benches, --atem-probe, --mtc-check, --image-check and --font-check.
// Moved out of app_smoke.ipp unchanged.
// ═══════════════════════════════════════════════════════════════════════════════

  // ---------------------------------------------------------------------------
  // runPatternDump — `--pattern-dump <pattern-id> <out.ppm> [WxH] [t]`
  //
  // Renders one frame of a procedural pattern to a binary PPM for visual
  // inspection outside the app (test-card development, docs screenshots).
  // ---------------------------------------------------------------------------
  // runCodeCheck -- `--code-check`
  //
  // The expression language, asserted against expected values. It is
  // arithmetic: no window, no GPU, no media, so it runs in CI and over ssh.
  //
  // The first case is a regression. compileExpression used to clear the
  // program it was given, so compile() -- which builds the prelude by calling
  // it once per statement -- erased every statement but the last, and every
  // named value except the final one read zero. Six shipped examples drew the
  // wrong picture and nothing said so, because a wrong picture is still a
  // picture. A test that reads a NUMBER back is the only kind that catches it.
  static int runCodeCheck() {
    std::cout << "Deckboy code-source check\n";
    int failures = 0;
    // x, y, cx, cy, r, a, t -- the same order the renderer fills.
    const double vars[7] = {0.25, 0.75, -0.5, 0.5, 0.7071, 2.3562, 2.0};

    struct Case {
      const char* what;
      const char* source;
      int channel;          // 0..2, or 3 for alpha
      double expect;
    };
    // Tolerance is loose on purpose: these assert that a value ARRIVED, not
    // that the libm on this machine rounds a sine the same way as the last.
    const double kTol = 1e-6;
    const Case kCases[] = {
      // ── the regression ───────────────────────────────────────────────────
      {"a named value reads the one above it", "a1 = 0.7;\nb1 = a1;\nb1, 0, 0", 0, 0.7},
      {"three deep", "p = 0.2;\nq = p + 0.3;\ns = q * 2;\ns, 0, 0", 0, 1.0},
      {"the last name still works", "k = 0.4;\nk, 0, 0", 0, 0.4},
      {"a name reads a variable", "h = cx;\nh, 0, 0", 0, -0.5},
      {"a name is reused, not redeclared", "n = 1;\nn = n + 2;\nn, 0, 0", 0, 3.0},
      // ── the fourth channel ───────────────────────────────────────────────
      {"alpha is the fourth expression", "0, 0, 0, 0.25", 3, 0.25},
      {"alpha sees the named values", "m = 0.6;\n0, 0, 0, m", 3, 0.6},
      // ── the old shapes of source, unchanged ──────────────────────────────
      {"one expression is grey (red)",   "0.3", 0, 0.3},
      {"one expression is grey (blue)",  "0.3", 2, 0.3},
      {"three expressions still work",   "0.1, 0.2, 0.3", 2, 0.3},
      // ── arithmetic that the presets lean on ──────────────────────────────
      {"mix blends a to b",        "mix(0, 10, 0.25), 0, 0", 0, 2.5},
      {"clamp holds the range",    "clamp(5, 0, 1), 0, 0", 0, 1.0},
      {"smoothstep at the middle", "smoothstep(0, 1, 0.5), 0, 0", 0, 0.5},
      {"smoothstep below the low edge", "smoothstep(0, 1, -3), 0, 0", 0, 0.0},
      {"a reversed smoothstep inverts", "smoothstep(1, 0, 0), 0, 0", 0, 1.0},
      {"length is a distance",     "length(3, 4), 0, 0", 0, 5.0},
      {"if picks the branch",      "if(1, 7, 9), 0, 0", 0, 7.0},
      {"if picks the other one",   "if(0, 7, 9), 0, 0", 0, 9.0},
      {"unary minus",              "0 - -2, 0, 0", 0, 2.0},
      {"precedence",               "1 + 2 * 3, 0, 0", 0, 7.0},
      {"power is right associative", "2 ^ 3 ^ 2, 0, 0", 0, 512.0},
    };

    std::vector<double> stack;
    for (const Case& c : kCases) {
      const deckboy::code::CompiledSource compiled = deckboy::code::compile(c.source);
      if (!compiled.ok()) {
        std::cout << "  FAIL " << c.what << ": " << compiled.error << '\n';
        ++failures;
        continue;
      }
      std::vector<double> named(compiled.names.size(), 0.0);
      if (!compiled.prelude.empty()) {
        deckboy::code::evaluate(compiled.prelude, vars, stack, &named);
      }
      const deckboy::code::Program& program =
        c.channel == 3 ? compiled.alpha : compiled.channel[c.channel];
      if (c.channel == 3 && !compiled.hasAlpha) {
        std::cout << "  FAIL " << c.what << ": no alpha program was compiled\n";
        ++failures;
        continue;
      }
      const double got = deckboy::code::evaluate(program, vars, stack, &named);
      if (std::fabs(got - c.expect) > kTol) {
        std::cout << "  FAIL " << c.what << ": expected " << c.expect
                  << " got " << got << '\n';
        ++failures;
      }
    }

    // NOISE. Not a fixed value -- the hash is an implementation detail and
    // pinning it would make every future improvement a test failure. What it
    // must do is stay in range, return the same answer for the same input,
    // and actually vary, because a noise that returns a constant makes a cloud
    // that is a rectangle and nothing else would notice.
    {
      const deckboy::code::CompiledSource n =
        deckboy::code::compile("noise(x*7, y*7), 0, 0");
      if (!n.ok()) {
        std::cout << "  FAIL noise compiles: " << n.error << '\n';
        ++failures;
      } else {
        double lo = 2.0, hi = -1.0, first = 0.0;
        bool varied = false;
        std::vector<double> named;
        for (int i = 0; i < 64; ++i) {
          const double u = i / 64.0;
          const double probe[7] = {u, 1.0 - u, 0, 0, 0, 0, 0};
          const double v = deckboy::code::evaluate(n.channel[0], probe, stack, &named);
          if (i == 0) first = v;
          if (std::fabs(v - first) > 1e-9) varied = true;
          lo = v < lo ? v : lo;
          hi = v > hi ? v : hi;
        }
        if (lo < 0.0 || hi > 1.0) {
          std::cout << "  FAIL noise stays in 0..1: got " << lo << ".." << hi << '\n';
          ++failures;
        }
        if (!varied) {
          std::cout << "  FAIL noise varies: every sample was " << first << '\n';
          ++failures;
        }
        const double probe[7] = {0.3, 0.4, 0, 0, 0, 0, 0};
        const double a = deckboy::code::evaluate(n.channel[0], probe, stack, &named);
        const double b = deckboy::code::evaluate(n.channel[0], probe, stack, &named);
        if (a != b) {
          std::cout << "  FAIL noise repeats: " << a << " then " << b << '\n';
          ++failures;
        }
      }
    }

    // A BAD SOURCE MUST SAY SO. Reporting an error is half the language: the
    // editor shows it, and a source that compiled to something wrong instead
    // would be the fault above all over again.
    const char* kBad[] = {
      "nosuchname",              // unknown name
      "sin()",                   // no argument
      "sin(1, 2)",               // too many
      "1, 2",                    // two expressions is not a thing
      "1, 2, 3, 4, 5",           // nor five
      "(1 + 2",                  // unbalanced
      "1e999",                   // out of range
      "x = ;",                   // nothing to assign
      "t = 1;\n0, 0, 0",         // t is already part of the language
      "sin = 1;\n0, 0, 0",       // so is sin
      "later;\nlater = 1;\n0,0,0",   // forward reference
    };
    for (const char* bad : kBad) {
      if (deckboy::code::compile(bad).ok()) {
        std::cout << "  FAIL should not compile: " << bad << '\n';
        ++failures;
      }
    }

    // THE SHIPPED PRESETS, every one of them. They are the language's
    // documentation and its most-used surface; a preset that stops compiling
    // is a broken button on the editor.
    for (const auto& example : codeExamples()) {
      const deckboy::code::CompiledSource compiled =
        deckboy::code::compile(example.expression);
      if (!compiled.ok()) {
        std::cout << "  FAIL preset \"" << example.name << "\": "
                  << compiled.error << '\n';
        ++failures;
      }
    }

    std::cout << (failures ? "code-check: FAILED " : "code-check: ok, ")
              << (failures ? std::to_string(failures) + " failures"
                           : std::string("all cases passed"))
              << '\n';
    return failures ? 1 : 0;
  }

  // runCodeDump -- `--code-dump <expression|@file> <out.ppm> [WxH] [t]`
  //
  // The expression source, rendered once with no window and no GPU. The app
  // keeps the last good picture when an expression will not compile, which is
  // right for someone typing live and wrong for a check: here a compile error
  // is an exit code and the message is printed, so a preset that has rotted
  // fails the sweep instead of quietly writing the frame before it.
  //
  // `@path` reads the expression from a file. Presets carry semicolons,
  // commas and newlines, and no quoting convention survives being passed
  // through a shell on three platforms.
  static int runCodeDump(const std::string& expressionOrFile,
                         const std::string& outPath, int w, int h, double t) {
    std::string expression = expressionOrFile;
    if (!expression.empty() && expression[0] == '@') {
      std::ifstream in(expression.substr(1), std::ios::binary);
      if (!in) {
        std::cout << "code-dump: cannot read " << expression.substr(1) << '\n';
        return 1;
      }
      std::ostringstream buffer;
      buffer << in.rdbuf();
      expression = buffer.str();
    }
    // Compiled here as well as in the renderer, only so the error can be
    // reported. The renderer's own cache does the compile that counts.
    const deckboy::code::CompiledSource compiled = deckboy::code::compile(expression);
    if (!compiled.ok()) {
      std::cout << "code-dump: " << compiled.error << '\n';
      return 1;
    }
    Cue cue;
    cue.kind = CueKind::Pattern;
    cue.name = "code-dump";
    cue.path = "code";
    cue.codeExpression = expression;
    cue.width = w;
    cue.height = h;
    auto frame = MediaEngine::buildPatternFrame(cue, t, w, h);
    if (!frame || frame->pixels.empty()) {
      std::cout << "code-dump: build failed\n";
      return 1;
    }
    std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
    if (!out) {
      std::cout << "code-dump: cannot write " << outPath << '\n';
      return 1;
    }
    // Over black, for the same reason --pattern-dump does it: PPM has no
    // alpha, and a shape written straight would draw its glow at full
    // strength where the output fades it away.
    out << "P6\n" << frame->width << ' ' << frame->height << "\n255\n";
    std::size_t opaque = 0, clear = 0;
    for (std::size_t i = 0; i + 3 < frame->pixels.size(); i += 4) {
      const unsigned alpha = frame->pixels[i + 3];
      if (alpha == 255) ++opaque; else if (alpha == 0) ++clear;
      for (int c = 0; c < 3; ++c) {
        out.put(static_cast<char>(frame->pixels[i + c] * alpha / 255u));
      }
    }
    // The coverage numbers are the point of the tool for a SHAPE. A preset
    // that is meant to sit over a picture and comes back 100% opaque has
    // silently become a background, and the picture alone does not say so --
    // it looks fine over the black the dump writes.
    const std::size_t total = static_cast<std::size_t>(frame->width) * frame->height;
    std::cout << "code-dump: wrote " << outPath << " ("
              << frame->width << "x" << frame->height << ") opaque "
              << (total ? opaque * 100 / total : 0) << "% clear "
              << (total ? clear * 100 / total : 0) << "%\n";
    return 0;
  }

  // gpu: --gpu-source-dump, the same frame made on the card (runGpuSource
  // from MediaEngine::planGpuSource) and read back, for check_gpu_sources.py.
  // DECKBOY_SOURCE_EVERY=<prefix>: each warm-up frame (DECKBOY_SOURCE_WARM)
  // also written, as <prefix>0000.ppm on, for a clip of either path.
  static void writeWarmFrame(int index, const std::vector<std::uint8_t>& rgba, int w, int h) {
    const char* prefix = std::getenv("DECKBOY_SOURCE_EVERY");
    if (!prefix || !*prefix || w <= 0 || h <= 0 || rgba.size() < static_cast<std::size_t>(w) * h * 4) return;
    char name[16];
    std::snprintf(name, sizeof(name), "%04d.ppm", index);
    std::ofstream out(std::string(prefix) + name, std::ios::binary | std::ios::trunc);
    out << "P6\n" << w << ' ' << h << "\n255\n";
    for (std::size_t i = 0; i + 3 < rgba.size(); i += 4) out.write(reinterpret_cast<const char*>(&rgba[i]), 3);
  }

  static int runPatternDump(const std::string& patternId, const std::string& outPath,
                            int w, int h, double t, bool gpu = false) {
    // Fonts, for a pattern that draws words (the Magic 8 Ball, a timer): a
    // headless dump starts nothing else, and the words simply went missing.
    TTF_Init();
#if defined(DECKBOY_EXPERIMENTAL_VOLUMETRIC_FIRESIDE)
    // Fixture only: explicit opt-in CPU reference, not a persisted cue or live
    // control. Prepared and validated before any frame or warm-frame build.
    std::unique_ptr<deckboy::experimental::fireside::Cache> volumeCache;
    std::optional<deckboy::experimental::fireside::ScopedVolume> volumeScope;
    if (patternId == "fireside-volume" || patternId.rfind("fireside-volume:", 0) == 0) {
      if (gpu || !deckboy::experimental::fireside::prepareLiveVolume()) {
        std::cerr << "Volumetric Fireside preflight unavailable for requested route\n";
        return 2;
      }
    }
    if (patternId == "fireside:volume") {
      if (gpu) {
        std::cerr << "gpu-source-dump: volumetric Fireside GPU route is not qualified yet\n";
        return 2;
      }
      const char* path = SDL_getenv("DECKBOY_FIRESIDE_VOLUME_CACHE");
      if (path && *path) volumeCache = deckboy::experimental::fireside::loadPrepared(fs::u8path(path), 992);
      if (!volumeCache) {
        std::cerr << "pattern-dump: missing or invalid prepared Fireside volume cache\n";
        return 2;
      }
      volumeScope.emplace(volumeCache.get());
    }
#endif
    Cue cue;
    cue.kind = CueKind::Pattern;
    cue.name = "pattern-dump";
    // Keep all existing reference dumps on their original full GPU raster.
    // A new opt-in raster=detail variant exercises the live Detail route.
    cue.neonDrift.nativeRaster = true;
    // `fireside:snow` -- a pattern id may carry one variant, the way
    // --effect-dump carries its amount. Without it the hearth's window could
    // only be seen by clicking it in a running app, and a headless dump is the
    // only kind of check that runs in CI or over ssh.
    std::string id = patternId;
    // `isf:<file.fs>` -- a shader: the colon belongs to the path, not a variant.
    std::string isfFile;
    if (id.size() > 4 && id.compare(0, 4, "isf:") == 0) {
      isfFile = id.substr(4);
      id = "isf";
    }
    const std::size_t variantAt = isfFile.empty() ? id.find(':') : std::string::npos;
    if (variantAt != std::string::npos) {
      const std::string variant = id.substr(variantAt + 1);
      id = id.substr(0, variantAt);
      if (deckboy::liquid::known(id)) {
        std::stringstream parts(variant);std::string part;
        while(std::getline(parts,part,',')){
          const auto eq=part.find('=');if(eq==std::string::npos)continue;
          const std::string key=part.substr(0,eq),value=part.substr(eq+1);
          try {
            std::size_t used=0;const double v=std::stod(value,&used);
            if(used!=value.size()||!std::isfinite(v))continue;
            if(key=="speed")cue.liquid.speed=static_cast<float>(std::clamp(v,0.0,1.0));
            else if(key=="scale")cue.liquid.scale=static_cast<float>(std::clamp(v,0.0,1.0));
            else if(key=="density")cue.liquid.density=static_cast<float>(std::clamp(v,0.0,1.0));
            else if(key=="turbulence")cue.liquid.turbulence=static_cast<float>(std::clamp(v,0.0,1.0));
            else if(key=="colour")cue.liquid.colour=static_cast<float>(std::clamp(v,0.0,1.0));
            else if(key=="intensity")cue.liquid.intensity=static_cast<float>(std::clamp(v,0.0,1.0));
            else if(key=="seed")cue.liquid.seed=static_cast<std::uint32_t>(std::llround(std::clamp(v,0.0,4294967295.0)));
          } catch(const std::exception&) { /* keep valid defaults */ }
        }
      } else if (id == "moire-field") {
        // `moire-field:ripple,density=0.8,palette=2` -- a shape by name, and
        // any control as its stored 0-1 value, so every control can be
        // proven to move the picture without a running app.
        std::stringstream parts(variant);
        std::string part;
        while (std::getline(parts, part, ',')) {
          const std::size_t eq = part.find('=');
          if (eq == std::string::npos) {
            for (int s = 0; s < kMoireShapeCount; ++s)
              if (part == moireShapeName(s)) cue.moire.shape = s;
            continue;
          }
          const std::string key = part.substr(0, eq);
          const double v = std::atof(part.substr(eq + 1).c_str());
          MoireSettings& m = cue.moire;
          if (key == "shape") m.shape = std::clamp(static_cast<int>(v), 0, kMoireShapeCount - 1);
          else if (key == "palette") m.palette = std::clamp(static_cast<int>(v), 0, kMoirePaletteCount - 1);
          else if (key == "density") m.density = v;
          else if (key == "speed") m.speed = v;
          else if (key == "warp") m.warp = v;
          else if (key == "turn") m.turn = v;
          else if (key == "cx") m.centreX = v;
          else if (key == "cy") m.centreY = v;
          else if (key == "grey") m.grey = v;
          else if (key == "hue") m.hue = v;
        }
      } else if (id == "swirl") {
        // `swirl:echo,palette=3,flow=1` -- a mode by name, and any control
        // by its stored value.
        std::stringstream parts(variant);
        std::string part;
        while (std::getline(parts, part, ',')) {
          SwirlSettings& sw = cue.swirl;
          const std::size_t eq = part.find('=');
          if (eq == std::string::npos) {
            for (int k = 0; k < kSwirlModeCount; ++k) if (part == swirlModeName(k)) sw.mode = k;
            continue;
          }
          const std::string key = part.substr(0, eq);
          const double v = std::atof(part.substr(eq + 1).c_str());
          if (key == "mode") sw.mode = std::clamp(static_cast<int>(v), 0, kSwirlModeCount - 1);
          else if (key == "palette") sw.palette = std::clamp(static_cast<int>(v), 0, kSwirlPaletteCount - 1);
          else if (key == "speed") sw.speed = v;
          else if (key == "twist") sw.twist = v;
          else if (key == "pixels") sw.cells = static_cast<int>(v);
          else if (key == "colour") sw.hue = v;
          else if (key == "zoom") sw.zoom = v;
          else if (key == "flow") sw.flow = v;
          else if (key == "cx") sw.centreX = v;
          else if (key == "cy") sw.centreY = v;
          else if (key == "bands") sw.bands = static_cast<int>(v);
        }
      } else if (id == "illusion") {
        // `illusion:cafe,count=0.8,palette=2` -- a shape, form or flow by
        // name, and any control as its stored 0-1 value.
        std::stringstream parts(variant);
        std::string part;
        while (std::getline(parts, part, ',')) {
          const std::size_t eq = part.find('=');
          IllusionSettings& il = cue.illusion;
          if (eq == std::string::npos) {
            for (int k = 0; k < kIllusionShapeCount; ++k) if (part == illusionShapeName(k)) il.shape = k;
            for (int k = 0; k < kIllusionFormCount; ++k) if (part == illusionFormName(k)) il.form = k;
            for (int k = 0; k < kIllusionFlowCount; ++k) if (part == illusionFlowName(k)) il.flow = k;
            if (part == "flip") il.flip = true;
            continue;
          }
          const std::string key = part.substr(0, eq);
          const double v = std::atof(part.substr(eq + 1).c_str());
          if (key == "palette") il.palette = std::clamp(static_cast<int>(v), 0, kIllusionPaletteCount - 1);
          else if (key == "size") il.size = v;
          else if (key == "count") il.count = v;
          else if (key == "edge") il.edge = v;
          else if (key == "speed") il.speed = v;
          else if (key == "cx") il.centreX = v;
          else if (key == "cy") il.centreY = v;
          else if (key == "grey") il.tone = v;
          else if (key == "hue1") il.hue1 = v;
          else if (key == "hue2") il.hue2 = v;
          else if (key == "angle") il.angle = v;
        }
      } else if (id == "neondrift") {
        // `neondrift:360,detail=2,wind=0.9` -- the view by name, and any
        // control by its stored value (look 0-1, detail 0-2, the rest 0-1).
        std::stringstream parts(variant);
        std::string part;
        while (std::getline(parts, part, ',')) {
          NeonDriftSettings& nd = cue.neonDrift;
          const std::size_t eq = part.find('=');
          if (eq == std::string::npos) {
            if (part == "360") nd.view = 1;
            if (part == "flat") nd.view = 0;
            continue;
          }
          const std::string key = part.substr(0, eq);
          const double v = std::atof(part.substr(eq + 1).c_str());
          if (key == "speed") nd.speed = v;
          else if (key == "density") nd.density = v;
          else if (key == "size") nd.size = v;
          else if (key == "spin") nd.spin = v;
          else if (key == "ribbons") nd.ribbons = v;
          else if (key == "wind") nd.wind = v;
          else if (key == "look") nd.look = v;
          else if (key == "bank") nd.roll = v;
          else if (key == "glow") nd.glow = v;
          else if (key == "lens") nd.fov = v;
          else if (key == "colour") nd.colour = v;
          else if (key == "bright") nd.bright = v;
          else if (key == "detail") nd.detail = std::clamp(static_cast<int>(v), 0, 2);
          else if (key == "raster") {
            const auto mode = part.substr(eq + 1);
            if (mode == "detail") nd.nativeRaster = false;
            else if (mode == "native") nd.nativeRaster = true;
            else { std::cerr << "pattern-dump: raster must be detail or native\n"; return 2; }
          }
          // The swappable parts: a colour set, an object set, MIX (mix1 to
          // mix17), your own colours (c1 to c7 as hex), where the picture
          // shows, and the operator's own files.
          else if (key == "palette") nd.palette = std::clamp(static_cast<int>(v), 0, kNeonDriftPalettes - 1);
          else if (key == "objects") nd.objects = std::clamp(static_cast<int>(v), 0, kNeonDriftObjectSets - 1);
          else if (key == "on") nd.pictureOn = std::clamp(static_cast<int>(v), 0, kNeonDriftPictureOns - 1);
          else if (key.size() > 3 && key.compare(0, 3, "mix") == 0) {
            const int k = std::atoi(key.c_str() + 3);
            if (k >= 1 && k <= kNeonDriftMixKinds) nd.mix[static_cast<std::size_t>(k - 1)] = std::clamp(v, 0.0, 1.0);
          } else if (key.size() == 2 && key[0] == 'c' && key[1] >= '1' && key[1] <= '7') {
            nd.colours[static_cast<std::size_t>(key[1] - '1')] =
                static_cast<int>(std::strtol(part.substr(eq + 1).c_str(), nullptr, 16) & 0xFFFFFF);
          } else if (key == "picture") nd.picture = part.substr(eq + 1);
          else if (key == "logo") nd.logo = part.substr(eq + 1);
          else if (key == "model" && nd.models.size() < static_cast<std::size_t>(kNeonDriftMaxModels)) {
            nd.models.push_back(part.substr(eq + 1));
          }
        }
      } else if (id == "sutekh") {
        // `sutekh:machine=10,detail=2,travel=0.4` -- any control by its
        // stored value (machine 0-28, detail 0-2, the rest 0-1), and bounce.
        std::stringstream parts(variant);
        std::string part;
        while (std::getline(parts, part, ',')) {
          SutekhSettings& tun = cue.sutekh;
          const std::size_t eq = part.find('=');
          if (eq == std::string::npos) {
            if (part == "bounce") tun.bounce = true;
            continue;
          }
          const std::string key = part.substr(0, eq);
          const double v = std::atof(part.substr(eq + 1).c_str());
          if (key == "machine") tun.machine = std::clamp(v, 0.0, kSutekhMachines - 1.0);
          else if (key == "travel") tun.travel = v;
          else if (key == "linger") tun.linger = v;
          else if (key == "glide") tun.glide = v;
          else if (key == "from") tun.from = std::clamp(static_cast<int>(v), 0, kSutekhMachines - 1);
          else if (key == "to") tun.to = std::clamp(static_cast<int>(v), 0, kSutekhMachines - 1);
          else if (key == "speed") tun.speed = v;
          else if (key == "scale") tun.scale = v;
          else if (key == "colour") tun.colour = v;
          else if (key == "feedback") tun.feedback = v;
          else if (key == "listens") tun.listens = v;
          else if (key == "bright") tun.bright = v;
          else if (key == "detail") tun.detail = std::clamp(static_cast<int>(v), 0, 2);
        }
      } else if (id == "optical-lab") {
        std::istringstream parts(variant);
        std::string part;
        while (std::getline(parts, part, ',')) {
          const auto eq = part.find('=');
          if (eq == std::string::npos) continue;
          const auto key = part.substr(0, eq);
          const double v = std::atof(part.substr(eq + 1).c_str());
          if (!std::isfinite(v)) continue;
          auto& s = cue.opticalLab;
          if (key == "mode") s.mode = static_cast<int>(std::clamp(v, 0.0, 2.0));
          else if (key == "motion") s.motion = static_cast<int>(std::clamp(v, 0.0, 2.0));
          else if (key == "seed") s.seed = static_cast<unsigned>(std::clamp(v, 0.0, 65535.0));
          else if (key == "period") s.period = v;
          else if (key == "density") s.density = v;
          else if (key == "thickness") s.thickness = v;
          else if (key == "wavelength") s.wavelength = v;
          else if (key == "angle") s.angle = v;
          else if (key == "brightness") s.brightness = v;
        }
        cue.opticalLab = deckboy::optical::normalized(cue.opticalLab);
      } else if (id == "lumia") {
        // `lumia:mandala,palette=3,flow=0.8` -- a mode by name, and any
        // control as its stored 0-1 value.
        std::stringstream parts(variant);
        std::string part;
        while (std::getline(parts, part, ',')) {
          const std::size_t eq = part.find('=');
          if (eq == std::string::npos) {
            for (int m = 0; m < kLumiaModeCount; ++m)
              if (part == lumiaModeName(m)) cue.lumia.mode = m;
            for (int pl = 0; pl < kLumiaPaletteCount; ++pl)
              if (part == lumiaPaletteName(pl)) cue.lumia.palette = pl;
            continue;
          }
          const std::string key = part.substr(0, eq);
          const double v = std::atof(part.substr(eq + 1).c_str());
          LumiaSettings& l = cue.lumia;
          if (key == "palette") l.palette = std::clamp(static_cast<int>(v), 0, kLumiaPaletteCount - 1);
          else if (key == "mode") l.mode = std::clamp(static_cast<int>(v), 0, kLumiaModeCount - 1);
          else if (key == "topbottom") l.topBottom = v >= 0.5;
          else if (key == "listens") l.listens = v >= 0.5;
          else if (key == "flow") l.flow = v;
          else if (key == "water") l.water = v;
          else if (key == "ripple") l.ripple = v;
          else if (key == "jet") l.jet = v;
          else if (key == "prism") l.prism = v;
          else if (key == "split") l.split = v;
          else if (key == "focus") l.focus = v;
          else if (key == "shimmer") l.shimmer = v;
          else if (key == "mirrors") l.mirrors = v;
          else if (key == "angle") l.angle = v;
          else if (key == "spin") l.spin = v;
          else if (key == "lens") l.lens = v;
          else if (key == "glow") l.glow = v;
          else if (key == "bright") l.bright = v;
          else if (key == "trail") l.trail = v;
        }
      } else {
        cue.firesideView = firesideViewFromToken(variant);
      }
    }
    if (deckboy::liquid::known(id) && (!deckboy::liquid::enabled(id) || (gpu && !MediaEngine::patternMadeOnGpu(id)))) {
      std::cerr << "pattern-dump: experimental generator is disabled or GPU pipeline unqualified\n";
      return 2;
    }
    cue.path = isfFile.empty() ? id : deckboy::isf::cuePathFor(isfFile);
    cue.width = w;
    cue.height = h;
    // Neon Drift's own files load in the background: the dump waits for them.
    // DECKBOY_NEON_ADAPTIVE=1 keeps the slow-processor raster on, to test it.
    if (id == "neondrift") MediaEngine::setNeonDriftAdaptive(std::getenv("DECKBOY_NEON_ADAPTIVE") != nullptr);
    if (id == "neondrift" && !MediaEngine::awaitNeonDriftAssets(cue, 120000)) {
      std::cerr << "pattern-dump: Neon Drift's files did not load in time\n";
    }
    std::optional<DecodedFrame> frame;
    if (gpu && !isfFile.empty()) {
      // Diagnostic only, never in the desk: known bin-centred stereo PCM
      // lets the real GPU dump check audioFFT orientation and amplitude.
      if (const char* audio = std::getenv("DECKBOY_ISF_TEST_AUDIO"); audio && std::string_view(audio) == "stereo") {
        deckboy::isf::SpectrumPcm pcm;
        pcm.frames = deckboy::isf::kSpectrumFrames;
        pcm.revision = 1;
        for (std::size_t i = 0; i < pcm.frames; ++i) {
          const double phase = 6.283185307179586 * i / pcm.frames;
          pcm.samples[i * 2] = static_cast<std::int16_t>(std::lround(26214.0 * std::sin(32.0 * phase)));
          pcm.samples[i * 2 + 1] = static_cast<std::int16_t>(std::lround(16384.0 * std::sin(352.0 * phase)));
        }
        deckboy::isf::spectrumHub().publish(pcm, 0);
      }
      const auto shader = deckboy::isf::loadShader(isfFile);
      if (!shader->ok()) {
        std::cerr << "gpu-source-dump: " << (shader->problem.empty() ? "the shader did not compile" : shader->problem)
                  << std::endl;
        return 6;
      }
    }
    if (gpu) {
      if (id == "optical-lab") {
        deckboy::optical::warmGpuShader();
        if (!deckboy::optical::readyGpuShader()) {
          std::cerr << "gpu-source-dump: built-in optical shader unavailable: "
                    << (deckboy::optical::gpuProgram ? deckboy::optical::gpuProgram->problem : "not compiled") << '\n';
          return 6;
        }
      }
      if (!MediaEngine::cueMadeOnGpu(cue)) {
        std::cerr << "gpu-source-dump: " << id << " has no GPU version\n";
        return 2;
      }
      if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::cerr << "gpu-source-dump: no video: " << SDL_GetError() << '\n';
        return 1;
      }
      SDL_Window* window = SDL_CreateWindow("gpu-source-dump", 64, 64, SDL_WINDOW_HIDDEN);
      SDL_Renderer* renderer = nullptr;
      if (window) {
        const char* forced = std::getenv("DECKBOY_OUTPUT_RENDERER");
        renderer = (forced && *forced) ? SDL_CreateRenderer(window, forced) : deckboyCreateRenderer(window);
      }
      deckboy::gpu::GpuEffects* g = renderer ? deckboy::gpu::createGpuEffects(renderer) : nullptr;
      if (!g) {
        std::cerr << "gpu-source-dump: no GPU effects on this renderer\n";
        return 3;
      }
      std::cout << "gpu-source-dump: on " << deckboy::gpu::gpuEffectsBackend(g) << '\n';
      deckboy::gpu::SourcePlan plan;
      DecodedFrame made;
      made.width = w;
      made.height = h;
      int rw = 0, rh = 0;
      double at = t;
      deckboy::isf::FrameClock isfClock;
      // DECKBOY_SOURCE_WARM=<n>: n frames a 60th of a second apart before the
      // one written, ending at `seconds`, so a source with a history (the
      // Tunneller's feedback and echoes) is dumped with one. The CPU dump
      // takes the same frames.
      const int warm = std::getenv("DECKBOY_SOURCE_WARM") ? std::clamp(std::atoi(std::getenv("DECKBOY_SOURCE_WARM")), 0, 3600) : 0;
      // The card's picture may be drawn smaller than asked (the Tunneller's,
      // as its CPU picture is): read back whatever size it made.
      const auto run = [&]() {
        return MediaEngine::planGpuSource(cue, at, w, h, plan, &isfClock) && deckboy::gpu::runGpuSource(g, 0, plan) &&
               deckboy::gpu::readGpuEffectsResult(g, 0, made.pixels, rw, rh) && rw == plan.width && rh == plan.height;
      };
      for (int k = warm; k > 0; --k) {
        at = t - k / 60.0;
        if (run()) writeWarmFrame(warm - k, made.pixels, rw, rh);
      }
      at = t;
      const bool ok = run();
      // Opt-in integration witness for the Lumia -> D3D11 effects handoff.
      // Compare against the CPU effects on the *same* GPU-generated pixels,
      // not a different source frame. This catches slot aliasing and a missing
      // effect that independent shader tests cannot detect.
      if (ok && id == "lumia" && std::getenv("DECKBOY_SOURCE_FX_VERIFY")) {
        using namespace deckboy::effects;
        CueEffect ripple, glow;
        ripple.kind = CueEffectKind::Ripple;
        ripple.amount = 1.0f;
        applyCueEffectArrivalDefaults(ripple);
        glow.kind = CueEffectKind::Glow;
        glow.amount = 0.8f;
        applyCueEffectArrivalDefaults(glow);
        const std::vector<CueEffect> stack{ripple, glow};
        CueEffectContext ctx;
        ctx.width = rw; ctx.height = rh; ctx.frameIndex = 12; ctx.seconds = t;
        auto expected = made.pixels;
        applyCueEffectStack(expected, stack, ctx);
        SDL_Texture* source = deckboy::gpu::runGpuSource(g, 0, plan);
        SDL_Texture* result = source ? deckboy::gpu::runGpuEffectsDrawn(g, 0, source, rw, rh, stack, ctx) : nullptr;
        std::vector<std::uint8_t> actual;
        int aw = 0, ah = 0;
        bool good = result && deckboy::gpu::readGpuEffectsResult(g, 0, actual, aw, ah) &&
                    aw == rw && ah == rh && actual.size() == expected.size();
        double mean = 0.0;
        std::size_t off = 0;
        if (good) {
          for (std::size_t i = 0; i < actual.size(); ++i) {
            const int d = std::abs(int(actual[i]) - int(expected[i]));
            mean += d;
            if (d > 2) ++off;
          }
          mean /= actual.size();
          good = mean <= 0.6 && double(off) / actual.size() <= 0.01;
          made.pixels = std::move(actual);
        }
        std::printf("source-fx-verify: %s %dx%d mean %.5f off %zu %s\n",
                    id.c_str(), rw, rh, mean, off, good ? "PASS" : "FAIL");
        if (!good) {
          deckboy::gpu::destroyGpuEffects(g);
          SDL_DestroyRenderer(renderer);
          SDL_DestroyWindow(window);
          return 8;
        }
      }
      made.width = rw;
      made.height = rh;
      // DECKBOY_SOURCE_BENCH=<n>: n more frames, a 60th of a second apart (so
      // each traces afresh, as on air), planned, drawn and read back; the
      // median. The read-back waits for the card, so this is an upper bound:
      // an output never reads back.
      if (const char* benchEnv = std::getenv("DECKBOY_SOURCE_BENCH"); ok && benchEnv) {
        const int runs = std::clamp(std::atoi(benchEnv), 1, 500);
        std::vector<double> ms, planMs, deskMs;
        for (int i = 0; i < runs; ++i) {
          at += 1.0 / 60.0;
          const auto t0 = std::chrono::steady_clock::now();
          run();
          ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        }
        // What the app's main thread pays each frame: the plan, and the
        // desk's small picture (rebuildPatternFrame makes it at 640 wide).
        DecodedFrame desk;
        desk.width = std::min(w, 640);
        desk.height = std::max(1, static_cast<int>(std::lround(static_cast<double>(h) * desk.width / w)));
        for (int i = 0; i < runs; ++i) {
          at += 1.0 / 60.0;
          auto t0 = std::chrono::steady_clock::now();
          MediaEngine::planGpuSource(cue, at, w, h, plan, &isfClock);
          planMs.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
          t0 = std::chrono::steady_clock::now();
          MediaEngine::buildGpuSourceDeskPicture(desk, cue, at);
          deskMs.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        }
        std::sort(ms.begin(), ms.end());
        std::sort(planMs.begin(), planMs.end());
        std::sort(deskMs.begin(), deskMs.end());
        std::printf("source-bench: %s %dx%d median %.2f ms, min %.2f, max %.2f (%d runs); main thread: the plan "
                    "%.3f ms, the desk picture %.2f ms\n",
                    id.c_str(), w, h, ms[ms.size() / 2], ms.front(), ms.back(), runs, planMs[planMs.size() / 2],
                    deskMs[deskMs.size() / 2]);
      }
      if (!ok && (!isfFile.empty() || id == "optical-lab")) {
        std::string why;
        const auto sh = id == "optical-lab" ? deckboy::optical::readyGpuShader() : deckboy::isf::loadShader(isfFile);
        const bool supported = id == "optical-lab" && sh
            ? deckboy::gpu::gpuEffectsRunPrecompiledShader(g, *sh, &why) : deckboy::gpu::gpuEffectsRunIsf(g, &why);
        if (!supported) std::cerr << "gpu-source-dump: " << why << std::endl;
        else if (sh) {
          const std::string device = deckboy::gpu::gpuIsfProblem(g, *sh);
          if (!device.empty()) std::cerr << "gpu-source-dump: " << device << std::endl;
        }
      }
      deckboy::gpu::destroyGpuEffects(g);
      SDL_DestroyRenderer(renderer);
      SDL_DestroyWindow(window);
      if (!ok) {
        std::cerr << "gpu-source-dump: the GPU run failed\n";
        return 5;
      }
      frame = std::move(made);
    } else {
      const int warm = std::getenv("DECKBOY_SOURCE_WARM") ? std::clamp(std::atoi(std::getenv("DECKBOY_SOURCE_WARM")), 0, 3600) : 0;
      for (int k = warm; k > 0; --k) {
        const auto made = MediaEngine::buildPatternFrame(cue, t - k / 60.0, w, h);
        if (made) writeWarmFrame(warm - k, made->pixels, made->width, made->height);
      }
      frame = MediaEngine::buildPatternFrame(cue, t, w, h);
    }
    if (!frame || frame->pixels.empty()) {
      std::cout << "pattern-dump: build failed for " << patternId << '\n';
      return 1;
    }
    std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
    if (!out) {
      std::cout << "pattern-dump: cannot write " << outPath << '\n';
      return 1;
    }
    // OVER BLACK, the way an output with nothing beneath it shows it. PPM
    // has no alpha, and writing the colour channels straight drew a
    // transparent source's glow at full strength where the output fades it
    // out -- the dump looked nothing like the picture. Every opaque pattern
    // (alpha 255 throughout) writes exactly the bytes it always did.
    out << "P6\n" << frame->width << ' ' << frame->height << "\n255\n";
    for (std::size_t i = 0; i + 3 < frame->pixels.size(); i += 4) {
      const unsigned alpha = frame->pixels[i + 3];
      for (int c = 0; c < 3; ++c) {
        out.put(static_cast<char>(frame->pixels[i + c] * alpha / 255u));
      }
    }
    std::cout << "pattern-dump: wrote " << outPath << " ("
              << frame->width << "x" << frame->height << ")\n";
    return 0;
  }

  // runColourCheck -- `--colour-check`. What the effect colour picker relies
  // on and nothing can see from outside: a typed colour meaning what it says,
  // a hue surviving the trip to a colour and back, and the effect's colour
  // surviving a save -- with a show saved before it opening exactly as it was.
  static int runColourCheck() {
    int failed = 0;
    auto check = [&](const std::string& what, bool ok, const std::string& detail = {}) {
      std::printf("  %-58s %s\n", what.c_str(), ok ? "ok" : ("FAIL " + detail).c_str());
      if (!ok) ++failed;
    };
    auto hex = [](std::uint32_t c) {
      char t[8];
      std::snprintf(t, sizeof(t), "%06x", static_cast<unsigned>(c));
      return std::string(t);
    };
    std::vector<deckboy::colours::LibraryColour> none;
    const struct { const char* typed; std::uint32_t want; } typed[] = {
      {"#ff2040", 0xff2040}, {"ff2040", 0xff2040}, {"#F24", 0xff2244}, {"0xff2040", 0xff2040},
      {"255 32 64", 0xff2040}, {"rgb(255, 32, 64)", 0xff2040}, {"255,32,64", 0xff2040},
      {"crimson", 0xdc143c}, {"Rebecca Purple", 0x663399}, {"grey", 0x808080},
      {"RAL 3020", 0xc1121c}, {"ral3020", 0xc1121c}, {"3020", 0xc1121c}, {"traffic red", 0xc1121c},
    };
    for (const auto& t : typed) {
      const auto m = deckboy::colours::findColour(t.typed, none);
      check(std::string("\"") + t.typed + "\" is #" + hex(t.want), m && m->rgb == t.want,
            m ? "#" + hex(m->rgb) : "no match");
    }
    for (const char* nothing : {"186", "", "   ", "not a colour at all", "256 0 0", "#ff20"}) {
      const auto m = deckboy::colours::findColour(nothing, none);
      check(std::string("\"") + nothing + "\" is not a colour", !m || !m->exact,
            m ? "#" + hex(m->rgb) + " " + m->name : "");
    }
    // An operator's own table, the way a Pantone export reads.
    const dbfs::path folder = dbfs::temp_directory_path() / ("deckboy-colour-check-" + std::to_string(SDL_GetTicks()));
    std::error_code ec;
    dbfs::create_directories(folder, ec);
    {
      std::ofstream csv((folder / "pantone.csv").string());
      csv << "Name,Hex\r\nPANTONE 186 C,#C8102E\r\n\"PANTONE 2945 C\";004C97\r\nnot a colour line\r\n";
    }
    const auto libraries = deckboy::colours::loadColourLibraries(folder);
    dbfs::remove_all(folder, ec);
    check("an operator's table loads (2 colours)", libraries.size() == 2, std::to_string(libraries.size()));
    for (const auto& [typedName, want] : std::vector<std::pair<std::string, std::uint32_t>> {
           {"186 C", 0xc8102e}, {"pantone 186c", 0xc8102e}, {"2945 C", 0x004c97}}) {
      const auto m = deckboy::colours::findColour(typedName, libraries);
      check("\"" + typedName + "\" from that table", m && m->exact && m->rgb == want,
            m ? "#" + hex(m->rgb) : "no match");
    }
    // The hue round trip, and a grey having none.
    for (const std::uint32_t c : {0xff0000u, 0x00ff00u, 0x0000ffu, 0xffff00u, 0x00ffffu, 0xff00ffu}) {
      const double h = deckboy::effects::colourHue01(c);
      check("#" + hex(c) + " goes to a hue and back", h >= 0.0 && deckboy::effects::hueColour(h) == c,
            "#" + hex(deckboy::effects::hueColour(h)));
    }
    check("a grey has no hue", deckboy::effects::colourHue01(0x808080) < 0.0);
    check("navy and sky blue are one hue",
          std::abs(deckboy::effects::colourHue01(0x000080) - deckboy::effects::colourHue01(0x8080ff)) < 1e-9);
    // Saved and loaded.
    deckboy::effects::CueEffect strobe;
    strobe.kind = deckboy::effects::CueEffectKind::Strobe;
    strobe.colour = 0xff2040;
    deckboy::effects::CueEffect edges;
    edges.kind = deckboy::effects::CueEffectKind::Edges;   // white: written as it always was
    deckboy::effects::CueEffect tinted = strobe;
    tinted.lfo[1].on = true;
    tinted.colour = 0x204080;
    const std::string saved = serializeCueEffects({strobe, edges, tinted});
    const auto loaded = parseCueEffects(saved);
    check("three effects come back", loaded.size() == 3, saved);
    if (loaded.size() == 3) {
      check("a strobe's colour comes back", loaded[0].colour == 0xff2040, hex(loaded[0].colour));
      check("a white edge line comes back white", loaded[1].colour == 0xffffff, hex(loaded[1].colour));
      check("a colour after an LFO comes back", loaded[2].colour == 0x204080 && loaded[2].lfo[1].on,
            hex(loaded[2].colour));
    }
    check("white is not written at all", serializeCueEffects({edges}).find("ffffff") == std::string::npos,
          serializeCueEffects({edges}));
    const auto old = parseCueEffects("strobe:1:0.5:0:0:0.1:0|edges:1:0.5:0:0:0:0");
    check("a show saved before the colour opens white", old.size() == 2 && old[0].colour == 0xffffff &&
          old[1].colour == 0xffffff);
    std::printf("\ncolour check: %s\n", failed ? (std::to_string(failed) + " FAILED").c_str() : "all pass");
    return failed ? 1 : 0;
  }

  // ---------------------------------------------------------------------------
  // runEffectDump — `--effect-dump <token[:amount[:a[:b]]]> <in.ppm> <out.ppm>`
  //
  // Apply one effect to one picture and write the result, with no window, no
  // decoder and no timing.
  //
  // Judging an effect from a screenshot of the running app does not work: the
  // capture lands on whatever frame the seek happened to reach, so a baseline
  // and a treated shot differ everywhere before the effect has done anything,
  // and the comparison says "changed" no matter what. This renders the effect
  // itself, deterministically, which is the only way to tell whether it looks
  // the way it is supposed to.
  //
  // `frame` sets the frame index for the effects that advance with time, and
  // `passes` runs the effect that many times, feeding the SAME picture round a
  // persistent feedback buffer. One pass is the default and is what every
  // effect but feedback wants; feedback needs at least two before there is
  // anything to see, because the first only fills the buffer.
  // ---------------------------------------------------------------------------
  // gpu: the same effect through engine/gpu_effects on a hidden window's
  // output renderer (Direct3D 11; SDL_GPU with DECKBOY_OUTPUT_RENDERER=gpu),
  // read back -- `--gpu-effect-dump`, which tools/check_gpu_effects.py
  // compares with this.
  static int runEffectDump(const std::string& spec, const std::string& inPath,
                           const std::string& outPath, int frameIndex,
                           int passes = 1, bool gpu = false) {
    // token:amount:paramA:paramB — everything after the token is optional.
    std::vector<std::string> parts;
    std::size_t start = 0;
    for (;;) {
      const std::size_t colon = spec.find(':', start);
      parts.push_back(spec.substr(start, colon == std::string::npos
                                           ? std::string::npos : colon - start));
      if (colon == std::string::npos) break;
      start = colon + 1;
    }
    deckboy::effects::CueEffect fx;
    fx.kind = deckboy::effects::cueEffectFromToken(parts[0]);
    if (fx.kind == deckboy::effects::CueEffectKind::None) {
      std::cerr << "effect-dump: unknown effect '" << parts[0] << "'. Known: ";
      for (int i = 1; i < static_cast<int>(deckboy::effects::CueEffectKind::Count); ++i) {
        if (i > 1) std::cerr << ", ";
        std::cerr << deckboy::effects::cueEffectToken(
          static_cast<deckboy::effects::CueEffectKind>(i));
      }
      std::cerr << '\n';
      return 2;
    }
    if (parts.size() > 1) fx.amount = static_cast<float>(std::atof(parts[1].c_str()));
    if (parts.size() > 2) fx.paramA = static_cast<float>(std::atof(parts[2].c_str()));
    if (parts.size() > 3) fx.paramB = static_cast<float>(std::atof(parts[3].c_str()));
    // Note the CLI spec is amount:a:b:c:d -- it is NOT the save format, which
    // carries bypassed between b and c. This is a dev flag, and a straight run
    // of the four parameters is what someone typing it expects.
    if (parts.size() > 4) fx.paramC = static_cast<float>(std::atof(parts[4].c_str()));
    if (parts.size() > 5) fx.paramD = static_cast<float>(std::atof(parts[5].c_str()));
    // A seventh field is the effect's colour, as hex: strobe:1:0:0:0.4:0:ff2040.
    if (parts.size() > 6 && !parts[6].empty()) {
      fx.colour = static_cast<std::uint32_t>(std::strtoul(parts[6].c_str(), nullptr, 16)) & 0xFFFFFF;
    }
    // Then the fifth and sixth sliders: strobe:1:0:0:0.4:0:ff2040:0.5:0.2
    // (an empty colour field leaves it white).
    if (parts.size() > 7) fx.paramE = static_cast<float>(std::atof(parts[7].c_str()));
    if (parts.size() > 8) fx.paramF = static_cast<float>(std::atof(parts[8].c_str()));
    // Then the choices: melt:1:0.5:0.35:0.6:0.04::0.6:0:2 drips sideways.
    if (parts.size() > 9) fx.choiceA = std::max(0, std::atoi(parts[9].c_str()));
    if (parts.size() > 10) fx.choiceB = std::max(0, std::atoi(parts[10].c_str()));

    std::ifstream in(inPath, std::ios::binary);
    if (!in) {
      std::cerr << "effect-dump: cannot read " << inPath << '\n';
      return 1;
    }
    std::string magic;
    int w = 0, h = 0, maxval = 0;
    in >> magic >> w >> h >> maxval;
    if (magic != "P6" || w <= 0 || h <= 0 || maxval != 255) {
      std::cerr << "effect-dump: " << inPath << " is not a binary 8-bit PPM\n";
      return 1;
    }
    in.get();   // the single whitespace byte before the raster
    const std::size_t count = static_cast<std::size_t>(w) * h;
    std::vector<std::uint8_t> rgb(count * 3);
    in.read(reinterpret_cast<char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
    if (in.gcount() != static_cast<std::streamsize>(rgb.size())) {
      std::cerr << "effect-dump: " << inPath << " is short\n";
      return 1;
    }
    // The effects work on the decoder's own layout, which is RGBA: byte 0 is
    // red. Feeding them anything else would render a picture that is correct
    // in shape and wrong in colour, which is worse than failing.
    std::vector<std::uint8_t> pixels(count * 4, 255);
    for (std::size_t i = 0; i < count; ++i) {
      pixels[i * 4 + 0] = rgb[i * 3 + 0];
      pixels[i * 4 + 1] = rgb[i * 3 + 1];
      pixels[i * 4 + 2] = rgb[i * 3 + 2];
    }

    // Lives across the passes, exactly as the app's per-deck buffer lives
    // across frames.
    // One scratch slot per effect in the chain, exactly as the app gives it.
    std::vector<std::vector<std::uint8_t>> effectState(1);
    double ms = 0.0;
    const int passCount = gpu ? 0 : std::max(1, passes);
    if (gpu) {
      if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::cerr << "gpu-effect-dump: no video: " << SDL_GetError() << '\n';
        return 1;
      }
      SDL_Window* window = SDL_CreateWindow("gpu-effect-dump", 64, 64, SDL_WINDOW_HIDDEN);
      SDL_Renderer* renderer = nullptr;
      if (window) {
        const char* forced = std::getenv("DECKBOY_OUTPUT_RENDERER");
        renderer = (forced && *forced) ? SDL_CreateRenderer(window, forced) : deckboyCreateRenderer(window);
      }
      if (!renderer) {
        std::cerr << "gpu-effect-dump: no renderer: " << SDL_GetError() << std::endl;
      }
      deckboy::gpu::GpuEffects* g = renderer ? deckboy::gpu::createGpuEffects(renderer) : nullptr;
      if (!g) {
        std::cerr << "gpu-effect-dump: no GPU effects on this renderer\n";
        return 3;
      }
      if (!deckboy::gpu::gpuEffectsSupportStack({fx})) {
        std::cerr << "gpu-effect-dump: " << deckboy::effects::cueEffectToken(fx.kind) << " has no GPU version\n";
        return 4;
      }
      deckboy::effects::CueEffectContext ctx;
      ctx.width = w;
      ctx.height = h;
      ctx.frameIndex = static_cast<std::uint64_t>(std::max(0, frameIndex));
      if (const char* scale = std::getenv("DECKBOY_FX_PIXEL_SCALE"); scale && *scale) {
        ctx.pixelScale = std::clamp(std::atof(scale), 0.05, 1.0);
      }
      // [passes]: frames one after another from the same picture, the effect's
      // state carried (an effect that remembers, Mega Ripple's water), as the
      // CPU dump's passes are; the last frame is the one read back.
      ctx.effectState = &effectState;
      const auto began = std::chrono::steady_clock::now();
      SDL_Texture* result = nullptr;
      for (int pass = 0; pass < std::max(1, passes); ++pass) {
        ctx.frameIndex = static_cast<std::uint64_t>(std::max(0, frameIndex) + pass);
        result = deckboy::gpu::runGpuEffects(g, 0, pixels.data(), w, h, {fx}, ctx);
        if (!result) break;
      }
      int rw = 0, rh = 0;
      std::vector<std::uint8_t> back;
      const bool read = result && deckboy::gpu::readGpuEffectsResult(g, 0, back, rw, rh);
      ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
      if (!read || rw != w || rh != h) {
        std::cerr << "gpu-effect-dump: the GPU run failed\n";
        return 5;
      }
      // DECKBOY_GPU_EFFECT_REPEAT=<n>: run it n more times and say the
      // fastest and the middle, each including the upload and the read back,
      // so one effect can be compared with another at the same size.
      if (const char* repeat = std::getenv("DECKBOY_GPU_EFFECT_REPEAT"); repeat && std::atoi(repeat) > 0) {
        std::vector<double> times;
        std::vector<std::uint8_t> again;
        for (int i = 0; i < std::atoi(repeat); ++i) {
          const auto t0 = std::chrono::steady_clock::now();
          deckboy::gpu::runGpuEffects(g, 0, pixels.data(), w, h, {fx}, ctx);
          int aw = 0, ah = 0;
          deckboy::gpu::readGpuEffectsResult(g, 0, again, aw, ah);
          times.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        }
        std::sort(times.begin(), times.end());
        std::cout << "gpu-effect-dump: " << w << "x" << h << " best " << times.front() << " ms, median "
                  << times[times.size() / 2] << " ms (with upload and read back)\n";
      }
      pixels.swap(back);
      std::cout << "gpu-effect-dump: on " << deckboy::gpu::gpuEffectsBackend(g) << '\n';
      deckboy::gpu::destroyGpuEffects(g);
      SDL_DestroyRenderer(renderer);
      SDL_DestroyWindow(window);
    }
    // Every pass starts from the SAME picture, as every frame of a still cue
    // does in the app; only the effect's own state carries over.
    const std::vector<std::uint8_t> input = passCount > 1 ? pixels : std::vector<std::uint8_t>{};
    for (int pass = 0; pass < passCount; ++pass) {
      if (pass > 0) pixels = input;
      deckboy::effects::CueEffectContext ctx;
      ctx.width = w;
      ctx.height = h;
      ctx.frameIndex = static_cast<std::uint64_t>(std::max(0, frameIndex) + pass);
      // A reduced copy, as a layer's effects get one (check_fx_scale.py).
      if (const char* scale = std::getenv("DECKBOY_FX_PIXEL_SCALE"); scale && *scale) {
        ctx.pixelScale = std::clamp(std::atof(scale), 0.05, 1.0);
      }
      ctx.effectState = &effectState;
      const auto began = std::chrono::steady_clock::now();
      deckboy::effects::applyCueEffectStack(pixels, {fx}, ctx);
      ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - began).count();
    }

    std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
    if (!out) {
      std::cerr << "effect-dump: cannot write " << outPath << '\n';
      return 1;
    }
    out << "P6\n" << w << ' ' << h << "\n255\n";
    // Transparency over a checkerboard, as an editor shows it: PPM has no
    // alpha, and without this a key (luma key) dumped as the picture it was
    // given. Everything that leaves alpha at 255 is written exactly as before.
    for (std::size_t i = 0; i < count; ++i) {
      const int alpha = pixels[i * 4 + 3];
      const int px = static_cast<int>(i % static_cast<std::size_t>(w));
      const int py = static_cast<int>(i / static_cast<std::size_t>(w));
      const int check = (((px / 16) + (py / 16)) & 1) ? 160 : 96;
      for (int c = 0; c < 3; ++c) {
        out.put(static_cast<char>((pixels[i * 4 + c] * alpha + check * (255 - alpha) + 127) / 255));
      }
    }
    std::cout << "effect-dump: " << deckboy::effects::cueEffectToken(fx.kind)
              << " amount=" << fx.amount << " a=" << fx.paramA << " b=" << fx.paramB
              << " on " << w << "x" << h << " took " << ms << "ms -> " << outPath << '\n';
    return 0;
  }

  // ---------------------------------------------------------------------------
  // runTransitionDump — `--transition-dump <style> <out.ppm> <in.ppm> <dst.ppm>
  //                      [progress] [seconds]`
  //
  // One frame of one transition, composited, with no window and no decoder.
  //
  // The CPU-built transitions (portal, shatter, clouds, ghastly) produce the
  // OUTGOING layer as RGBA with alpha in it, and the incoming cue is already on
  // the output underneath. So a dump of the layer on its own is not what
  // anybody needs to look at: the interesting picture is the composite, and the
  // one property that matters most is only checkable on the composite --
  //
  //   AT progress=1 THE RESULT MUST BE THE INCOMING PICTURE, EXACTLY.
  //
  // A transition that ends holding a shard, a wisp or one stubborn pixel of the
  // old cue is a transition that has to be cut out of a show, and it is
  // invisible in a screenshot of the running app because the capture lands on
  // whatever frame the seek reached. Here it is arithmetic: composite at
  // progress=1 and compare to the incoming file.
  //
  // So this writes the composite, and prints the numbers a script needs to
  // judge it: how much of the outgoing layer is still opaque, and how far the
  // composite is from each of the two inputs.
  // ---------------------------------------------------------------------------
  static int runTransitionDump(const std::string& styleToken,
                              const std::string& outgoingPath,
                              const std::string& incomingPath,
                              const std::string& dstPath,
                              double progress, double seconds, bool gpu = false) {
    bool recognised = false;
    const TransitionStyle style =
      deckboy::core::utils::parseTransitionStyleToken(styleToken, &recognised);
    if (!recognised) {
      std::cerr << "transition-dump: unknown style '" << styleToken << "'. Known: ";
      for (int i = 0; i < static_cast<int>(TransitionStyle::Count); ++i) {
        if (i) std::cerr << ", ";
        std::cerr << deckboy::core::utils::transitionStyleToken(
          static_cast<TransitionStyle>(i));
      }
      std::cerr << '\n';
      return 2;
    }

    auto readPpm = [](const std::string& path, int& w, int& h,
                      std::vector<std::uint8_t>& rgb) -> bool {
      std::ifstream in(path, std::ios::binary);
      if (!in) {
        std::cerr << "transition-dump: cannot read " << path << '\n';
        return false;
      }
      std::string magic;
      int maxval = 0;
      in >> magic >> w >> h >> maxval;
      if (magic != "P6" || w <= 0 || h <= 0 || maxval != 255) {
        std::cerr << "transition-dump: " << path
                  << " is not a binary 8-bit PPM\n";
        return false;
      }
      in.get();
      rgb.resize(static_cast<std::size_t>(w) * h * 3u);
      in.read(reinterpret_cast<char*>(rgb.data()),
              static_cast<std::streamsize>(rgb.size()));
      if (in.gcount() != static_cast<std::streamsize>(rgb.size())) {
        std::cerr << "transition-dump: " << path << " is short\n";
        return false;
      }
      return true;
    };

    int ow = 0, oh = 0, iw = 0, ih = 0;
    std::vector<std::uint8_t> outRgb, inRgb;
    if (!readPpm(outgoingPath, ow, oh, outRgb)) return 1;
    if (!readPpm(incomingPath, iw, ih, inRgb)) return 1;
    if (ow != iw || oh != ih) {
      std::cerr << "transition-dump: the two pictures are different sizes ("
                << ow << "x" << oh << " and " << iw << "x" << ih << ")\n";
      return 1;
    }

    const std::size_t count = static_cast<std::size_t>(ow) * oh;
    DecodedFrame outgoing;
    outgoing.width = ow;
    outgoing.height = oh;
    outgoing.format = FramePixelFormat::RGBA32;
    outgoing.index = 0;
    outgoing.pixels.assign(count * 4u, 255);
    for (std::size_t i = 0; i < count; ++i) {
      outgoing.pixels[i * 4 + 0] = outRgb[i * 3 + 0];
      outgoing.pixels[i * 4 + 1] = outRgb[i * 3 + 1];
      outgoing.pixels[i * 4 + 2] = outRgb[i * 3 + 2];
    }

    std::vector<std::uint8_t> layer;
    const std::uint64_t seed = 0;         // fixed: a dump has to repeat exactly
    const double elapsed = progress * seconds;
    const auto build = [&]() -> bool {
      switch (style) {
        case TransitionStyle::Portal:
          MediaEngine::buildPortalTransition(outgoing, layer, progress, elapsed, seed);
          return true;
        case TransitionStyle::Shatter:
          MediaEngine::buildShatterTransition(outgoing, layer, progress, elapsed, seed);
          return true;
        case TransitionStyle::Clouds:
          MediaEngine::buildCloudsTransition(outgoing, layer, progress, elapsed, seed);
          return true;
        case TransitionStyle::Ghastly:
          MediaEngine::buildGhastlyTransition(outgoing, layer, progress, elapsed, seed);
          return true;
        default:
          return false;
      }
    };
    // gpu: the same frame through the GPU kernel, read back. The small inputs
    // come from the same code (MediaEngine::planGpuTransition).
    SDL_Window* gpuWindow = nullptr;
    SDL_Renderer* gpuRenderer = nullptr;
    deckboy::gpu::GpuEffects* g = nullptr;
    if (gpu) {
      if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::cerr << "gpu-transition-dump: no video: " << SDL_GetError() << '\n';
        return 1;
      }
      gpuWindow = SDL_CreateWindow("gpu-transition-dump", 64, 64, SDL_WINDOW_HIDDEN);
      if (gpuWindow) {
        const char* forced = std::getenv("DECKBOY_OUTPUT_RENDERER");
        gpuRenderer = (forced && *forced) ? SDL_CreateRenderer(gpuWindow, forced) : deckboyCreateRenderer(gpuWindow);
      }
      g = gpuRenderer ? deckboy::gpu::createGpuEffects(gpuRenderer) : nullptr;
      if (!g) {
        std::cerr << "gpu-transition-dump: no GPU effects on this renderer\n";
        return 3;
      }
    }
    const auto gpuBuild = [&]() -> bool {
      deckboy::gpu::TransitionPlan plan;
      if (!MediaEngine::planGpuTransition(style, ow, oh, progress, elapsed, seed, plan)) return false;
      deckboy::gpu::TransitionSource source;
      source.rgba = outgoing.pixels.data();
      source.stamp = 1;   // the same picture on every run
      if (!deckboy::gpu::runGpuTransition(g, 0, source, plan)) return false;
      int rw = 0, rh = 0;
      return deckboy::gpu::readGpuEffectsResult(g, 0, layer, rw, rh) && rw == ow && rh == oh;
    };
    const auto run = [&]() { return gpu ? gpuBuild() : build(); };
    if (gpu && !gpuBuild()) {
      std::cerr << "gpu-transition-dump: the GPU run failed (or "
                << deckboy::core::utils::transitionStyleToken(style) << " has no GPU version)\n";
      return 5;
    }
    if (gpu) std::cout << "gpu-transition-dump: on " << deckboy::gpu::gpuEffectsBackend(g) << '\n';
    if (!gpu && !build()) {
      std::cerr << "transition-dump: "
                << deckboy::core::utils::transitionStyleToken(style)
                << " is drawn by the renderer rather than built on the CPU, so"
                   " there is nothing to dump. Dumpable: portal, shatter,"
                   " clouds, ghastly\n";
      return 2;
    }
    // DECKBOY_TRANSITION_BENCH=<n>: build the frame n more times and print the
    // median. A builder runs once per output frame while a transition is on
    // air, so it has to fit inside one frame with the rest of the composite;
    // this times the builder alone, on the picture given.
    if (const char* benchEnv = std::getenv("DECKBOY_TRANSITION_BENCH")) {
      const int runs = std::clamp(std::atoi(benchEnv), 1, 500);
      std::vector<double> ms;
      for (int i = 0; i < runs; ++i) {
        const auto t0 = std::chrono::steady_clock::now();
        run();
        ms.push_back(std::chrono::duration<double, std::milli>(
          std::chrono::steady_clock::now() - t0).count());
      }
      std::sort(ms.begin(), ms.end());
      std::printf("transition-bench: %s %dx%d p=%.2f median %.2f ms, min %.2f, max %.2f (%d runs)\n",
                  deckboy::core::utils::transitionStyleToken(style).c_str(), ow, oh,
                  progress, ms[ms.size() / 2], ms.front(), ms.back(), runs);
    }
    if (g) {
      deckboy::gpu::destroyGpuEffects(g);
      SDL_DestroyRenderer(gpuRenderer);
      SDL_DestroyWindow(gpuWindow);
    }
    if (layer.size() < count * 4u) {
      std::cerr << "transition-dump: the builder produced nothing (the frame"
                   " would have dissolved instead)\n";
      return 1;
    }

    // SOURCE-OVER, the same blend SDL_BLENDMODE_BLEND does on the output.
    std::vector<std::uint8_t> composite(count * 3u);
    double alphaSum = 0.0;
    std::size_t opaque = 0;
    std::size_t clear = 0;
    // THE WORST PIXEL, not just the average. A handful of stubborn pixels at
    // full alpha is an island of the old cue and averages away to nothing; the
    // maximum is what says whether anything is actually left.
    int maxAlpha = 0;
    for (std::size_t i = 0; i < count; ++i) {
      const double a = layer[i * 4 + 3] / 255.0;
      alphaSum += a;
      if (layer[i * 4 + 3] == 255) ++opaque;
      if (layer[i * 4 + 3] == 0) ++clear;
      if (layer[i * 4 + 3] > maxAlpha) maxAlpha = layer[i * 4 + 3];
      for (int c = 0; c < 3; ++c) {
        const double over = layer[i * 4 + c];
        const double under = inRgb[i * 3 + c];
        composite[i * 3 + c] = static_cast<std::uint8_t>(
          std::clamp(over * a + under * (1.0 - a) + 0.5, 0.0, 255.0));
      }
    }

    std::ofstream dst(dstPath, std::ios::binary | std::ios::trunc);
    if (!dst) {
      std::cerr << "transition-dump: cannot write " << dstPath << '\n';
      return 1;
    }
    dst << "P6\n" << ow << ' ' << oh << "\n255\n";
    dst.write(reinterpret_cast<const char*>(composite.data()),
              static_cast<std::streamsize>(composite.size()));

    // How far the composite is from each input, as a mean absolute difference
    // per channel. At progress=0 it should be on the outgoing picture; at
    // progress=1, on the incoming one.
    auto meanDiff = [&](const std::vector<std::uint8_t>& other) {
      double sum = 0.0;
      for (std::size_t i = 0; i < composite.size(); ++i) {
        sum += std::abs(static_cast<int>(composite[i]) - static_cast<int>(other[i]));
      }
      return sum / static_cast<double>(composite.size());
    };

    std::cout << "transition-dump: " << deckboy::core::utils::transitionStyleToken(style)
              << " p=" << progress
              << " on " << ow << "x" << oh
              << "  meanAlpha=" << (alphaSum / static_cast<double>(count))
              << " maxAlpha=" << maxAlpha
              << " opaque=" << opaque << " clear=" << clear
              << " fromOutgoing=" << meanDiff(outRgb)
              << " fromIncoming=" << meanDiff(inRgb)
              << " -> " << dstPath << '\n';
    return 0;
  }

  // ---------------------------------------------------------------------------
  // runAudioFxCheck — `--audio-fx-check [token]`
  //
  // The audio equivalent of --effect-dump, and it exists for the same reason:
  // an effect that renders is not an effect that WORKS, and the only way to
  // tell them apart on a picture is to look at one. You cannot look at audio,
  // so this measures it instead.
  //
  // Per effect, over a deterministic test signal:
  //
  //   in/out RMS      -- did it do anything at all? An effect that leaves the
  //                      level and the spectrum untouched is a control that
  //                      does nothing, which is this codebase's signature bug.
  //   peak            -- did it blow up? A resonant filter or a delay with too
  //                      much feedback can add 20dB, and the limiter after it
  //                      should never be the only thing standing between an
  //                      effect and a damaged PA.
  //   low/high split  -- the point of a filter is WHICH end it removed. RMS
  //                      alone cannot tell a high pass from a low pass, and
  //                      the two were one keystroke apart when they were
  //                      written.
  //   tail            -- silence pushed through afterwards. A delay and a
  //                      reverb must ring; everything else must go quiet, and
  //                      an effect that keeps making noise after the signal
  //                      has stopped is feeding back.
  //   finite          -- no NaN and no infinity ever reaches the device. One
  //                      denormal spiral in a feedback path is a burst of full
  //                      scale into somebody's room.
  //
  // Deliberately not a pass/fail on the numbers themselves except for the two
  // that ARE faults on any setting (non-finite output, and a peak over the
  // ceiling). The rest is a table to read, like the contact sheet.
  // ---------------------------------------------------------------------------
  static int runAudioFxCheck(const std::string& only, int rate = 48000) {
    namespace afx = deckboy::audiofx;
    constexpr double kPi = 3.141592653589793;
    // THE RATE IS AN ARGUMENT. An effect chain that has been made rate-aware
    // is unproven until it has actually been run at another rate, and the
    // assertion is not that any measurement takes a particular value -- it is
    // that the SAME measurements come out when the rate changes, because an
    // effect that is correctly rate-aware sounds the same at any rate.
    const int kRate = rate > 0 ? rate : 48000;
    const int kFrames = kRate;                // one second
    const int kTailFrames = kRate / 2;        // and half a second of silence

    // A signal with both ends of the spectrum in it, so a filter has something
    // to remove either way: a 120Hz tone, a 6kHz tone, and a burst of noise in
    // the middle so the dynamics have a transient to catch.
    auto makeSignal = [&]() {
      std::vector<double> s(static_cast<std::size_t>(kFrames) * 2, 0.0);
      std::uint32_t rng = 22222u;
      for (int f = 0; f < kFrames; ++f) {
        const double t = static_cast<double>(f) / kRate;
        rng = rng * 1664525u + 1013904223u;
        const double noise = (static_cast<double>(rng >> 8) / 8388608.0 - 1.0);
        // SPEECH-SHAPED, not a continuous tone. Three bursts with real gaps
        // between them: a gate has nothing to close on if the signal never
        // stops, and the first version of this signal ran a 120Hz tone from
        // end to end -- so the gate correctly never moved and the check called
        // it broken. Any test whose signal cannot exercise the thing it is
        // measuring will report the measurement, not the truth.
        // 330ms of speech, 150ms of pause, three times over. The pause has to
        // be the length of a REAL one: a gate's release is a couple of hundred
        // milliseconds by design -- long enough not to chop the ends off words
        // -- so measuring it against 70ms gaps reports a gate that barely
        // closes, and the fault is in the gaps.
        const double phase = std::fmod(t, 0.48) / 0.48;
        // RAMPED, not switched. A hard step is an impulse, every filter here
        // rings on one, and the ring lands in the gap -- which made the noise
        // floor of a high pass read 29dB ABOVE the source it was filtering.
        // That was the test signal clicking, not the filter misbehaving. Real
        // speech does not start and stop in one sample either.
        const double ramp = 0.04;      // ~19ms in and out
        double envelope = 0.002;
        if (phase < 0.69) {
          const double edge = std::min(phase, 0.69 - phase);
          const double open = edge >= ramp ? 1.0
            : 0.5 - 0.5 * std::cos(kPi * (edge / ramp));
          envelope = 0.002 + 0.998 * open;
        }
        const double v = envelope * (8000.0 * std::sin(2.0 * kPi * 120.0 * t)
                                   + 5000.0 * std::sin(2.0 * kPi * 6000.0 * t)
                                   + 9000.0 * noise * (phase < 0.05 ? 1.0 : 0.15));
        s[static_cast<std::size_t>(f) * 2] = v;
        // The right channel is deliberately NOT the left: width, ping-pong
        // delay and binaural all do nothing measurable on a mono-in-stereo
        // signal, and reporting "no change" for them would be a lie about the
        // effect rather than about the test.
        s[static_cast<std::size_t>(f) * 2 + 1] =
          v * 0.6 + envelope * 3000.0 * std::sin(2.0 * kPi * 300.0 * t);
      }
      return s;
    };

    // Energy above and below 1kHz, by the crudest one-pole split that can tell
    // them apart. This is a measuring tool, not a signal path, so a proper
    // filter bank would be precision nobody reads.
    auto bandRms = [kRate](const std::vector<double>& s, bool high) {
      const double coeff = std::exp(-2.0 * kPi * 1000.0 / kRate);
      double low = 0.0, sum = 0.0;
      const std::size_t frames = s.size() / 2;
      for (std::size_t f = 0; f < frames; ++f) {
        const double x = s[f * 2];
        low = x * (1.0 - coeff) + low * coeff;
        const double v = high ? (x - low) : low;
        sum += v * v;
      }
      return frames ? std::sqrt(sum / static_cast<double>(frames)) : 0.0;
    };
    auto rmsOf = [](const std::vector<double>& s) {
      double sum = 0.0;
      for (double v : s) sum += v * v;
      return s.empty() ? 0.0 : std::sqrt(sum / static_cast<double>(s.size()));
    };
    auto peakOf = [](const std::vector<double>& s) {
      double peak = 0.0;
      for (double v : s) peak = std::max(peak, std::fabs(v));
      return peak;
    };
    auto dbOf = [](double a, double b) {
      if (a <= 1e-9 || b <= 1e-9) return 0.0;
      return 20.0 * std::log10(a / b);
    };

    // WHICH FRAMES ARE THE QUIET ONES, decided from the dry signal and reused
    // for the wet, so both are measured over the same stretch of time.
    //
    // A GATE CANNOT BE SEEN IN THE RMS. Its entire job is to change what
    // happens in the GAPS, and the gaps are some 50dB down: shutting them
    // completely moves the overall RMS by a few millionths, which rounds to
    // "this effect does nothing". The first version of this check reported
    // exactly that, and it was a statement about the measurement rather than
    // about the gate.
    auto quietFrames = [](const std::vector<double>& s) {
      const std::size_t frames = s.size() / 2;
      std::vector<double> mags(frames, 0.0);
      for (std::size_t f = 0; f < frames; ++f) {
        mags[f] = std::max(std::fabs(s[f * 2]), std::fabs(s[f * 2 + 1]));
      }
      std::vector<double> sorted = mags;
      std::sort(sorted.begin(), sorted.end());
      const double median = sorted.empty() ? 0.0 : sorted[sorted.size() / 2];
      std::vector<std::size_t> quiet;
      for (std::size_t f = 0; f < frames; ++f) {
        if (mags[f] < median * 0.1) {
          quiet.push_back(f);
        }
      }
      return quiet;
    };
    auto floorRms = [](const std::vector<double>& s,
                       const std::vector<std::size_t>& quiet) {
      if (quiet.empty()) return 0.0;
      double sum = 0.0;
      for (std::size_t f : quiet) {
        sum += s[f * 2] * s[f * 2] + s[f * 2 + 1] * s[f * 2 + 1];
      }
      return std::sqrt(sum / static_cast<double>(quiet.size() * 2));
    };

    const std::vector<double> dry = makeSignal();
    const std::vector<std::size_t> quiet = quietFrames(dry);
    const double dryFloor = floorRms(dry, quiet);
    const double dryRms = rmsOf(dry);
    const double dryLow = bandRms(dry, false);
    const double dryHigh = bandRms(dry, true);

    std::cout << "audio-fx-check: " << kFrames << " frames @ " << kRate
              << "Hz, dry rms=" << std::fixed << std::setprecision(0) << dryRms
              << " peak=" << peakOf(dry) << "\n";
    std::cout << "  effect      rms        peak      low      high    floor"
                 "     tail   verdict\n";

    int failures = 0;
    for (int k = 1; k < static_cast<int>(afx::AudioEffectKind::Count); ++k) {
      const auto kind = static_cast<afx::AudioEffectKind>(k);
      const std::string token = afx::audioEffectToken(kind);
      if (!only.empty() && token != only) {
        continue;
      }
      if (kind == afx::AudioEffectKind::Plugin) {
        // A PLUGIN SLOT IS A HOLE, and this harness has nothing to put in it:
        // the chain here runs with no host, which is exactly the condition
        // under which a plugin slot is SUPPOSED to pass the audio through
        // untouched. Measuring it would report "no audible change" as a fault
        // when it is the specified behaviour. Its own check is
        // --plugin-chain-check, which runs a real plugin.
        std::cout << "  plugin      -- see --plugin-chain-check (needs a real "
                     "plugin and a host)\n";
        continue;
      }
      // WHAT THE EFFECT ARRIVES SET TO, which is what an operator who adds one
      // during a show actually gets. Testing the struct's neutral defaults
      // instead would report a flat tilt and a 1:1 compressor as broken, which
      // is true of those numbers and false of the feature.
      afx::AudioEffect fx = afx::audioEffectDefaults(kind);

      // AN EQ BAND ARRIVES FLAT, and that is correct: every desk hands you a
      // new band doing nothing, and one that arrived boosting would damage
      // the first cue it was dropped onto. Measuring it where it arrives
      // would therefore report a working band as dead.
      //
      // So it is probed with the gain dialled up instead of being exempted.
      // The check still demands an audible change -- it just asks the
      // question at a setting where the answer is supposed to be yes. The
      // flat arrival is asserted separately, immediately below, so both
      // halves are actually tested rather than one being assumed.
      if (kind == afx::AudioEffectKind::Eq) {
        {
          // Flat on arrival, proven rather than trusted.
          afx::AudioEffect flat = afx::audioEffectDefaults(kind);
          afx::AudioEffectState flatState;
          std::vector<double> probe(2048 * 2, 0.0);
          for (std::size_t i = 0; i < probe.size() / 2; ++i) {
            const double v = std::sin(static_cast<double>(i) * 0.05) * 8000.0;
            probe[i * 2] = v;
            probe[i * 2 + 1] = v;
          }
          const std::vector<double> before = probe;
          afx::applyAudioEffectStack(probe, {flat}, flatState, {});
          double worst = 0.0;
          for (std::size_t i = 0; i < probe.size(); ++i) {
            worst = std::max(worst, std::fabs(probe[i] - before[i]));
          }
          // A biquad at unity is not bit-exact -- it is a ratio of computed
          // coefficients -- so the tolerance is "inaudible", not "identical".
          if (worst > 1.0) {
            std::cout << "  eq          FAIL not flat on arrival: moved a "
                      << "sample by " << worst << "\n";
            ++failures;
          }
        }
        fx.paramB = 0.92f;   // a firm lift, so the measurement has something to see
      }

      afx::AudioEffectState state;

      // A CUE FOR THE FIVE THAT NEED ONE.
      //
      // Picture, Placement, Seam, Frame lock and Suspend read a context the
      // deck supplies, and with a default one they correctly do nothing: no
      // picture to follow, centred and full-size geometry, no known duration,
      // no video clock, not held. Measuring them against that would report
      // five working effects as dead. So the check invents a cue -- a picture
      // that changes, a PIP moving across the output, a known length, a real
      // frame rate -- and drives them through it.
      auto contextAt = [&](double t, double total) {
        afx::AudioEffectContext c;
        c.sampleRate = static_cast<double>(kRate);
        c.hasPicture = true;
        // A picture that goes dark and comes back, with a cut in the middle of
        // it so there is something for `motion` to be.
        c.luma = static_cast<float>(0.5 + 0.45 * std::sin(2.0 * kPi * 0.7 * t));
        c.motion = static_cast<float>(std::fabs(std::sin(2.0 * kPi * 0.7 * t)) > 0.98
                                        ? 1.0 : 0.05);
        // A PIP crossing the output left to right and shrinking as it goes.
        c.centerX = static_cast<float>(std::clamp(t / std::max(total, 1e-6), 0.0, 1.0));
        c.centerY = 0.5f;
        c.coverage = static_cast<float>(std::clamp(
          1.0 - 0.75 * (t / std::max(total, 1e-6)), 0.05, 1.0));
        c.position = t;
        c.duration = total;
        c.framePeriod = 1.0 / 23.976;   // deliberately not a musical value
        c.held = false;
        // The finished picture: as if a picture effect inverted it, so Ouroboros
        // has something different from the decoded frame to follow.
        c.hasPostPicture = true;
        c.postLuma = 1.0f - c.luma;
        c.postMotion = c.motion;
        return c;
      };

      // IN CHUNKS, the way the engine calls it. A single call with one context
      // would hold the picture still for the whole second and hide every bug
      // that only appears when the context MOVES -- which for four of these
      // five is the entire point of them.
      std::vector<double> wet = dry;
      const std::size_t chunk = 512;
      const double totalSeconds =
        static_cast<double>(kFrames + kTailFrames) / kRate;
      for (std::size_t at = 0; at < wet.size() / 2; at += chunk) {
        const std::size_t take = std::min(chunk, wet.size() / 2 - at);
        std::vector<double> slice(wet.begin() + static_cast<std::ptrdiff_t>(at * 2),
                                  wet.begin() + static_cast<std::ptrdiff_t>((at + take) * 2));
        afx::applyAudioEffectStack(
          slice, {fx}, state,
          contextAt(static_cast<double>(at) / kRate, totalSeconds));
        std::copy(slice.begin(), slice.end(),
                  wet.begin() + static_cast<std::ptrdiff_t>(at * 2));
      }

      // The tail: silence through the SAME state, so a delay line that is
      // still holding something has somewhere to put it. Suspend is HELD here,
      // because a tail is exactly the moment it exists for -- and it is the
      // one effect for which "still sounding after the input stopped" is the
      // feature rather than the fault.
      std::vector<double> tail(static_cast<std::size_t>(kTailFrames) * 2, 0.0);
      for (std::size_t at = 0; at < tail.size() / 2; at += chunk) {
        const std::size_t take = std::min(chunk, tail.size() / 2 - at);
        std::vector<double> slice(tail.begin() + static_cast<std::ptrdiff_t>(at * 2),
                                  tail.begin() + static_cast<std::ptrdiff_t>((at + take) * 2));
        afx::AudioEffectContext c =
          contextAt(static_cast<double>(kFrames + at) / kRate, totalSeconds);
        c.held = (kind == afx::AudioEffectKind::Suspend);
        afx::applyAudioEffectStack(slice, {fx}, state, c);
        std::copy(slice.begin(), slice.end(),
                  tail.begin() + static_cast<std::ptrdiff_t>(at * 2));
      }

      bool finite = true;
      for (double v : wet) if (!std::isfinite(v)) { finite = false; break; }
      if (finite) {
        for (double v : tail) if (!std::isfinite(v)) { finite = false; break; }
      }

      const double wetRms = rmsOf(wet);
      const double wetPeak = peakOf(wet);
      // THE SECOND HALF OF THE TAIL. Every filter here is still holding the
      // last sample the moment the input stops, and its natural decay is a
      // few milliseconds of perfectly correct output -- measuring the peak
      // over the whole tail called each of them a runaway. What "still
      // sounding" means is still sounding a quarter of a second later.
      const std::vector<double> lateTail(
        tail.begin() + static_cast<std::ptrdiff_t>(tail.size() / 2), tail.end());
      const double tailPeak = peakOf(lateTail);
      const double lowDb = dbOf(bandRms(wet, false), dryLow);
      const double highDb = dbOf(bandRms(wet, true), dryHigh);
      const double floorDb = dbOf(floorRms(wet, quiet), dryFloor);

      std::string verdict;
      // 32767 is full scale for the int16 the engine quantises to. An effect
      // that exceeds it is relying on the limiter to save it, which is not
      // what the limiter is there for.
      if (!finite) {
        verdict = "FAIL non-finite output";
        ++failures;
      } else if (wetPeak > 32767.0 * 4.0) {
        verdict = "FAIL runaway (>12dB over full scale)";
        ++failures;
      } else {
        // Which effects are SUPPOSED to still be making sound after the input
        // stops. For the first three it is a stored signal coming back; for
        // Suspend it is the entire feature, which is why the order of these
        // tests matters -- see below.
        //
        // Frame lock is deliberately NOT here. It holds a grain and replays
        // it, so once the input goes quiet it is replaying silence: no tail is
        // the correct answer, and listing it as a ringing effect made the
        // check demand a fault.
        // Scrub is here because its playhead sits up to two seconds behind
        // now: after the input stops it is still playing what came before.
        // The other bends are NOT -- their loudness meter follows the dry
        // signal down, so silence in is silence out, and that is tested.
        const bool rings = kind == afx::AudioEffectKind::Delay ||
                           kind == afx::AudioEffectKind::Reverb ||
                           kind == afx::AudioEffectKind::Seam ||
                           kind == afx::AudioEffectKind::Suspend ||
                           kind == afx::AudioEffectKind::Scrub;
        const bool tailed = tailPeak >= 1.0;
        const bool movedInline = std::fabs(dbOf(wetRms, dryRms)) >= 0.05 ||
                                 std::fabs(lowDb) >= 0.05 ||
                                 std::fabs(highDb) >= 0.05 ||
                                 std::fabs(floorDb) >= 0.05;
        if (rings && !tailed) {
          verdict = "FAIL no tail -- nothing was stored";
          ++failures;
        } else if (!rings && tailPeak > 32767.0 * 0.02) {
          verdict = "FAIL still sounding after the input stopped";
          ++failures;
        } else if (!movedInline && !tailed) {
          // NOTHING MOVED ANYWHERE, tail included. On an effect at the setting
          // it arrives at, that is one which is not connected to its own
          // parameters.
          //
          // The tail has to count, and Suspend is why. While the cue is
          // RUNNING it is inaudible by design -- it is only filling its ring
          // buffer -- so every inline measurement is correctly zero and the
          // first version of this check called the feature dead. What it does
          // is in the tail, which is the one place the old test never looked.
          verdict = "FAIL no audible change at the setting it arrives at";
          ++failures;
        } else if (kind == afx::AudioEffectKind::Suspend) {
          verdict = "ok (holds through the hold)";
        } else {
          verdict = rings ? "ok (rings)" : "ok";
        }
      }

      std::ostringstream row;
      row << "  " << std::left << std::setw(11) << token << std::right
          << std::fixed << std::setprecision(1)
          << std::setw(8) << dbOf(wetRms, dryRms) << "dB"
          << std::setw(10) << std::setprecision(0) << wetPeak
          << std::setprecision(1)
          << std::setw(8) << lowDb << std::setw(9) << highDb
          << std::setw(9) << floorDb
          << std::setw(9) << std::setprecision(0) << tailPeak
          << "   " << verdict;
      std::cout << row.str() << '\n';
    }

    // ── THE THREE THINGS A ROW CANNOT SEE ─────────────────────────────────
    if (only.empty() || only == "ouroboros" || only == "word") {
      auto loudSine = [&](std::size_t frames, double amp) {
        std::vector<double> v(frames * 2);
        for (std::size_t f = 0; f < frames; ++f) {
          const double s = amp * 32767.0 * std::sin(2.0 * kPi * 220.0 * f / kRate);
          v[f * 2] = s;
          v[f * 2 + 1] = s;
        }
        return v;
      };
      const std::size_t chunk = 2048;   // the engine's largest chunk

      // 1. THE LOOP, CLOSED. Ouroboros's output drives a model of a picture
      //    effect on an Audio LFO: the louder the bent sound, the brighter the
      //    picture. Twelve seconds at the strongest coupling. It must stay
      //    finite and inside the bend ceiling the whole way.
      {
        afx::AudioEffect fx = afx::audioEffectDefaults(afx::AudioEffectKind::Ouroboros);
        fx.paramA = 1.0f;
        afx::AudioEffectState state;
        double prevLuma = 0.5;
        double level = 0.0;
        bool finite = true;
        double peak = 0.0;
        for (int n = 0; n < static_cast<int>(12.0 * kRate / chunk); ++n) {
          std::vector<double> buf = loudSine(chunk, 0.6);
          afx::AudioEffectContext c;
        c.sampleRate = static_cast<double>(kRate);
          c.hasPicture = true;
          c.hasPostPicture = true;
          const double luma = std::clamp(0.5 + 0.5 * level, 0.0, 1.0);
          c.postLuma = static_cast<float>(luma);
          c.postMotion = static_cast<float>(std::clamp(std::fabs(luma - prevLuma) * 8.0, 0.0, 1.0));
          prevLuma = luma;
          c.position = static_cast<double>(n * chunk) / kRate;
          afx::applyAudioEffectStack(buf, {fx}, state, c);
          double e = 0.0;
          for (double v : buf) {
            if (!std::isfinite(v)) finite = false;
            peak = std::max(peak, std::fabs(v));
            e += (v / 32768.0) * (v / 32768.0);
          }
          level = std::min(1.0, 2.0 * std::sqrt(e / static_cast<double>(buf.size())));
        }
        const bool ok = finite && peak <= 32768.0 * 1.5;
        std::cout << "  loop: 12s closed at full coupling, peak "
                  << std::setprecision(0) << peak << (ok ? "   ok" : "   FAIL unstable")
                  << "\n";
        if (!ok) ++failures;
      }

      // 2. THE WATCHDOG. Drive the loop as hard as it goes -- a white, moving
      //    picture under a loud input -- and it has to open itself within a
      //    few seconds. A safety that never fires is a comment.
      {
        afx::AudioEffect fx = afx::audioEffectDefaults(afx::AudioEffectKind::Ouroboros);
        fx.paramA = 1.0f;
        fx.paramB = 1.0f;   // slowest leak: the hardest case to trip out of
        afx::AudioEffectState state;
        double trippedAt = -1.0;
        for (int n = 0; n < static_cast<int>(6.0 * kRate / chunk); ++n) {
          std::vector<double> buf = loudSine(chunk, 0.9);
          afx::AudioEffectContext c;
        c.sampleRate = static_cast<double>(kRate);
          c.hasPicture = true;
          c.hasPostPicture = true;
          c.postLuma = 1.0f;
          c.postMotion = 1.0f;
          c.position = static_cast<double>(n * chunk) / kRate;
          afx::applyAudioEffectStack(buf, {fx}, state, c);
          if (trippedAt < 0.0 && !state.slots.empty() &&
              state.slots[0].tripSeconds > 0.0) {
            trippedAt = c.position;
          }
        }
        const bool ok = trippedAt >= 0.0 && trippedAt <= 4.0;
        std::cout << "  watchdog: " << (trippedAt < 0.0 ? std::string("never tripped")
                                        : "tripped at " + std::to_string(trippedAt).substr(0, 4) + "s")
                  << (ok ? "   ok" : "   FAIL") << "\n";
        if (!ok) ++failures;
      }

      // 3. REHEARSAL EQUALS SHOW. Two fresh runs of a bend over the same
      //    moment must make the same noise, sample for sample.
      {
        const afx::AudioEffect fx = afx::audioEffectDefaults(afx::AudioEffectKind::Word);
        std::vector<double> first;
        for (int run = 0; run < 2; ++run) {
          afx::AudioEffectState state;
          std::vector<double> all;
          for (int n = 0; n < 24; ++n) {
            std::vector<double> buf = loudSine(chunk, 0.5);
            afx::AudioEffectContext c;
        c.sampleRate = static_cast<double>(kRate);
            c.position = 30.0 + static_cast<double>(n * chunk) / kRate;
            afx::applyAudioEffectStack(buf, {fx}, state, c);
            all.insert(all.end(), buf.begin(), buf.end());
          }
          if (run == 0) first = all;
          else {
            const bool same = all == first;
            std::cout << "  determinism: word, same moment twice"
                      << (same ? "   ok" : "   FAIL differs") << "\n";
            if (!same) ++failures;
          }
        }
      }
    }

    std::cout << "audio-fx-check: " << failures << " failures\n";
    return failures == 0 ? 0 : 1;
  }

  // ---------------------------------------------------------------------------
  // runTrackerPictureBench -- `--tracker-picture-bench <effect[,effect...]>
  // [channels] [WxH] [frames]`
  //
  // The music tracker's picture with the same chain of picture effects on every
  // channel: what a frame costs with none, on the processor, and on the card,
  // and how far the card's picture is from the processor's. The output's own
  // path throughout -- Engine::drawList, then rasterDrawList or runGpuSource.
  // ---------------------------------------------------------------------------
  static int runTrackerPictureBench(const std::string& chain, int channels, int w, int h, int frames) {
    using namespace deckboy::music;
    std::vector<deckboy::effects::CueEffect> stack;
    std::stringstream tokens(chain);
    for (std::string token; std::getline(tokens, token, ',');) {
      deckboy::effects::CueEffect fx;
      fx.kind = deckboy::effects::cueEffectFromToken(token);
      if (!musicPictureTakes(fx.kind)) {
        std::cerr << "tracker-picture-bench: no picture effect \"" << token << "\" for a channel\n";
        return 2;
      }
      deckboy::effects::applyCueEffectArrivalDefaults(fx);
      stack.push_back(fx);
    }
    channels = std::clamp(channels, 1, kMaxChannels);
    frames = std::clamp(frames, 5, 3600);
    // Two seconds of a clip at the size the tracker keeps them, moving, so no
    // two frames of the test are the same picture.
    auto picture = std::make_shared<Picture>();
    for (int f = 0; f < 60; ++f) {
      Picture::Frame frame;
      frame.t = f / 30.0;
      frame.w = 480;
      frame.h = 480;
      frame.rgba.resize(480u * 480u * 4u);
      for (int y = 0; y < 480; ++y) {
        for (int x = 0; x < 480; ++x) {
          std::uint8_t* p = &frame.rgba[(static_cast<std::size_t>(y) * 480u + static_cast<std::size_t>(x)) * 4u];
          p[0] = static_cast<std::uint8_t>((x + f * 3) & 255);
          p[1] = static_cast<std::uint8_t>((y * 2 + f) & 255);
          p[2] = static_cast<std::uint8_t>(((x ^ y) + f * 5) & 255);
          p[3] = 255;
        }
      }
      picture->frames.push_back(std::move(frame));
    }
    auto sound = std::make_shared<Sound>();
    sound->rate = 48000;
    sound->pcm.assign(48000u * 2u * 2u, 0.1f);
    Song song;
    Instrument inst;
    inst.name = "bench";
    inst.end = 2.0;
    song.instruments.push_back(inst);
    song.channels.assign(static_cast<std::size_t>(channels), Channel {});
    Pattern pattern;
    pattern.rows.assign(64, std::vector<Cell>(static_cast<std::size_t>(channels)));
    // A note every 16 rows (1.92 s at the default 125 BPM, speed 6), inside
    // the clip's two seconds, so a tile is up at every moment the bench draws.
    for (int r = 0; r < 64; r += 16) {
      for (Cell& c : pattern.rows[static_cast<std::size_t>(r)]) {
        c.note = 60;
        c.inst = 1;
      }
    }
    song.patterns.assign(1, pattern);
    song.order.assign(1, 0);
    const auto median = [](std::vector<double> t) {
      std::sort(t.begin(), t.end());
      return t.empty() ? 0.0 : t[t.size() / 2];
    };
    const auto lists = [&](bool effects) {
      for (Channel& c : song.channels) c.picture = effects ? stack : std::vector<deckboy::effects::CueEffect> {};
      Engine engine(48000);
      engine.adoptSong(song);
      engine.setMedia(1, {sound, picture});
      engine.play(Engine::Mode::Song);
      std::vector<float> out(1600u * 2u);
      std::vector<std::shared_ptr<const DrawList>> made;
      for (int f = 0; f < frames; ++f) {
        engine.render(out.data(), 1600);
        // The moment just rendered, as a player draws it. A fixed wrap
        // (fmod(f / 30, 1.9)) drew 0.0-0.07 s for the last of 58 to 60 frames,
        // before the first note sounds (0.1 s), and past ten seconds asked for
        // moments the engine had already forgotten (it keeps about a second):
        // either way the bench said "the song made no treated tile".
        made.push_back(std::make_shared<const DrawList>(engine.drawList((f + 1) * 1600.0 / 48000.0 - 0.05, w, h)));
      }
      return made;
    };
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u, 255);
    const auto onProcessor = [&](const std::vector<std::shared_ptr<const DrawList>>& made) {
      PictureMemory memory;
      std::vector<double> times;
      for (const auto& list : made) {
        const auto t0 = std::chrono::steady_clock::now();
        rasterDrawList(*list, pixels.data(), w * 4, &memory);
        times.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
      }
      return median(times);
    };
    const auto plain = lists(false), treated = lists(true);
    if (treated.empty() || treated.back()->tiles.empty() || !treated.back()->tiles[0].effects || !treated.back()->tiles[0].picture) {
      std::cerr << "tracker-picture-bench: the song made no treated tile\n";
      return 1;
    }
    char line[240];
    std::snprintf(line, sizeof(line), "tracker-picture-bench: %s on %d channels at %dx%d, median of %d frames", chain.c_str(), channels, w, h, frames);
    std::cout << line << '\n';
    const auto say = [&](const char* what, double ms) {
      std::snprintf(line, sizeof(line), "  %-34s %7.2f ms  (%.0f%% of a frame at 30 a second)", what, ms, ms * 3.0);
      std::cout << line << '\n';
    };
    say("processor, no effects", onProcessor(plain));
    say("processor, with them", onProcessor(treated));
    if (!SDL_Init(SDL_INIT_VIDEO)) {
      std::cout << "  card: no video here (" << SDL_GetError() << ")\n";
      return 0;
    }
    SDL_Window* window = SDL_CreateWindow("tracker-picture-bench", 64, 64, SDL_WINDOW_HIDDEN);
    const char* forced = std::getenv("DECKBOY_OUTPUT_RENDERER");
    SDL_Renderer* renderer = !window ? nullptr : (forced && *forced) ? SDL_CreateRenderer(window, forced) : deckboyCreateRenderer(window);
    deckboy::gpu::GpuEffects* g = renderer ? deckboy::gpu::createGpuEffects(renderer) : nullptr;
    if (!g) {
      std::cout << "  card: none of the effects run on this one\n";
      if (renderer) SDL_DestroyRenderer(renderer);
      if (window) SDL_DestroyWindow(window);
      return 0;
    }
    int result = 0;
    const auto onCard = [&](const std::vector<std::shared_ptr<const DrawList>>& made) {
      std::vector<double> times;
      for (std::size_t f = 0; f < made.size(); ++f) {
        const auto t0 = std::chrono::steady_clock::now();
        deckboy::gpu::SourcePlan plan;
        plan.kind = deckboy::gpu::SourcePlan::Tracker;
        plan.width = plan.srcW = w;
        plan.height = plan.srcH = h;
        plan.moment = f + 1;
        plan.tracker = made[f];
        SDL_Texture* done = deckboy::gpu::runGpuSource(g, 0, plan);
        if (!done) {
          std::cout << "  card: it would not draw\n";
          result = 1;
          break;
        }
        SDL_RenderTexture(renderer, done, static_cast<const SDL_FRect*>(nullptr), static_cast<const SDL_FRect*>(nullptr));
        SDL_RenderPresent(renderer);
        times.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        if (f + 1 < made.size()) continue;
        // The last frame read back, against the processor's.
        SDL_SetRenderTarget(renderer, done);
        SDL_Surface* read = SDL_RenderReadPixels(renderer, nullptr);
        SDL_SetRenderTarget(renderer, nullptr);
        SDL_Surface* rgba = read ? SDL_ConvertSurface(read, SDL_PIXELFORMAT_RGBA32) : nullptr;
        if (rgba && rgba->w == w && rgba->h == h) {
          double sum = 0;
          for (int y = 0; y < h; ++y) {
            const auto* a = static_cast<const std::uint8_t*>(rgba->pixels) + static_cast<std::size_t>(y) * static_cast<std::size_t>(rgba->pitch);
            const std::uint8_t* b = pixels.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w) * 4u;
            for (int x = 0; x < w * 4; ++x) sum += (x & 3) == 3 ? 0 : std::abs(a[x] - b[x]);
          }
          std::snprintf(line, sizeof(line), "  its picture is %.2f of 255 from the processor's, on average", sum / (3.0 * w * h));
          std::cout << line << '\n';
          if (sum / (3.0 * w * h) > 4.0) {
            std::cout << "  FAIL: that is another picture\n";
            result = 1;
          }
        }
        SDL_DestroySurface(rgba);
        SDL_DestroySurface(read);
      }
      return median(times);
    };
    std::cout << "  card: " << deckboy::gpu::gpuEffectsBackend(g) << (deckboy::gpu::gpuEffectsSupportStack(stack) ? "" : ", without these effects: they run on the processor") << '\n';
    const double with = onCard(treated);
    say("card, with them", with);
    // The card's plain picture is held against the processor's PLAIN one:
    // `pixels` still held the treated picture, so this compared a picture
    // without effects with one with them and failed every time (21 of 255
    // with ten channels of glow).
    onProcessor(plain);
    say("card, no effects", onCard(plain));
    deckboy::gpu::destroyGpuEffects(g);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    return result;
  }

  // ---------------------------------------------------------------------------
  // runEffectBench — `--effect-bench <token[:amount[:a[:b]]]> [WxH] [frames]`
  //
  // What one effect costs per frame at a given raster, and what fraction of a
  // 60fps budget that is.
  //
  // --effect-dump reports the time for a single application, which is enough to
  // notice something pathological and useless for judging an optimisation: one
  // run on a cold cache with the frame index fixed is mostly noise. This runs
  // the effect repeatedly on the same buffer with an advancing frame index, so
  // the time-varying effects do their real work, and reports the median rather
  // than the mean so one scheduling hiccup cannot flatter or damn a change.
  // ---------------------------------------------------------------------------
  static int runEffectBench(const std::string& spec, int w, int h, int frames) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    for (;;) {
      const std::size_t colon = spec.find(':', start);
      parts.push_back(spec.substr(start, colon == std::string::npos
                                           ? std::string::npos : colon - start));
      if (colon == std::string::npos) break;
      start = colon + 1;
    }
    deckboy::effects::CueEffect fx;
    fx.kind = deckboy::effects::cueEffectFromToken(parts[0]);
    if (fx.kind == deckboy::effects::CueEffectKind::None) {
      std::cerr << "effect-bench: unknown effect '" << parts[0] << "'\n";
      return 2;
    }
    if (parts.size() > 1) fx.amount = static_cast<float>(std::atof(parts[1].c_str()));
    if (parts.size() > 2) fx.paramA = static_cast<float>(std::atof(parts[2].c_str()));
    if (parts.size() > 3) fx.paramB = static_cast<float>(std::atof(parts[3].c_str()));
    if (parts.size() > 4) fx.paramC = static_cast<float>(std::atof(parts[4].c_str()));
    if (parts.size() > 5) fx.paramD = static_cast<float>(std::atof(parts[5].c_str()));

    const std::size_t count = static_cast<std::size_t>(w) * h;
    // A deterministic picture with real structure in it. A flat fill would let
    // anything with a branch on content look faster than it is, and pixel sort
    // in particular is only honest on something with detail to sort.
    std::vector<std::uint8_t> pristine(count * 4, 255);
    for (int y = 0; y < h; ++y) {
      for (int x = 0; x < w; ++x) {
        std::uint32_t n = static_cast<std::uint32_t>(x * 374761393 + y * 668265263);
        n = (n ^ (n >> 13)) * 1274126177u;
        std::uint8_t* p = pristine.data() + (static_cast<std::size_t>(y) * w + x) * 4;
        p[0] = static_cast<std::uint8_t>((x * 255 / std::max(1, w - 1)) ^ (n >> 24));
        p[1] = static_cast<std::uint8_t>(y * 255 / std::max(1, h - 1));
        p[2] = static_cast<std::uint8_t>((n >> 16) & 0xFF);
      }
    }

    std::vector<std::uint8_t> pixels;
    // Persists across frames, the way the app's per-deck buffer does, so a
    // feedback bench measures the real loop and not a first frame forever.
    // One scratch slot per effect in the chain, exactly as the app gives it.
    std::vector<std::vector<std::uint8_t>> effectState(1);
    std::vector<double> samples;
    samples.reserve(static_cast<std::size_t>(frames));
    for (int i = 0; i < frames; ++i) {
      // Restored every pass. Effects are destructive, and letting one chew on
      // its own output measures something that never happens in a show.
      pixels = pristine;
      deckboy::effects::CueEffectContext ctx;
      ctx.width = w;
      ctx.height = h;
      ctx.frameIndex = static_cast<std::uint64_t>(i);
      ctx.effectState = &effectState;
      const auto began = std::chrono::steady_clock::now();
      deckboy::effects::applyCueEffectStack(pixels, {fx}, ctx);
      samples.push_back(std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - began).count());
    }
    if (samples.empty()) {
      std::cerr << "effect-bench: no frames\n";
      return 1;
    }
    std::sort(samples.begin(), samples.end());
    const double median = samples[samples.size() / 2];
    const double best = samples.front();
    std::cout << "effect-bench: " << deckboy::effects::cueEffectToken(fx.kind)
              << ' ' << w << 'x' << h
              << "  median " << median << "ms"
              << "  best " << best << "ms"
              << "  " << (median > 0.0 ? 1000.0 / median : 0.0) << "fps-if-alone"
              << "  " << (median / 16.667 * 100.0) << "% of a 60fps frame\n";
    return 0;
  }

  // ---------------------------------------------------------------------------
  // runPdfProbe — `--pdf-probe <file.pdf> [outdir] [scale]`
  //
  // Rasterise a document and report what came out, with no window.
  //
  // The import path itself needs a GUI and a drop, which makes the one thing
  // worth checking on a headless box -- does THIS platform's PDF engine work at
  // all -- the one thing that cannot be checked there. Each platform uses a
  // different engine (Windows.Data.Pdf, CoreGraphics, pdftoppm), so "it worked
  // on Windows" says nothing about the other two.
  // ---------------------------------------------------------------------------

  // ── --atem-probe: watch a real switcher's program bus ────────────────────
  //
  // The tally trigger cannot be tested by reading it. Either the handshake is
  // right and the switcher starts talking, or it is not and nothing happens --
  // and from inside the app those two look exactly alike. This makes the
  // difference visible, with no show open, no cue racked and no output armed.
  //
  // It runs the SAME header writer and the SAME packet parser the live client
  // runs, so a pass here is evidence about the client rather than about a
  // second implementation that happens to sit next to it.
  static int runAtemProbe(const std::string& host, int seconds) {
    // The probes run before the app has started, and on Windows a socket call
    // before WSAStartup fails with no explanation at all -- which presented as
    // "could not open a socket" and looked exactly like a switcher fault.
#ifdef _WIN32
    WSADATA wsaData {};
    const bool winsockStarted = WSAStartup(MAKEWORD(2, 2), &wsaData) == 0;
    if (!winsockStarted) {
      std::cerr << "atem-probe: WSAStartup failed\n";
      return 1;
    }
    struct WinsockGuard {
      ~WinsockGuard() { WSACleanup(); }
    } winsockGuard;
#endif
    SocketHandle sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock == kInvalidSocket) {
      std::cerr << "atem-probe: could not open a socket\n";
      return 1;
    }
    sockaddr_in dest {};
    dest.sin_family = AF_INET;
    dest.sin_port = htons(9910);
    if (inet_pton(AF_INET, host.c_str(), &dest.sin_addr) != 1) {
      std::cerr << "atem-probe: " << host << " is not an IPv4 address\n";
      closeSocket(sock);
      return 2;
    }

    unsigned session = deckboy::platform::AtemSwitcherClient::atemFreshSessionId();
    unsigned char hello[20] {};
    deckboy::platform::AtemSwitcherClient::atemWriteHeader(hello, 0x02, 20, session, 0, 0);
    hello[12] = 0x01;
    sendto(sock, reinterpret_cast<const char*>(hello), 20, 0,
           reinterpret_cast<sockaddr*>(&dest), sizeof(dest));
    std::cout << "atem-probe " << host << ":9910 -- hello sent\n";

    bool greeted = false;
    int packets = 0, acked = 0, programReports = 0, lastProgram = -1;
    // The switcher's own names for its sources -- the same parse the input
    // picker uses, so what prints here is what the picker will offer.
    std::map<int, std::string> names;
    const auto started = std::chrono::steady_clock::now();
    std::array<unsigned char, 2048> buffer {};

    while (std::chrono::steady_clock::now() - started < std::chrono::seconds(seconds)) {
      fd_set readFds;
      FD_ZERO(&readFds);
      watchFd(sock, &readFds);
      timeval timeout {};
      timeout.tv_sec = 0;
      timeout.tv_usec = 200000;
      if (select(selectNfds(sock), &readFds, nullptr, nullptr, &timeout) <= 0) continue;
      if (!readyFd(sock, &readFds)) continue;

      sockaddr_in from {};
      socklen_t fromLen = sizeof(from);
      const int bytes = recvfrom(sock, reinterpret_cast<char*>(buffer.data()),
                                 static_cast<int>(buffer.size()), 0,
                                 reinterpret_cast<sockaddr*>(&from), &fromLen);
      if (bytes < 12) continue;
      ++packets;

      const unsigned first = (static_cast<unsigned>(buffer[0]) << 8) | buffer[1];
      const unsigned flags = first >> 11;
      const unsigned length = first & 0x07FFu;
      const unsigned pktSession = (static_cast<unsigned>(buffer[2]) << 8) | buffer[3];
      const unsigned pktId = (static_cast<unsigned>(buffer[10]) << 8) | buffer[11];

      if ((flags & 0x02) != 0 && !greeted) {
        // Echoes what we proposed; the switcher's own id arrives next packet.
        session = pktSession;
        greeted = true;
        std::cout << "  connected -- session 0x" << std::hex << session << std::dec << "\n";
        unsigned char ack[12] {};
        deckboy::platform::AtemSwitcherClient::atemWriteHeader(ack, 0x10, 12, session, 0, 0);
        sendto(sock, reinterpret_cast<const char*>(ack), 12, 0,
               reinterpret_cast<sockaddr*>(&dest), sizeof(dest));
        ++acked;
        continue;
      }
      if (greeted && pktSession != session) {
        session = pktSession;
        std::cout << "  switcher moved to session 0x" << std::hex << session
                  << std::dec << "\n";
      }
      if ((flags & 0x01) != 0) {
        unsigned char ack[12] {};
        deckboy::platform::AtemSwitcherClient::atemWriteHeader(ack, 0x10, 12, session, pktId, 0);
        sendto(sock, reinterpret_cast<const char*>(ack), 12, 0,
               reinterpret_cast<sockaddr*>(&dest), sizeof(dest));
        ++acked;
      }

      const unsigned usable = std::min<unsigned>(length, static_cast<unsigned>(bytes));
      deckboy::platform::AtemSwitcherClient::atemInputNamesFromPacket(buffer.data(), usable, names);
      if (const auto source = deckboy::platform::AtemSwitcherClient::atemProgramInputFromPacket(buffer.data(), usable)) {
        ++programReports;
        if (*source != lastProgram) {
          std::cout << "  program input -> " << *source
                    << (lastProgram < 0 ? "   (initial state)" : "   (CUT)") << "\n";
          lastProgram = *source;
        }
      }
    }
    closeSocket(sock);

    std::cout << "  packets " << packets << "  acks sent " << acked
              << "  program reports " << programReports << "\n";
    if (!greeted) {
      std::cout << "  NOT CONNECTED -- no hello answer from " << host << "\n";
      return 1;
    }
    std::cout << "  connected, program bus is input " << lastProgram << "\n";
    if (names.empty()) {
      std::cout << "  no input names reported\n";
    } else {
      std::cout << "  inputs the picker will offer:\n";
      for (const auto& [id, label] : names) {
        std::cout << "    " << id << "  " << label
                  << (id == lastProgram ? "   <- on program" : "") << "\n";
      }
    }
    return 0;
  }

  static int runPdfProbe(const std::string& file, const std::string& outDir,
                         int targetWidth) {
    std::string whyNot;
    if (!deckboy::platform::pdfRasterAvailable(whyNot)) {
      std::cout << "pdf-probe: unavailable -- " << whyNot << std::endl;
      return 1;
    }
    const fs::path out = fs::absolute(outDir.empty()
      ? (fs::temp_directory_path() / "deckboy-pdf-probe") : fs::path(outDir));

    // A PRESENTATION GOES THROUGH ITS CONVERTER FIRST, and the probe reports
    // which one -- because "it did not import" has three different causes
    // (no converter, the converter refused the file, the render failed) that
    // look identical from the outside, and a toast cannot be read by a script.
    fs::path source = file;
    if (deckboy::platform::isPresentationDocumentPath(source)) {
      std::string why;
      if (!deckboy::platform::presentationConvertAvailable(why)) {
        std::cout << "pdf-probe: no converter -- " << why << std::endl;
        return 1;
      }
      std::cout << "pdf-probe: converting the presentation..." << std::endl;
      const auto convBegan = std::chrono::steady_clock::now();
      auto converted = deckboy::platform::convertPresentationToPdf(source, out);
      const double convMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - convBegan).count();
      if (!converted.ok()) {
        std::cout << "pdf-probe: CONVERSION FAILED -- " << converted.error
                  << std::endl;
        return 1;
      }
      std::error_code sizeEc;
      const auto bytes = fs::file_size(converted.pdfPath, sizeEc);
      std::cout << "pdf-probe: converted by " << converted.converter << " in "
                << convMs << "ms -> " << converted.pdfPath.string() << " ("
                << (sizeEc ? 0 : bytes) << " bytes)" << std::endl;
      source = converted.pdfPath;
    }
    const auto began = std::chrono::steady_clock::now();
    auto result = deckboy::platform::rasterisePdf(source, out, targetWidth, nullptr);
    const double ms = std::chrono::duration<double, std::milli>(
      std::chrono::steady_clock::now() - began).count();
    if (!result.ok()) {
      std::cout << "pdf-probe: FAILED -- "
                << (result.error.empty() ? "no pages" : result.error) << std::endl;
      return 1;
    }
    std::cout << "pdf-probe: " << result.pagePaths.size() << " page(s) in "
              << ms << "ms at " << targetWidth << "px wide -> " << out.string() << std::endl;
    for (std::size_t i = 0; i < result.pagePaths.size() && i < 4; ++i) {
      std::error_code ec;
      const auto bytes = fs::file_size(result.pagePaths[i], ec);
      std::cout << "  " << fs::path(result.pagePaths[i]).filename().string()
                << "  " << (ec ? 0 : bytes) << " bytes" << std::endl;
    }
    if (result.pagePaths.size() > 4) {
      std::cout << "  ... and " << (result.pagePaths.size() - 4) << " more"
                << std::endl;
    }
    return 0;
  }

  // ---------------------------------------------------------------------------
  // runPatternBench — `--pattern-bench <pattern-id> [WxH] [frames]`
  //
  // Times buildPatternFrame in isolation: no window, no texture upload, no file
  // I/O. Added while chasing "pocket-test is laggy at 4K" — the live OUTPUT fps
  // readout was too noisy to tell whether the cost was the CPU build or the
  // 33 MB-per-frame texture upload, and guessing between them is how you
  // optimise the wrong half.
  // ---------------------------------------------------------------------------
  static int runPatternBench(const std::string& patternId, int w, int h, int frames) {
#if defined(DECKBOY_EXPERIMENTAL_VOLUMETRIC_FIRESIDE)
    if (normalizePatternTypeId(patternId) == "fireside-volume" &&
        !deckboy::experimental::fireside::prepareLiveVolume()) return 2;
#endif
    Cue cue;
    cue.kind = CueKind::Pattern;
    cue.name = "pattern-bench";
    cue.path = patternId;
    cue.width = w;
    cue.height = h;
    // `illusion:<shape>[,angle=<0-1>]` benches that shape (the dump's spelling).
    if (patternId.rfind("illusion:", 0) == 0) {
      cue.path = "illusion";
      std::string shape = patternId.substr(9);
      if (const auto comma = shape.find(','); comma != std::string::npos) {
        const std::string rest = shape.substr(comma + 1);
        shape = shape.substr(0, comma);
        if (rest.rfind("angle=", 0) == 0) cue.illusion.angle = std::atof(rest.c_str() + 6);
      }
      for (int k = 0; k < kIllusionShapeCount; ++k)
        if (shape == illusionShapeName(k)) cue.illusion.shape = k;
    }

    // One warm-up build so first-touch page faults and any lazy init don't land
    // in the measurement.
    auto warm = MediaEngine::buildPatternFrame(cue, 0.0, w, h);
    if (!warm || warm->pixels.empty()) {
      std::cout << "pattern-bench: build failed for " << patternId << '\n';
      return 1;
    }
    const int outW = warm->width;
    const int outH = warm->height;

    double worstMs = 0.0;
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < frames; ++i) {
      const auto t0 = std::chrono::steady_clock::now();
      // Advance wall time so animated patterns do real per-frame work.
      auto f = MediaEngine::buildPatternFrame(cue, 1.0 + i * (1.0 / 60.0), w, h);
      const auto t1 = std::chrono::steady_clock::now();
      const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
      worstMs = std::max(worstMs, ms);
      if (!f) {
        std::cout << "pattern-bench: build returned nothing at frame " << i << '\n';
        return 1;
      }
    }
    const double totalMs =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    const double avgMs = totalMs / std::max(1, frames);
    std::cout << "pattern-bench: " << patternId << "  " << outW << "x" << outH
              << "  avg " << avgMs << " ms/frame"
              << "  worst " << worstMs << " ms"
              << "  => " << (avgMs > 0.0 ? 1000.0 / avgMs : 0.0) << " fps ceiling"
              << "  (build only, no upload)\n";
    return 0;
  }

  // ---------------------------------------------------------------------------
  // runLtcGenerate — `--ltc-generate <out.wav> [HH:MM:SS:FF] [fps] [seconds]`
  //
  // Generates SMPTE LTC as a mono 48 kHz WAV, then DECODES ITS OWN OUTPUT with
  // the same libltc decoder Deckboy chases with, and reports whether the
  // timecode came back. Round-tripping is the point: an encoder that produces
  // plausible-looking audio nobody can read is worse than none, and this proves
  // the two halves agree.
  //
  // Deckboy could previously chase timecode but never generate it, so it could
  // not be master of a rig. libltc always shipped the encoder; it was unbound.
  // ---------------------------------------------------------------------------
  static int runLtcGenerate(const std::string& outPath, const std::string& startTc,
                            double fps, double seconds) {
    LtcApi api;
    if (!api.ensureLoaded()) {
      std::cout << "ltc-generate: libltc unavailable: " << api.loadError << '\n';
      return 1;
    }
    if (!api.encoderAvailable) {
      std::cout << "ltc-generate: libltc has no encoder symbols\n";
      return 1;
    }

    int hh = 10, mm = 0, ss = 0, ff = 0;
    std::sscanf(startTc.c_str(), "%d:%d:%d:%d", &hh, &mm, &ss, &ff);

    constexpr double kRate = 48000.0;
    // standard 1 = LTC_TV_625_50 etc.; 0 (LTC_TV_525_60) is right for 30/29.97
    // and is what a generic generator should emit.
    void* enc = api.encoderCreateFn(kRate, fps, 0, 0);
    if (!enc) {
      std::cout << "ltc-generate: encoder_create failed\n";
      return 1;
    }
    if (api.encoderSetVolumeFn) {
      api.encoderSetVolumeFn(enc, -3.0);  // -3 dBFS: hot enough to read, not clipping
    }

    LtcSmpteTimecode tc {};
    std::snprintf(tc.timezone, sizeof(tc.timezone), "+0000");
    tc.hours = static_cast<unsigned char>(hh);
    tc.mins  = static_cast<unsigned char>(mm);
    tc.secs  = static_cast<unsigned char>(ss);
    tc.frame = static_cast<unsigned char>(ff);
    api.encoderSetTimecodeFn(enc, &tc);

    const int frameCount = std::max(1, static_cast<int>(std::lround(seconds * fps)));
    std::vector<std::int16_t> pcm;
    // libltc emits unsigned 8-bit centred on 128 (ltcsnd_sample_t).
    std::vector<std::uint8_t> frameBuf(static_cast<std::size_t>(kRate / fps) + 64);
    for (int i = 0; i < frameCount; ++i) {
      api.encoderEncodeFrameFn(enc);
      const int got = api.encoderGetBufferFn(enc, frameBuf.data());
      for (int s = 0; s < got; ++s) {
        const int centred = static_cast<int>(frameBuf[static_cast<std::size_t>(s)]) - 128;
        pcm.push_back(static_cast<std::int16_t>(std::clamp(centred * 256, -32768, 32767)));
      }
      if (api.encoderBufferFlushFn) {
        api.encoderBufferFlushFn(enc);
      }
      api.encoderIncTimecodeFn(enc);
    }
    api.encoderFreeFn(enc);

    if (pcm.empty()) {
      std::cout << "ltc-generate: encoder produced no samples\n";
      return 1;
    }

    // --- WAV (mono, 16-bit, 48 kHz) ---
    {
      std::ofstream wav(outPath, std::ios::binary | std::ios::trunc);
      if (!wav) {
        std::cout << "ltc-generate: cannot write " << outPath << '\n';
        return 1;
      }
      const std::uint32_t dataBytes = static_cast<std::uint32_t>(pcm.size() * 2);
      auto put32 = [&](std::uint32_t v) { wav.write(reinterpret_cast<const char*>(&v), 4); };
      auto put16 = [&](std::uint16_t v) { wav.write(reinterpret_cast<const char*>(&v), 2); };
      wav.write("RIFF", 4); put32(36 + dataBytes); wav.write("WAVE", 4);
      wav.write("fmt ", 4); put32(16); put16(1); put16(1);
      put32(48000); put32(48000 * 2); put16(2); put16(16);
      wav.write("data", 4); put32(dataBytes);
      wav.write(reinterpret_cast<const char*>(pcm.data()), dataBytes);
    }

    // --- Round-trip: decode what we just made ---
    void* dec = api.decoderCreateFn(static_cast<int>(kRate / fps), 8);
    int decoded = 0;
    std::string firstTc, lastTc;
    if (dec) {
      std::vector<std::uint8_t> frameExt(LtcApi::kFrameExtBytes);
      // Write in chunks and DRAIN AFTER EACH. libltc's decode queue holds only
      // the size given to decoder_create (8 here); pushing the whole file in
      // one call overflows it and everything but the last few frames is thrown
      // away — which looked exactly like a broken encoder.
      const std::size_t chunk = static_cast<std::size_t>(kRate / fps);
      for (std::size_t off = 0; off < pcm.size(); off += chunk) {
        const std::size_t n = std::min(chunk, pcm.size() - off);
        api.decoderWriteS16Fn(dec, pcm.data() + off, n, static_cast<std::int64_t>(off));
        while (api.decoderQueueLengthFn(dec) > 0) {
          if (api.decoderReadFn(dec, frameExt.data()) <= 0) {
            break;
          }
          if (auto got = decodeLtcFrameBytes(frameExt.data())) {
            char buf[24];
            std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d:%02d",
                          got->hours, got->minutes, got->seconds, got->frames);
            if (decoded == 0) firstTc = buf;
            lastTc = buf;
            ++decoded;
          }
        }
      }
      api.decoderFreeFn(dec);
    }

    std::cout << "ltc-generate: wrote " << outPath << " ("
              << pcm.size() << " samples, " << frameCount << " frames @ " << fps << "fps)\n";
    std::cout << "ltc-generate: round-trip decoded " << decoded << " frames";
    if (decoded > 0) {
      std::cout << "  first=" << firstTc << "  last=" << lastTc;
    }
    std::cout << '\n';
    return decoded > 0 ? 0 : 1;
  }

  // ---------------------------------------------------------------------------
  // runDecodeBench — `--decode-bench <file> [seconds] [cli]`
  //
  // Measures sustained decode throughput through the real MediaEngine path so
  // Pocket before/after numbers are comparable (GPU_DECODE_PLAN §6). The cue
  // fps is pinned high so the consumer drains the queue every tick — the
  // number reported is decoder throughput, not playback pacing. `cli` forces
  // the ffmpeg subprocess pipe path for A/B against the in-process decoder.
  //
  // `download` keeps the hardware decoder but asks for a packed CPU format, so
  // the frames come back through av_hwframe_transfer_data and swscale. That is
  // the A/B that isolates what ZERO-COPY buys: `cli` and DECKBOY_NO_HW_DECODE
  // both change the decoder as well, so neither can separate "hardware decode
  // is cheaper" from "not downloading the frame is cheaper".
  // Zero-copy mode also exercises the GPU slice→texture copy the output
  // compositor performs per frame advance.
  // ---------------------------------------------------------------------------
  static int runDecodeBench(const std::string& mediaPath, double benchSeconds, bool forceCli,
                            bool forceDownload = false) {
#if DECKBOY_INPROC_DECODE
    // Same as App::init — the shared decode device needs a thread-safe D3D11 device.
    SDL_SetHint(SDL_HINT_RENDER_DIRECT3D_THREADSAFE, "1");
#endif
    if (!SDL_Init(SDL_INIT_VIDEO)) {
      std::cout << "decode-bench: SDL init failed: " << SDL_GetError() << '\n';
      return 1;
    }
    SDL_Window* window = SDL_CreateWindow("Deckboy decode bench", 1280, 720, SDL_WINDOW_HIDDEN);
    SDL_Renderer* renderer = window ? deckboyCreateRenderer(window) : nullptr;
    if (!renderer) {
      std::cout << "decode-bench: renderer create failed: " << SDL_GetError() << '\n';
      SDL_Quit();
      return 1;
    }
    MediaEngine::setInprocDecodeDisabled(forceCli);
    MediaEngine engine(renderer, nullptr, {}, {}
#if DECKBOY_INPROC_DECODE
      , [renderer]() { return deckboy::libav::rendererD3D11Device(renderer); }
#endif
    );
    Cue cue;
    cue.kind = CueKind::Video;
    cue.name = "decode-bench";
    cue.path = mediaPath;
    cue.duration = benchSeconds + 3600.0;  // never trip end-of-cue
    cue.fps = 240.0;                       // drain the queue: measure decode, not pacing
    cue.hasAudio = false;
    // Asking for a packed CPU format is what a cue with a chroma key or a
    // colour grade does, and it is the one thing that turns zero-copy off
    // while leaving the hardware decoder in place. The key is armed with a
    // colour nothing in the picture matches, so the format is the only thing
    // that changes -- arming a grade would add its own per-pixel cost to the
    // measurement and confuse the very comparison being made.
    if (forceDownload) {
      cue.chromaKeyEnabled = true;
      cue.chromaKeyColor = SDL_Color {255, 0, 255, 255};
      cue.chromaKeyTolerance = 0.0f;
    }
    engine.loadCue(&cue, true);

#if DECKBOY_INPROC_DECODE
    SDL_Texture* gpuBridge = nullptr;
    void* gpuBridgeTex2D = nullptr;
    int gpuBridgeW = 0;
    int gpuBridgeH = 0;
#endif
    const Uint64 startMs = SDL_GetTicks();
    std::uint64_t lastIndex = static_cast<std::uint64_t>(-1);
    std::uint64_t framesSeen = 0;
    std::uint64_t gpuFrames = 0;
    std::uint64_t cpuFrames = 0;
    while (SDL_GetTicks() - startMs < static_cast<Uint64>(benchSeconds * 1000.0)) {
      engine.update();
      const DecodedFrame* frame = engine.currentFrame();
      if (frame && frame->index != lastIndex) {
        lastIndex = frame->index;
        ++framesSeen;
#if DECKBOY_INPROC_DECODE
        if (frame->isGpu()) ++gpuFrames; else ++cpuFrames;
        if (frame->isGpu()) {
          // Mirror the output compositor's per-advance GPU copy.
          if (!gpuBridge || gpuBridgeW != frame->width || gpuBridgeH != frame->height) {
            if (gpuBridge) SDL_DestroyTexture(gpuBridge);
            deckboy::libav::releaseD3D11Texture(gpuBridgeTex2D);
            gpuBridgeTex2D = nullptr;
            gpuBridge = deckboy::libav::createWrappedVideoTexture(
              renderer, frame->width, frame->height, frame->format, &gpuBridgeTex2D,
              frameColorspace(*frame));
            gpuBridgeW = frame->width;
            gpuBridgeH = frame->height;
          }
          if (gpuBridgeTex2D) {
            deckboy::libav::copyGpuFrameToTexture(*frame, gpuBridgeTex2D, frame->gpuDevice);
          }
        }
#endif
      }
      SDL_Delay(1);
    }
    const double elapsed = static_cast<double>(SDL_GetTicks() - startMs) / 1000.0;
    const char* mode = "cli-pipe";
    if (engine.inprocDecodeActive()) {
      // Asked, not inferred from a device pointer -- macOS zero-copy has no
      // device to hand back and would have been reported as a CPU decode.
      mode = engine.activeDecodeZeroCopy() ? "inproc-zerocopy" : "inproc-cpu";
    }
    std::cout << "decode-bench: file=" << mediaPath
              << " mode=" << mode
              // Which decoder, not just whether a copy happened. On macOS and
              // Linux "inproc-cpu" now covers both hardware decode with a
              // download AND genuine software decode, and the difference is
              // the entire point of running this.
              << " decoder=" << engine.activeDecodeName()
              << " frames=" << framesSeen
              << " gpu-frames=" << gpuFrames
              << " cpu-frames=" << cpuFrames
              << " elapsed=" << elapsed
              << " throughput-fps=" << (elapsed > 0.0 ? framesSeen / elapsed : 0.0)
              << '\n';
    engine.stopAll();
#if DECKBOY_INPROC_DECODE
    if (gpuBridge) SDL_DestroyTexture(gpuBridge);
    deckboy::libav::releaseD3D11Texture(gpuBridgeTex2D);
#endif
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
  }

  // ---------------------------------------------------------------------------
  // runMtcCheck — `--mtc-check`
  //
  // MIDI timecode arrives as eight nibbles spread over two frames, from a
  // machine that is not this one, over a cable. Which means the decoder was
  // only ever exercised by plugging in a timecode sender and watching -- and
  // until this release, only on Linux, because the decoder lived inside the
  // ALSA block and the cross-platform MIDI input dropped 0xF1 on the floor.
  //
  // core::MtcQuarterFrameDecoder is pure arithmetic on bytes, so it can be
  // checked on any platform with no interface and no cable, which is what this
  // does. The encoder half (mtcQuarterFrameBytes) exists for exactly this: send
  // what a sender would send, and require the same timecode back.
  // ---------------------------------------------------------------------------
  static int runMtcCheck() {
    using deckboy::core::MtcQuarterFrameDecoder;
    int failures = 0;
    auto check = [&](const char* what, bool ok, const std::string& detail) {
      std::cout << (ok ? "  ok   " : "  FAIL ") << what;
      if (!detail.empty()) std::cout << "  " << detail;
      std::cout << '\n';
      if (!ok) ++failures;
    };

    struct Case { int h, m, s, f, rate; double fps; const char* name; };
    const Case cases[] = {
      {0,  0,  0,  0, 0, 24.0,  "24fps    00:00:00:00"},
      {1,  2,  3,  4, 1, 25.0,  "25fps    01:02:03:04"},
      {9, 59, 59, 29, 2, 29.97, "29.97fps 09:59:59:29"},
      {23, 59, 59, 29, 3, 30.0, "30fps    23:59:59:29"},
      {17, 5, 42, 11, 3, 30.0,  "30fps    17:05:42:11"},
    };
    for (const Case& c : cases) {
      MtcQuarterFrameDecoder decoder;
      const auto bytes = deckboy::core::mtcQuarterFrameBytes(c.h, c.m, c.s, c.f, c.rate);
      std::optional<MtcQuarterFrameDecoder::Timecode> got;
      int reportedEarly = 0;
      for (std::size_t i = 0; i < bytes.size(); ++i) {
        got = decoder.feed(bytes[i]);
        // NOTHING may be reported before the eighth piece. A decoder that
        // answers early answers with nibbles it has not received -- which on a
        // sender that starts mid-sequence is a timecode nobody sent.
        if (got && i + 1 < bytes.size()) ++reportedEarly;
      }
      const double want = c.h * 3600.0 + c.m * 60.0 + c.s + (c.f / c.fps);
      const bool haveIt = got.has_value();
      const double seconds = haveIt ? got->seconds : -1.0;
      const double fps = haveIt ? got->fps : -1.0;
      std::ostringstream detail;
      detail << std::fixed << std::setprecision(6)
             << "want " << want << "s @" << std::setprecision(2) << c.fps
             << "  got " << std::setprecision(6) << seconds
             << "s @" << std::setprecision(2) << fps;
      check(c.name,
            haveIt && reportedEarly == 0 &&
              std::fabs(seconds - want) < 1e-6 && std::fabs(fps - c.fps) < 0.01,
            detail.str());
      if (reportedEarly) {
        check("  (reported before all eight nibbles arrived)", false, "");
      }
    }

    // A sender that is already running: the receiver joins mid-sequence and
    // must stay silent until it has a whole timecode, then be right.
    {
      MtcQuarterFrameDecoder decoder;
      const auto bytes = deckboy::core::mtcQuarterFrameBytes(2, 3, 4, 5, 1);
      bool spokeEarly = false;
      for (std::size_t i = 5; i < bytes.size(); ++i) {   // join at piece five
        if (decoder.feed(bytes[i])) spokeEarly = true;
      }
      std::optional<MtcQuarterFrameDecoder::Timecode> got;
      for (const int byte : bytes) got = decoder.feed(byte);
      const double want = 2 * 3600.0 + 3 * 60.0 + 4 + (5 / 25.0);
      check("joined mid-sequence, silent then correct",
            !spokeEarly && got && std::fabs(got->seconds - want) < 1e-6,
            got ? "" : "no timecode after a full set");
    }

    // A corrupt frame nibble must not become a whole second. The old clamp
    // allowed frames == ceil(fps), which at 25fps put the time exactly one
    // second out -- a clamp that admits the one value it exists to stop.
    {
      MtcQuarterFrameDecoder decoder;
      auto bytes = deckboy::core::mtcQuarterFrameBytes(0, 0, 10, 0, 1);
      bytes[0] = (0 << 4) | 0x0F;        // frames low nibble = 15
      bytes[1] = (1 << 4) | 0x0F;        // frames high nibble = 15 -> 255
      std::optional<MtcQuarterFrameDecoder::Timecode> got;
      for (const int byte : bytes) got = decoder.feed(byte);
      const bool ok = got && got->seconds >= 10.0 && got->seconds < 11.0;
      std::ostringstream detail;
      detail << std::fixed << std::setprecision(6)
             << "want inside 10.0-11.0s  got " << (got ? got->seconds : -1.0);
      check("corrupt frame count stays inside its second", ok, detail.str());
    }

    // Every rate code must map to a rate, and to a DIFFERENT one -- a switch
    // that falls through to a default looks like it works until the one rate
    // the show is running on turns out to be the default.
    {
      const double rates[4] = {
        deckboy::core::mtcFpsForRateCode(0), deckboy::core::mtcFpsForRateCode(1),
        deckboy::core::mtcFpsForRateCode(2), deckboy::core::mtcFpsForRateCode(3),
      };
      bool distinct = true;
      for (int a = 0; a < 4; ++a) {
        for (int b = a + 1; b < 4; ++b) {
          if (std::fabs(rates[a] - rates[b]) < 0.001) distinct = false;
        }
      }
      std::ostringstream detail;
      detail << rates[0] << " " << rates[1] << " " << rates[2] << " " << rates[3];
      check("four rate codes, four rates", distinct, detail.str());
    }

    std::cout << "mtc-check: " << failures << " failures\n";
    return failures == 0 ? 0 : 1;
  }

  // ---------------------------------------------------------------------------
  // ---------------------------------------------------------------------------
  // runImageCheck -- `--image-check`
  //
  // Does this machine draw the interface's PICTURES, and if not, which step
  // fails? The same question --font-check asks about text.
  //
  // Written for a report no existing check could answer: on macOS Ventura the
  // whole interface rendered -- text, panels, theme colours -- with every icon
  // button blank and no splash art. `--self-check` said "ffmpeg: ok" and meant
  // only that ffmpeg could be RUN; it never asked whether a picture came back.
  // Meanwhile every image load gives up silently, the way every text draw used
  // to:
  //
  //     auto size = probeStillImageSize(asset.path);
  //     if (!size) return false;               <- no log, no toast, nothing
  //
  // DECKBOY DECODES ITS OWN CHROME BY SPAWNING ffprobe AND THEN ffmpeg, once
  // per image. That is the one thing the missing pieces have in common and the
  // thing nothing else in the interface needs, so it is the first thing to
  // ask about -- on a machine where spawning those helpers fails, every
  // picture in the interface disappears together and nothing reports it.
  //
  // Needs no window and no GPU: it stops at the decoded pixels, which is the
  // step that was failing, and that makes it runnable over ssh on the machine
  // that has the fault.
  // ---------------------------------------------------------------------------
  static int runImageCheck() {
    std::cout << "Deckboy image check\n";
    App app;
    const fs::path dataDir = Paths::dataDir();
    std::cout << "  data dir:      " << dataDir.string() << "\n";

    fs::path root = dataDir / kUiPackRelativePathV3;
    std::string which = "v3";
    if (!fs::exists(root)) {
      root = dataDir / kUiPackRelativePathV2;
      which = "v2 (the v3 pack is not here)";
    }
    std::cout << "  ui pack:       " << (fs::exists(root) ? which : "NONE")
              << "  " << root.string() << "\n";
    if (!fs::exists(root)) {
      std::cout << "\n  The pack is missing, so there is nothing to decode.\n";
      return 1;
    }

    // Count what is there before decoding anything, so 'present but not
    // decodable' and 'not present' cannot be confused for each other.
    int files = 0;
    std::vector<fs::path> samples;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(root, ec);
         it != fs::recursive_directory_iterator(); it.increment(ec)) {
      if (ec) break;
      if (!it->is_regular_file(ec)) continue;
      if (it->path().extension() != ".png") continue;
      ++files;
      // One from each of the directories the operator actually sees.
      const std::string parent = it->path().parent_path().filename().string();
      if ((parent == "mode_icons" || parent == "toolbar" ||
           parent == "controls" || parent == "splash") && samples.size() < 4) {
        bool haveThisDir = false;
        for (const fs::path& s : samples) {
          if (s.parent_path().filename().string() == parent) haveThisDir = true;
        }
        if (!haveThisDir) samples.push_back(it->path());
      }
    }
    std::cout << "  png files:     " << files << "\n";

    // THE TWO HELPERS, separately. ffprobe gives the size and ffmpeg gives the
    // pixels; either can be the one that is unreachable, and saying which
    // turns 'no icons' into something somebody can act on.
    const bool haveProbe = readAllText({"ffprobe", "-version"}).has_value();
    const bool haveFfmpeg = readAllText({"ffmpeg", "-version"}).has_value();
    std::cout << "  ffprobe:       " << (haveProbe ? "ok" : "CANNOT RUN") << "\n";
    std::cout << "  ffmpeg:        " << (haveFfmpeg ? "ok" : "CANNOT RUN") << "\n";

    int decoded = 0;
    for (const fs::path& sample : samples) {
      const std::string label = sample.parent_path().filename().string() +
                                "/" + sample.filename().string();
      auto size = app.probeStillImageSize(sample);
      if (!size) {
        std::cout << "  FAIL  " << label << "  -- ffprobe read no size\n";
        continue;
      }
      std::vector<std::uint8_t> rgba;
      if (!app.decodeStillImageRgba(sample, size->first, size->second, rgba)) {
        std::cout << "  FAIL  " << label << "  -- " << size->first << "x"
                  << size->second << ", but no pixels came back\n";
        continue;
      }
      ++decoded;
      std::cout << "  ok    " << label << "  " << size->first << "x"
                << size->second << ", " << rgba.size() << " bytes\n";
    }

    std::cout << "\n";
    if (samples.empty()) {
      std::cout << "  no sample images found in the pack\n";
      return 1;
    }
    if (decoded == static_cast<int>(samples.size())) {
      std::cout << "  every sample decoded: the interface's pictures will draw.\n";
      return 0;
    }
    std::cout << "  " << (static_cast<int>(samples.size()) - decoded) << " of "
              << samples.size() << " did not decode.\n";
    if (!haveProbe || !haveFfmpeg) {
      std::cout << "  Deckboy decodes every icon and the splash art by spawning\n"
                << "  ffprobe and ffmpeg. Neither is reachable here, so every\n"
                << "  picture in the interface will be missing while the text\n"
                << "  and panels draw normally.\n";
    }
    return 1;
  }

  // runFontCheck — `--font-check`
  //
  // Does this machine actually draw text, and if not, which step fails?
  //
  // Written for a bug report that no existing check could answer: on macOS 26
  // the whole interface rendered -- panels, icons, theme colours, splash art --
  // with NO TEXT ANYWHERE. `--self-check` said "font-sans: ok" and meant only
  // that the FILE EXISTS; it never opened it. Meanwhile every text draw in the
  // app gives up silently:
  //
  //     SDL_Surface* surface = TTF_RenderText_Blended(...);
  //     if (!surface) return;                     <- no log, no toast, nothing
  //     SDL_Texture* texture = ...FromSurface(...);
  //     if (!texture) { ...; return; }            <- same
  //
  // So an operator sees a blank interface and the app has nothing to say about
  // it. This walks the whole path in order and names the step that fails, on
  // any platform, with no window and no GPU -- rendering to a surface needs
  // neither, which is what makes it runnable over ssh on the machine that has
  // the fault.
  // ---------------------------------------------------------------------------
  static int runFontCheck(const std::string& languageCode = std::string()) {
    std::cout << "Deckboy font check\n";
    // Ask for the language BEFORE anything reads the active one, so every
    // answer below is about the interface the operator actually has rather
    // than about English.
    if (!languageCode.empty()) {
      std::string langError;
      if (deckboy::core::i18n::setLanguage(languageCode, Paths::dataDir(), langError)) {
        std::cout << "language requested: " << languageCode << "\n";
      } else {
        std::cout << "language requested: " << languageCode
                  << " -- NOT AVAILABLE (" << langError << ")\n";
      }
    }
    if (!TTF_Init()) {
      std::cout << "TTF_Init: FAILED -- " << SDL_GetError() << "\n";
      std::cout << "font-check: 1 failure\n";
      return 1;
    }
    std::cout << "TTF_Init: ok\n";

    // WHAT THE INTERFACE WILL ACTUALLY OPEN, which is not always the default
    // face. A language that Liberation cannot draw -- CJK, Devanagari, Arabic
    // -- makes loadFonts replace BOTH the sans and the pixel face with a
    // system font it found by name. A check that tests only the default would
    // pass on a machine where the substituted face is the thing that fails,
    // and the substitution is silent.
    std::string substituted;
    {
      const auto candidates = deckboy::core::i18n::activeFontCandidates();
      std::cout << "language: " << deckboy::core::i18n::activeCode();
      if (!candidates.empty()) {
        std::cout << "  needs one of:";
        for (const std::string& name : candidates) std::cout << " " << name;
      }
      std::cout << "\n";
      for (const std::string& name : candidates) {
        std::error_code fec;
        const fs::path bundled = Paths::dataDir() / "fonts" / name;
        if (fs::exists(bundled, fec)) { substituted = bundled.string(); break; }
        const fs::path system = Paths::systemFontDir() / name;
        if (fs::exists(system, fec)) { substituted = system.string(); break; }
      }
      if (!substituted.empty()) {
        std::cout << "substituted face (sans AND pixel): " << substituted
                  << "\n";
      } else if (!candidates.empty()) {
        std::cout << "substituted face: none found -- the interface keeps the"
                     " default and this language will draw as boxes" "\n";
      }
    }

    int failures = 0;

    // Do these two strings rasterise to the same pixels? That is the question
    // behind every "can this face draw that script" test here: a face with no
    // glyphs maps every character to one .notdef box, so two different pieces
    // of text come out identical. Ink alone cannot tell them apart, because a
    // box is ink.
    auto sameRaster = [](TTF_Font* f, const std::string& a,
                         const std::string& b) -> bool {
      SDL_Color white {255, 255, 255, 255};
      SDL_Surface* sa = deckboy::render::shaping::renderText(f, a.c_str(), 0, white);
      SDL_Surface* sb = deckboy::render::shaping::renderText(f, b.c_str(), 0, white);
      bool same = false;
      if (sa && sb && sa->w == sb->w && sa->h == sb->h && sa->w > 0) {
        same = true;
        if (SDL_LockSurface(sa)) {
          if (SDL_LockSurface(sb)) {
            const auto* details = SDL_GetPixelFormatDetails(sa->format);
            const std::size_t rowBytes =
              static_cast<std::size_t>(sa->w) * details->bytes_per_pixel;
            for (int y = 0; y < sa->h && same; ++y) {
              const auto* pa = static_cast<const std::uint8_t*>(sa->pixels) +
                               static_cast<std::size_t>(y) * sa->pitch;
              const auto* pb = static_cast<const std::uint8_t*>(sb->pixels) +
                               static_cast<std::size_t>(y) * sb->pitch;
              if (std::memcmp(pa, pb, rowBytes) != 0) {
                same = false;
              }
            }
            SDL_UnlockSurface(sb);
          }
          SDL_UnlockSurface(sa);
        }
      }
      if (sa) SDL_DestroySurface(sa);
      if (sb) SDL_DestroySurface(sb);
      return same;
    };

    // The distinct characters of a UTF-8 string, each as its own string, so
    // two of them can be rendered on their own and compared. Single characters
    // rather than words: two words of the same script can differ in length and
    // then differ as images whether or not a single glyph exists, which is a
    // test that always passes.
    auto distinctCharacters = [](const std::string& s) {
      std::vector<std::string> out;
      for (std::size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        std::size_t len = 1;
        if ((c & 0xF8) == 0xF0)      len = 4;
        else if ((c & 0xF0) == 0xE0) len = 3;
        else if ((c & 0xE0) == 0xC0) len = 2;
        if (i + len > s.size()) break;
        std::string ch = s.substr(i, len);
        if (ch != " " &&
            std::find(out.begin(), out.end(), ch) == out.end()) {
          out.push_back(ch);
        }
        i += len;
      }
      return out;
    };

    // The language names ITSELF in its own script -- `#name 日本語` -- so every
    // catalogue ships the sample needed to test whether the face that will be
    // opened for it can actually draw it.
    const std::vector<std::string> scriptChars =
      distinctCharacters(deckboy::core::i18n::activeName());

    struct Face { const char* label; Paths::FontName name; int size; };
    // The sizes the interface actually opens, not a token 16: a face can open
    // at one size and fail at another, and the one that matters is the one the
    // app asks for.
    const Face faces[] = {
      {"sans  large", Paths::FontName::Sans,  32},
      {"sans  base",  Paths::FontName::Sans,  21},
      {"sans  small", Paths::FontName::Sans,  17},
      {"mono",        Paths::FontName::Mono,  18},
      {"pixel",       Paths::FontName::Pixel, 24},
      {"pixel small", Paths::FontName::Pixel, 12},
    };
    for (const Face& face : faces) {
      // The substitution replaces the sans and the pixel faces, never the mono.
      std::string path = Paths::fontPath(face.name).string();
      if (!substituted.empty() && face.name != Paths::FontName::Mono) {
        path = substituted;
      }
      std::error_code ec;
      const bool exists = fs::exists(path, ec);
      std::cout << "  " << face.label << " @" << face.size << "  " << path << "\n";
      if (!exists) {
        std::cout << "      file: MISSING\n";
        ++failures;
        continue;
      }
      TTF_Font* font = TTF_OpenFont(path.c_str(), static_cast<float>(face.size));
      if (!font) {
        std::cout << "      open: FAILED -- " << SDL_GetError() << "\n";
        ++failures;
        continue;
      }
      // A string with an ascender, a descender and a digit, so a face that
      // loads but rasterises nothing is caught by the size being wrong rather
      // than by the call returning null.
      const char* sample = "Deckboy 1080p";
      SDL_Color white {255, 255, 255, 255};
      SDL_Surface* surface = deckboy::render::shaping::renderText(font, sample, 0, white);
      if (!surface) {
        std::cout << "      render: FAILED -- " << SDL_GetError() << "\n";
        ++failures;
        TTF_CloseFont(font);
        continue;
      }
      const int w = surface->w;
      const int h = surface->h;
      // Is there any INK in it? A surface of the right size full of nothing is
      // the shape this bug would take if the rasteriser stopped working while
      // the metrics kept coming.
      long long lit = 0;
      if (SDL_LockSurface(surface)) {
        const auto* details = SDL_GetPixelFormatDetails(surface->format);
        for (int y = 0; y < surface->h && lit == 0; ++y) {
          const auto* row = static_cast<const std::uint8_t*>(surface->pixels) +
                            static_cast<std::size_t>(y) * surface->pitch;
          for (int x = 0; x < surface->w; ++x) {
            std::uint32_t pixel = 0;
            std::memcpy(&pixel, row + static_cast<std::size_t>(x) * details->bytes_per_pixel,
                        details->bytes_per_pixel);
            std::uint8_t r = 0, g = 0, b = 0, a = 0;
            SDL_GetRGBA(pixel, details, nullptr, &r, &g, &b, &a);
            if (a > 8) { ++lit; break; }
          }
        }
        SDL_UnlockSurface(surface);
      }
      // AND ARE THEY REAL GLYPHS, or is every character the same empty box?
      //
      // Ink is not enough and this check used to stop at ink. A .notdef box --
      // tofu -- is ink, so a face with no glyphs for the script it is being
      // asked to draw passed this test cleanly. That is precisely the failure
      // an operator reports as "no text": boxes are not text.
      //
      // So render a SECOND string of the SAME LENGTH and compare the rasters.
      // Every character of a face that cannot draw this script maps to the same
      // box with the same advance, so the two come out byte-identical; a face
      // with real glyphs cannot. The equal length is load-bearing -- comparing
      // strings of different lengths makes the images differ whether or not a
      // single glyph exists, which is a test that always passes.
      const char* sampleAlt = "Zxwvuts 3947k";   // 13 characters, as above
      const bool tofu = sameRaster(font, sample, sampleAlt);

      // AND THE ACTIVE LANGUAGE'S OWN SCRIPT, which the Latin sample above
      // cannot speak for. A Japanese interface opens a system face named by
      // the catalogue; that face draws Latin perfectly well and may still have
      // nothing for Japanese, and the check would pass while every label on
      // screen was a box. Two single characters of the language's own name,
      // rendered alone so their differing widths cannot mask the answer.
      //
      // NOT THE MONO FACE. The substitution deliberately leaves it alone, so it
      // is never asked to draw the interface language -- it carries timecode,
      // counters and technical readouts, which are ASCII whatever the language.
      // Testing it here reported a failure on every non-Latin language for a
      // face that was working exactly as intended, and a diagnostic that cries
      // wolf is worse than one that says nothing.
      bool scriptTofu = false;
      const bool scriptTested =
        scriptChars.size() >= 2 && face.name != Paths::FontName::Mono;
      if (scriptTested) {
        scriptTofu = sameRaster(font, scriptChars[0], scriptChars[1]);
      }

      // AND WHAT THE INTERFACE MEASURES, which is a different call from the one
      // that draws. Every label in Deckboy is measured with TTF_GetStringSize
      // first and then ellipsized or clipped to fit its box. If measuring
      // disagrees with rasterising -- says a short label is enormous, or fails
      // outright -- the layout concludes nothing fits and draws nothing, on a
      // machine whose font is perfectly fine. That failure looks exactly like a
      // missing font and is not one.
      int measuredW = -1, measuredH = -1;
      const bool measured =
        deckboy::render::shaping::textSize(font, sample, 0, &measuredW, &measuredH);
      std::cout << "      open ok, rendered " << w << "x" << h
                << ", ink " << (lit > 0 ? "present" : "NONE")
                << (tofu ? ", GLYPHS NONE (every character drew the same box)" : "")
                << (scriptTofu ? ", CANNOT DRAW THIS LANGUAGE (its own name came"
                                 " out as identical boxes)" : "")
                << ", measured ";
      if (!measured) {
        std::cout << "FAILED -- " << SDL_GetError();
      } else {
        std::cout << measuredW << "x" << measuredH;
        if (measuredW != w || measuredH != h) {
          std::cout << "  <-- DISAGREES WITH THE RENDER";
        }
      }
      std::cout << "\n";
      if (w <= 0 || h <= 0 || lit == 0 || tofu || scriptTofu || !measured ||
          measuredW != w || measuredH != h) {
        ++failures;
      }
      SDL_DestroySurface(surface);
      TTF_CloseFont(font);
    }
    std::cout << "font-check: " << failures << (failures == 1 ? " failure\n" : " failures\n");
    return failures == 0 ? 0 : 1;
  }
