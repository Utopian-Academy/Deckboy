// ============================================================================
// app_output_egress.ipp — recording, streaming and the frames sent out.
//
// The recording's rate, codec and container; SRT/RTMP stream specs; the
// ffmpeg stream writer and its finalizers; output audio pipes; the preview
// tap, offscreen renderers and HDR readback; and sendOutputStreamFrame(),
// which hands each captured frame to the recorder and the stream.
//
// Part of class App — included inside the class body by app_output_mgmt.ipp,
// at the place these functions used to stand. Do NOT compile it separately.
// ============================================================================

  // The rate a RECORDING is written at. Stated explicitly, never inferred:
  // a deliverable has to land on the standard it claims, and "whatever the
  // operator's monitor refreshes at" is not a standard. 0 = follow programme.
  double recordingFps(double fpsHint) const {
    if (std::isfinite(project_.recordingFps) && project_.recordingFps > 1.0) {
      return std::clamp(project_.recordingFps, 1.0, 120.0);
    }
    return outputStreamFps(fpsHint);
  }

  // Is anything actually going OUT of the box right now — a recording, a
  // stream, NDI, DeckLink, Spout or ST 2110? While something is, the capture
  // path is on the critical path and the UI must not pace the loop.
  bool anyOutputEgressActive() const {
    for (const OutputTarget& out : project_.outputs) {
      if (!out.enabled) {
        continue;
      }
      if (out.streamEnabled || out.ndiEnabled || out.ndiKeyEnabled ||
          out.deckLinkEnabled || out.spoutEnabled || out.st2110Enabled) {
        return true;
      }
    }
    return false;
  }

  // Is an output window on a screen, waiting for that screen's refresh each
  // frame? Then it must be the ONLY wait in the loop. With the desk vsynced as
  // well, every pass waited for two screens; a 60 Hz desk beside a 59.94 Hz
  // output measured 57.4 fps on the output and 155 ms worst gaps (James's
  // machine, 2026-10-22, 0.99.417 and 0.99.418 alike), and any extra desk work
  // -- a 4K desk, the scopes -- pushed it down to 40.
  bool anyOutputWindowPresenting() {
    for (int i = 0; i < static_cast<int>(project_.outputs.size()); ++i) {
      if (!project_.outputs[i].enabled) continue;
      const OutputRuntime* runtime = runtimeForOutput(i);
      if (!runtime || !runtime->outputWindow || !runtime->outputRenderer) continue;
      if (SDL_GetWindowFlags(runtime->outputWindow) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED)) continue;
      return true;
    }
    return false;
  }

  // Should the take roll onto a new file now?
  //
  // Two operator-set caps (time and size), plus a hard ceiling that is not
  // optional. FAT32 -- which is what most USB media arrives formatted as --
  // cannot hold a file over 4GB, and the failure mode is losing the take at the
  // moment it crosses the line. Every hardware recorder segments for exactly
  // this reason; AJA does it at both the operator's cap and the filesystem's.
  // Rolling at 3.8GB costs nothing on NTFS or exFAT and saves the show on FAT32.
  bool shouldRollRecordingSegment(OutputRuntime& runtime) const {
    if (runtime.recordPacerStartMs == 0) {
      return false;
    }
    const Uint64 nowMs = SDL_GetTicks();
    const int minutes = std::clamp(project_.recordingSegmentMinutes, 0, 240);
    if (minutes > 0 &&
        (nowMs - runtime.recordPacerStartMs) >=
          static_cast<Uint64>(minutes) * 60000u) {
      return true;
    }
    // Size is a filesystem stat ON A FILE THE ENCODER IS ACTIVELY WRITING, so
    // it is deliberately infrequent: every five seconds, not every frame. Even
    // at DNxHR HQ rates it takes minutes to cover the gap between checks, and
    // this runs on the render thread where a stall costs frames.
    if (nowMs - runtime.lastSegmentSizeCheckMs < 5000) {
      return false;
    }
    runtime.lastSegmentSizeCheckMs = nowMs;
    constexpr std::uintmax_t kFat32Ceiling =
      static_cast<std::uintmax_t>(3800) * 1024u * 1024u;
    const std::uintmax_t cap =
      project_.recordingSegmentMegabytes > 0
        ? std::min<std::uintmax_t>(
            static_cast<std::uintmax_t>(project_.recordingSegmentMegabytes) * 1024u * 1024u,
            kFat32Ceiling)
        : kFat32Ceiling;
    return recordingBytesOnDisk() >= cap;
  }

  // What a disk has left, asked by a worker: a network drive can take seconds
  // to answer. DECKBOY_TEST_DISK_FREE_GB stands in for it, for the checks.
  static std::optional<std::uintmax_t> diskFreeBytes(const fs::path& folder) {
    if (const char* fake = std::getenv("DECKBOY_TEST_DISK_FREE_GB"); fake && *fake) {
      return static_cast<std::uintmax_t>(std::max(0.0, deckboy::core::utils::finiteAtofD(fake)) * 1e9);
    }
    std::error_code ec;
    const auto space = fs::space(folder, ec);
    if (ec) return std::nullopt;
    return space.available;
  }

  // A RECORDING THAT RUNS THE DISK OUT is stopped just before it does, the way
  // the operator would stop it, so the file is closed whole. Left alone, the
  // encoder failed on its last write and Deckboy started a new, empty take
  // every second and a half after it. Said once well ahead: under ten minutes
  // at the rate this take is growing, or under 2 GB.
  // begun: the take holds its first half second. Stopped before that, it left
  // an empty file behind; only a disk with no room even for that stops it.
  void watchRecordingDisk(Uint64 nowMs, bool begun) {
    if (recordDisk_.take != recordingStartedMs_) {
      recordDisk_.take = recordingStartedMs_;
      recordDisk_.warned = false;
      recordDisk_.askedMs = 0;
      recordDisk_.bytes = 0;
    }
    if (recordDisk_.answer.valid()) {
      if (recordDisk_.answer.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
      const RecordDisk::Reading now = recordDisk_.answer.get();
      if (now.take != recordDisk_.take || !now.free) return;
      // Bytes a second since the last look. A new segment starts from nothing.
      const double seconds = static_cast<double>(now.atMs - recordDisk_.bytesAtMs) / 1000.0;
      const double rate = recordDisk_.bytes > 0 && now.bytes > recordDisk_.bytes && seconds > 0.5
        ? static_cast<double>(now.bytes - recordDisk_.bytes) / seconds : 0.0;
      recordDisk_.bytes = now.bytes;
      recordDisk_.bytesAtMs = now.atMs;
      const double left = static_cast<double>(*now.free);
      char text[32];
      std::snprintf(text, sizeof(text), "%.1f GB", left / 1e9);
      if (left < std::max(200.0e6, rate * 12.0)) {
        if (!begun && left > 50.0e6) {
          recordDisk_.askedMs = 0;   // ask again at the next picture
          return;
        }
        std::cerr << "record-disk: stopped with " << text << " left" << std::endl;
        toggleRecording();
        showLog("RECORD DISK", std::string("stopped, ") + text + " left");
        triggerToastTranslated(deckboy::core::i18n::translate("RECORDING STOPPED") + " - " +
                                 deckboy::core::i18n::translate("the disk is full"), ToastKind::Warning, kToastReadableMs);
        return;
      }
      if (!recordDisk_.warned && (left < 2.0e9 || left < rate * 600.0)) {
        recordDisk_.warned = true;
        std::cerr << "record-disk: " << text << " left" << std::endl;
        showLog("RECORD DISK", std::string(text) + " left");
        triggerToastTranslated(deckboy::core::i18n::translate("little room for recordings") + " - " + text,
                               ToastKind::Warning, kToastReadableMs);
      }
      return;
    }
    if (lastRecordingPath_.empty() || (recordDisk_.askedMs != 0 && nowMs - recordDisk_.askedMs < 5000)) return;
    recordDisk_.askedMs = nowMs;
    recordDisk_.answer = std::async(std::launch::async,
      [path = fs::path(lastRecordingPath_), nowMs, take = recordDisk_.take]() -> RecordDisk::Reading {
        std::error_code ec;
        const auto bytes = fs::file_size(path, ec);
        return {take, nowMs, ec ? 0 : bytes, diskFreeBytes(path.parent_path())};
      });
  }

  // Rewrite a finished recording from fragmented into an ordinary MP4/MOV.
  //
  // Fragmented is what makes a killed or crashed encoder still leave a playable
  // file, and that is worth keeping. But a fragmented file is awkward
  // downstream: browsers cannot show its duration, seeking misbehaves in some
  // players, and plenty of editors reject it outright. OBS solved this with
  // what they call hybrid MP4 -- fragmented while recording, rewritten to a
  // normal file at stop. This is the same trade done with a stream copy, so it
  // costs seconds and not a single re-encoded pixel.
  //
  // Detached: a long take takes a moment to rewrite and the operator must not
  // wait for it. The original is only replaced once the rewrite has succeeded
  // and produced a non-empty file, so a failure here can never cost the take.
  //
  // Quitting waits a few seconds for it (finishTakeRewrites), then gives it up:
  // the take stays as it was recorded, and no half copy is left beside it.
  struct TakeRewrites {
    std::mutex mutex;
    std::condition_variable done;
    int running = 0;
    std::atomic<bool> giveUp {false};
  };
  // Never destroyed: the threads are detached.
  static TakeRewrites& takeRewrites() {
    static TakeRewrites* const all = new TakeRewrites;
    return *all;
  }
  static void finishTakeRewrites() {
    TakeRewrites& all = takeRewrites();
    std::unique_lock<std::mutex> lock(all.mutex);
    const auto none = [&] { return all.running == 0; };
    if (all.done.wait_for(lock, std::chrono::seconds(4), none)) return;
    all.giveUp.store(true);
    all.done.wait_for(lock, std::chrono::seconds(2), none);
  }

  void queueRecordingRemux(const std::string& path) {
    if (path.empty()) {
      return;
    }
    {
      std::lock_guard<std::mutex> lock(takeRewrites().mutex);
      ++takeRewrites().running;
    }
    std::thread([path]() {
      deckboyReleaseSdlStateAtThreadExit();
      struct Over {
        ~Over() {
          std::lock_guard<std::mutex> lock(takeRewrites().mutex);
          --takeRewrites().running;
          takeRewrites().done.notify_all();
        }
      } over;
      std::error_code ec;
      const fs::path src(path);
      const auto originalSize = fs::file_size(src, ec);
      if (ec || originalSize == 0) return;
      const auto originalTime = fs::last_write_time(src, ec);
      if (ec) return;
      // The rewrite is a second copy until it is done: without room for both,
      // the take stays as it is, which plays, and the disk isn't filled for it.
      if (const auto room = diskFreeBytes(src.parent_path()); room && *room < originalSize + 500000000u) {
        SDL_Log("record: no room to rewrite %s; kept as it was recorded", path.c_str());
        return;
      }
      // Each rewrite has its own temporary sibling. A second take or a
      // previous failed rename must not reuse a still-running rewrite's file.
      static std::atomic<std::uint64_t> remuxSerial {0};
      const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
      const fs::path tmp = fs::path(src).replace_extension(
        ".remux-" + std::to_string(stamp) + "-" + std::to_string(remuxSerial.fetch_add(1, std::memory_order_relaxed)) +
        src.extension().string());
      const std::vector<std::string> args {
        "ffmpeg", "-hide_banner", "-loglevel", "error", "-nostdin",
        "-y", "-i", path,
        // Automatic selection can discard sound tracks. Copy every video,
        // sound and subtitle stream explicitly. The MP4/MOV muxer regenerates
        // its tmcd track from the copied video timecode metadata; mapping
        // the old data track itself fails on MP4 ("codec none").
        "-map", "0:v?", "-map", "0:a?", "-map", "0:s?",
        "-map_metadata", "0", "-c", "copy",
        // Index at the FRONT, which is what makes the file seek instantly and
        // is the whole point of the rewrite.
        "-movflags", "+faststart",
        tmp.string()
      };
      if (!runCaptured(args, 0, &takeRewrites().giveUp).ok()) {
        fs::remove(tmp, ec);
        return;   // keep the fragmented original; it is still playable
      }
      const auto rewrittenSize = fs::file_size(tmp, ec);
      if (ec || rewrittenSize == 0 || !fs::is_regular_file(tmp, ec) || ec) {
        fs::remove(tmp, ec);
        return;
      }
      // A take changed or removed while rewriting is not ours to replace.
      // Keep the finished rewrite beside it so the operator can recover it.
      const auto currentSize = fs::file_size(src, ec);
      if (ec || currentSize != originalSize) {
        SDL_Log("record: original changed while rewriting; completed copy kept at %s", tmp.string().c_str());
        return;
      }
      const auto currentTime = fs::last_write_time(src, ec);
      if (ec || currentTime != originalTime) {
        SDL_Log("record: original changed while rewriting; completed copy kept at %s", tmp.string().c_str());
        return;
      }
      // NEVER remove the original first: a rename can fail independently
      // after a successful remove (lock, permission or media error).
      // The same-directory rename either replaces the whole file or keeps both.
      if (!deckboy::core::replacePreparedFileAtomically(tmp, src, 4)) {
        SDL_Log("record: could not install completed rewrite; original kept at %s and copy kept at %s",
                path.c_str(), tmp.string().c_str());
      }
    }).detach();
  }

  // ── Recording codec ────────────────────────────────────────────────────────
  static std::string normalizeRecordingCodec(std::string token) {
    token = toLower(trim(token));
    static const std::set<std::string> known {
      "h264", "hevc",
      "prores_proxy", "prores_lt", "prores_422", "prores_hq", "prores_4444",
      "dnxhr_lb", "dnxhr_sq", "dnxhr_hq", "dnxhr_hqx"
    };
    return known.count(token) ? token : std::string("h264");
  }

  static bool recordingCodecIsProRes(const std::string& c) {
    return c.rfind("prores", 0) == 0;
  }
  static bool recordingCodecIsDnx(const std::string& c) {
    return c.rfind("dnxhr", 0) == 0;
  }

  // The container a codec has to live in. ProRes and DNxHR are QuickTime-native
  // and an .mp4 wrapper is exactly the kind of file an edit suite bounces.
  std::string recordingContainerExtension() const {
    const std::string c = normalizeRecordingCodec(project_.recordingCodec);
    return (recordingCodecIsProRes(c) || recordingCodecIsDnx(c)) ? ".mov" : ".mp4";
  }

  // Encoder arguments for the chosen codec. ProRes profile numbers follow
  // prores_ks: 0 proxy, 1 LT, 2 standard(422), 3 HQ, 4 4444.
  std::vector<std::string> recordingCodecArgs() const {
    const std::string c = normalizeRecordingCodec(project_.recordingCodec);
    // Keep mezzanine codecs off the hardware-query path altogether.
    if (recordingCodecIsProRes(c) || recordingCodecIsDnx(c)) return deckboy::egress_codec::recordingArgs(c, {});
    const std::string hardware = hardwareEncoderFor(c == "hevc" ? HardwareCodec::Hevc10 : HardwareCodec::H264);
    return deckboy::egress_codec::recordingArgs(c, hardware);
  }

  // HDR recording: a 10-bit codec carrying HDR10. ProRes (10-bit 4:2:2 or
  // 4:4:4) and DNxHR HQX are 10-bit already and keep the operator's choice;
  // H.264 and HEVC become HEVC Main10 with HDR10 signalling (H.264 HDR is not a
  // thing players honour). The mastering display is given as BT.2020 at 1000
  // nits, the common default; MaxCLL/MaxFALL are left unknown (0) rather than
  // guessed. HLG carries no static metadata: it is relative to the display by
  // design, so it is tagged and nothing more.
  // THE GRAPHICS CARD'S ENCODER for a take, when this machine has one that
  // works (ffmpegHardwareEncoder: tested at launch on a worker, by encoding a
  // frame). Empty means the CPU: no such encoder, the test not finished yet,
  // or one that refused a take this session (hardwareEncoderRefused_).
  // MEASURED (RTX 4070 laptop, 4K50 from the same rgb48 + zscale input):
  // libx265 veryfast 25 fps on its own and about 5 inside a running show --
  // an HDR stream that falls further behind every second -- against NVENC's
  // 72. And software x264 cannot hold a broadcast rate beside a 4K programme
  // either: at 1080p50 it fell behind, built a backlog and the take was
  // truncated when the muxer closed (601 frames delivered, 100 in the file).
  std::string hardwareEncoderFor(HardwareCodec codec) const {
    if (hardwareEncoderRefused_) return std::string();
    const HardwareEncoderAnswer answer = ffmpegHardwareEncoder(codec);
    return answer.ready ? answer.name : std::string();
  }

  static bool encoderIsHardware(const std::string& encoder) {
    return deckboy::egress_codec::isHardware(encoder);
  }

  std::vector<std::string> hdrRecordingCodecArgs(bool hlg, bool stream = false) const {
    const std::string c = normalizeRecordingCodec(project_.recordingCodec);
    // A STREAM is HEVC Main10 whatever the recording codec says: ProRes over
    // SRT or RTMP is not a thing anything receives.
    if (!stream && (recordingCodecIsProRes(c) || c == "dnxhr_hqx")) {
      return recordingCodecArgs();
    }
    // The colour tags go into the VUI from the -color_* options the caller
    // adds; HDR10's mastering metadata is x265's alone, and optional.
    const std::string hardware = hardwareEncoderFor(HardwareCodec::Hevc10);
    return deckboy::egress_codec::hdrArgs(hlg, stream, hardware);
  }

  // Mezzanine codecs are CONSTANT quality by profile -- a bitrate ceiling is
  // meaningless and ffmpeg rejects some of these combinations outright.
  bool recordingCodecUsesBitrate() const {
    const std::string c = normalizeRecordingCodec(project_.recordingCodec);
    return !recordingCodecIsProRes(c) && !recordingCodecIsDnx(c);
  }

  // ── Broadcast rates are RATIONAL ───────────────────────────────────────────
  // 23.976, 29.97 and 59.94 are 24000/1001, 30000/1001 and 60000/1001. Writing
  // them as two-decimal strings ("23.98", "29.97") is close but WRONG: 23.98
  // against 23.976023976 drifts about 0.6 seconds an hour, which is nothing to
  // a viewer and fatal to anything conformed against timecode. ffmpeg accepts
  // the exact ratio, so give it the exact ratio.
  static std::string exactRateToken(double fps) {
    struct Known { double value; const char* token; };
    static const Known table[] = {
      {24000.0 / 1001.0, "24000/1001"},
      {30000.0 / 1001.0, "30000/1001"},
      {60000.0 / 1001.0, "60000/1001"},
      {120000.0 / 1001.0, "120000/1001"},
    };
    for (const Known& k : table) {
      // Generous window: the operator may have typed 23.98, 23.976 or 23.9760.
      if (std::fabs(fps - k.value) < 0.02) {
        return k.token;
      }
    }
    std::ostringstream out;
    if (std::fabs(fps - std::lround(fps)) < 1e-6) {
      out << std::lround(fps);        // 25, 30, 50 -- no spurious decimals
    } else {
      out << std::fixed << std::setprecision(6) << fps;
    }
    return out.str();
  }

  // True when the rate is one of the NTSC fractional family, which is the only
  // case where drop-frame timecode means anything.
  static bool rateIsFractional(double fps) {
    return std::fabs(fps - std::lround(fps)) > 1e-6;
  }

  // Drop-frame skips two timecode NUMBERS at the top of every minute except
  // every tenth, so the count tracks wall clock at 29.97/59.94. No video frame
  // is ever lost -- only labels. At an integer rate it is meaningless, and AJA
  // resolves it exactly this way: auto-select by the detected rate.
  bool recordingUsesDropFrame(double rate) const {
    const std::string mode = toLower(trim(project_.recordingTimecodeDropFrame));
    if (mode == "df")  return rateIsFractional(rate);
    if (mode == "ndf") return false;
    return rateIsFractional(rate);
  }

  // The timecode stamped onto the take. Separator carries the DF/NDF flag:
  // ';' before the frames field means drop-frame, ':' means non-drop. That is
  // the SMPTE convention and what ffmpeg's tmcd writer reads.
  // ---- SMPTE timecode arithmetic ------------------------------------------
  // Needed because a SEGMENTED recording must carry CONTINUOUS timecode. Each
  // segment is a fresh encoder invocation with its own -timecode, and every one
  // of them was handed the same start value -- so rolling a take into four
  // files gave four files all starting at 00:00:00:00, which cannot be laid end
  // to end or conformed against a running order. Segmentation exists for long
  // takes; long takes are exactly the ones that get conformed.
  //
  // Drop-frame is a renumbering, never a dropped picture: at 29.97 and 59.94 it
  // skips two frame NUMBERS (four at 59.94) at the top of each minute except
  // every tenth, so the count keeps pace with the wall clock.
  static int timecodeNominalRate(double rate) {
    return std::max(1, static_cast<int>(std::lround(rate)));
  }

  static std::uint64_t timecodeToFrames(int hh, int mm, int ss, int ff,
                                        double rate, bool dropFrame) {
    const int nominal = timecodeNominalRate(rate);
    std::int64_t frames = static_cast<std::int64_t>(hh) * nominal * 3600 +
                          static_cast<std::int64_t>(mm) * nominal * 60 +
                          static_cast<std::int64_t>(ss) * nominal + ff;
    if (dropFrame) {
      const std::int64_t dropPerMinute = 2 * (nominal / 30);
      const std::int64_t totalMinutes = static_cast<std::int64_t>(hh) * 60 + mm;
      frames -= dropPerMinute * (totalMinutes - totalMinutes / 10);
    }
    return static_cast<std::uint64_t>(std::max<std::int64_t>(0, frames));
  }

  static void framesToTimecode(std::uint64_t frameNumber, double rate, bool dropFrame,
                               int& hh, int& mm, int& ss, int& ff) {
    const int nominal = timecodeNominalRate(rate);
    std::uint64_t frames = frameNumber;
    if (dropFrame) {
      const std::uint64_t dropPerMinute = 2u * static_cast<std::uint64_t>(nominal / 30);
      const std::uint64_t framesPerTenMinutes =
        static_cast<std::uint64_t>(nominal) * 600u - 9u * dropPerMinute;
      const std::uint64_t framesPerMinute =
        static_cast<std::uint64_t>(nominal) * 60u - dropPerMinute;
      const std::uint64_t tens = frames / framesPerTenMinutes;
      const std::uint64_t rest = frames % framesPerTenMinutes;
      frames += dropPerMinute * 9u * tens;
      if (rest >= dropPerMinute) {
        frames += dropPerMinute * ((rest - dropPerMinute) / framesPerMinute);
      }
    }
    const std::uint64_t n = static_cast<std::uint64_t>(nominal);
    ff = static_cast<int>(frames % n);
    ss = static_cast<int>((frames / n) % 60u);
    mm = static_cast<int>((frames / (n * 60u)) % 60u);
    hh = static_cast<int>((frames / (n * 3600u)) % 24u);
  }

  std::string recordingStartTimecode(double rate,
                                     std::uint64_t offsetFrames = 0) const {
    int hh = 0, mm = 0, ss = 0, ff = 0;
    if (toLower(trim(project_.recordingTimecodeMode)) == "timeofday") {
      const std::time_t now = std::time(nullptr);
      if (std::tm* lt = std::localtime(&now)) {
        hh = lt->tm_hour; mm = lt->tm_min; ss = lt->tm_sec;
      }
    } else {
      const std::string& s = project_.recordingTimecodeStart;
      if (std::sscanf(s.c_str(), "%d:%d:%d:%d", &hh, &mm, &ss, &ff) != 4) {
        hh = mm = ss = ff = 0;
      }
    }
    const int maxFrame = timecodeNominalRate(rate) - 1;
    hh = std::clamp(hh, 0, 23);
    mm = std::clamp(mm, 0, 59);
    ss = std::clamp(ss, 0, 59);
    ff = std::clamp(ff, 0, maxFrame);
    const bool df = recordingUsesDropFrame(rate);
    if (offsetFrames > 0) {
      // A SEGMENT's start is the take's start plus everything already written.
      framesToTimecode(timecodeToFrames(hh, mm, ss, ff, rate, df) + offsetFrames,
                       rate, df, hh, mm, ss, ff);
    }
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d%c%02d",
                  hh, mm, ss, df ? ';' : ':', ff);
    return buf;
  }

  // Human-readable recording standard, for toasts, STATUS and the settings UI.
  std::string recordingFormatLabel() const {
    std::string raster = (project_.recordingWidth > 0 && project_.recordingHeight > 0)
      ? (std::to_string(project_.recordingWidth) + "x" +
         std::to_string(project_.recordingHeight))
      : std::string("programme");
    std::string rate;
    if (std::isfinite(project_.recordingFps) && project_.recordingFps > 1.0) {
      char buf[32];
      // 23.98/29.97/59.94 must not be rounded away in the label; a trailing
      // ".00" on an integer rate is noise.
      const double r = project_.recordingFps;
      if (std::fabs(r - std::lround(r)) < 0.005) {
        std::snprintf(buf, sizeof(buf), "%ld", std::lround(r));
      } else {
        std::snprintf(buf, sizeof(buf), "%.2f", r);
      }
      rate = buf;
    } else {
      rate = "programme";
    }
    return raster + " @ " + rate;
  }

  // How many frames wait for this output's encoder now; 0 with none running.
  std::size_t encoderFramesBehind(int outputIndex) const {
    const OutputRuntime* runtime = runtimeForOutput(outputIndex);
    if (!runtime || !runtime->streamWriter) return 0;
    std::lock_guard<std::mutex> lock(runtime->streamWriter->mutex);
    return runtime->streamWriter->queue.size();
  }

  // What the stream is DOING, in one line: rate, throughput, uptime, losses.
  //
  // Deliberately the measured numbers rather than the configured ones. A panel
  // that reads back the settings you typed cannot tell you the stream is in
  // trouble, and this one is here precisely for the moments when it is.
  std::string outputStreamTelemetryLine(int outputIndex) const {
    const OutputRuntime* runtime = runtimeForOutput(outputIndex);
    if (!runtime || !runtime->streamWriter || runtime->streamStartedAtMs == 0) {
      return {};
    }
    std::uint64_t written = 0, dropped = 0;
    {
      std::lock_guard<std::mutex> lock(runtime->streamWriter->mutex);
      written = runtime->streamWriter->packetsWritten;
      dropped = runtime->streamWriter->packetsDropped;
    }
    const Uint64 upMs = SDL_GetTicks() - runtime->streamStartedAtMs;
    const int secs = static_cast<int>(upMs / 1000) % 60;
    const int mins = static_cast<int>(upMs / 60000) % 60;
    const int hours = static_cast<int>(upMs / 3600000);
    char buf[160];
    if (hours > 0) {
      std::snprintf(buf, sizeof(buf), "%.1f fps   up %d:%02d:%02d   %llu sent   %llu dropped",
                    runtime->streamMeasuredKbps, hours, mins, secs,
                    static_cast<unsigned long long>(written),
                    static_cast<unsigned long long>(dropped));
    } else {
      std::snprintf(buf, sizeof(buf), "%.1f fps   up %d:%02d   %llu sent   %llu dropped",
                    runtime->streamMeasuredKbps, mins, secs,
                    static_cast<unsigned long long>(written),
                    static_cast<unsigned long long>(dropped));
    }
    return buf;
  }

  // THE PICTURE THE WEB MONITOR ENCODES: the operator's maximum, eased down
  // when this computer has shown it cannot keep up (stepDownWebEncode).
  int webEncodeHeight() const {
    int h = (project_.webMonitorMaxHeight == 720 || project_.webMonitorMaxHeight == 1440 ||
             project_.webMonitorMaxHeight == 2160) ? project_.webMonitorMaxHeight : 1080;
    if (webEncodeEase_ >= 3) h = std::min(h, 540);
    else if (webEncodeEase_ >= 2) h = std::min(h, 720);
    return h;
  }

  // One step lighter: the fastest encoder preset first (a slightly softer
  // picture), then 720p, then 540p. Each step says so. Reset when the
  // operator changes the quality or turns the monitor on.
  void stepDownWebEncode() {
    if (webEncodeEase_ >= 3) return;
    ++webEncodeEase_;
    triggerToast(webEncodeEase_ == 1
                   ? "web monitor: this computer is behind - using a lighter encoder"
                   : "web monitor: this computer is behind - sending " +
                       std::to_string(webEncodeHeight()) + "p",
                 ToastKind::Warning, kToastReadableMs);
    webMonitorDirSyncedMs_ = 0;
  }

  // The refresh of the display an output is on, exact for 59.94 and 29.97
  // (SDL's rational rate); a stream or recording output, which has no display,
  // takes the one of the output it mirrors. 0 when nobody knows.
  double outputDisplayRefreshHz(int outputIndex) const {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) return 0.0;
    const OutputTarget& out = project_.outputs[static_cast<std::size_t>(outputIndex)];
    // NO SCREEN: its own rate, the one it is paced to.
    if (out.noScreen && normalizeOutputType(out.outputType) != "stream") return noScreenRateHz(out);
    if (normalizeOutputType(out.outputType) == "stream") {
      const int mirror = out.mirrorSourceOutputIndex;
      if (mirror < 0 || mirror == outputIndex || mirror >= static_cast<int>(project_.outputs.size())) return 0.0;
      outputIndex = mirror;
    }
    const int displayCount = deckboyGetNumVideoDisplays();
    if (displayCount <= 0) return 0.0;
    const int displayIndex = std::clamp(outputDisplayIndex(outputIndex), 0, displayCount - 1);
    const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(deckboyDisplayIdFromIndex(displayIndex));
    if (!mode) return 0.0;
    if (mode->refresh_rate_numerator > 0 && mode->refresh_rate_denominator > 0) {
      return static_cast<double>(mode->refresh_rate_numerator) / mode->refresh_rate_denominator;
    }
    return mode->refresh_rate > 0.0f ? static_cast<double>(mode->refresh_rate) : 0.0;
  }

  double outputStreamFps(double fpsHint) const {
    if (std::isfinite(project_.outputRefreshRateHz) && project_.outputRefreshRateHz > 1.0) {
      return std::clamp(project_.outputRefreshRateHz, 1.0, 120.0);
    }
    if (std::isfinite(fpsHint) && fpsHint > 1.0) {
      return std::clamp(fpsHint, 1.0, 120.0);
    }
    return 30.0;
  }

  void clearDeckStreamAudioBuffers() {
    deckAudioRing_.clear(project_.decks.size());
  }

  std::vector<int> streamAudioDecksForOutput(int outputIndex) const {
    std::vector<int> deckIndices;
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size()) || project_.decks.empty()) {
      return deckIndices;
    }
    int routedOutputIndex = outputIndex;
    const OutputTarget& output = project_.outputs[outputIndex];
    if (output.mirrorSourceOutputIndex >= 0 &&
        output.mirrorSourceOutputIndex < static_cast<int>(project_.outputs.size())) {
      routedOutputIndex = output.mirrorSourceOutputIndex;
    }
    // A lane in place of its playlist: an output playing a cue of its own
    // (per-cue output) records and sends that cue's sound, as it shows its
    // picture.
    for (const auto& entry : outputSourceEntries(routedOutputIndex)) {
      if ((entry.second >= 0 && entry.second < static_cast<int>(project_.decks.size())) ||
          isLaneIndex(entry.second)) {
        deckIndices.push_back(entry.second);
      }
    }
    if (deckIndices.empty()) {
      int hostDeck = std::clamp(project_.outputs[routedOutputIndex].hostDeckIndex, 0,
                                static_cast<int>(project_.decks.size()) - 1);
      deckIndices.push_back(hostDeck);
    }
    std::sort(deckIndices.begin(), deckIndices.end());
    deckIndices.erase(std::unique(deckIndices.begin(), deckIndices.end()), deckIndices.end());
    return deckIndices;
  }

  // Merge the operator's SRT settings into the destination URL as query
  // parameters. Until now these could only be set by hand-typing a query
  // string, which is not a thing to ask of someone mid-show.
  //
  // ANYTHING ALREADY PRESENT IN THE URL WINS — shows that were configured the
  // old way (and receiver-specific keys Deckboy has no field for) must keep
  // working untouched.
  std::string applySrtUrlParameters(const OutputTarget& output, std::string url) const {
    if (normalizeOutputStreamProtocol(output.streamProtocol) != "srt") {
      return url;
    }
    const std::string existing = url.find('?') != std::string::npos
      ? toLower(url.substr(url.find('?') + 1)) : std::string();
    auto hasParam = [&](const std::string& keyName) {
      return existing.find(keyName + "=") != std::string::npos;
    };
    std::vector<std::pair<std::string, std::string>> params;
    if (!hasParam("mode")) {
      params.emplace_back("mode", output.srtMode == "listener" ? "listener" : "caller");
    }
    if (!hasParam("transtype")) {
      params.emplace_back("transtype", "live");
    }
    if (!hasParam("latency")) {
      // ffmpeg's SRT latency is in MICROseconds.
      params.emplace_back("latency",
                          std::to_string(std::clamp(output.srtLatencyMs, 20, 8000) * 1000));
    }
    const std::string passphrase = trim(output.srtPassphrase);
    // SRT rejects passphrases shorter than 10 characters outright, so a short
    // one would silently kill the connection rather than stream unencrypted.
    if (!passphrase.empty() && passphrase.size() >= 10 && !hasParam("passphrase")) {
      params.emplace_back("passphrase", passphrase);
    }
    const std::string streamId = trim(output.srtStreamId);
    if (!streamId.empty() && !hasParam("streamid")) {
      params.emplace_back("streamid", streamId);
    }
    for (const auto& [k, v] : params) {
      url += (url.find('?') == std::string::npos) ? '?' : '&';
      url += k + "=" + v;
    }
    return url;
  }

  // True when the SRT passphrase is set but too short for SRT to accept.
  // Surfaced in the UI rather than left to fail as a mystery connection error.
  bool srtPassphraseTooShort(const OutputTarget& output) const {
    const std::string p = trim(output.srtPassphrase);
    return !p.empty() && p.size() < 10;
  }

  // ── Stream destinations ────────────────────────────────────────────────────
  // Streaming is not a property of "whichever output is focused" — it carries
  // the programme, and an operator wants SRT and RTMP configured side by side
  // and able to run at the same time. Each protocol therefore gets its OWN
  // dedicated stream output, found by protocol and created on demand.
  //
  // This reuses the existing per-output stream runtime rather than adding a
  // second streaming system: a stream OutputTarget already spawns an encoder
  // fed from the programme composite, so two of them is genuinely two streams.
  int findStreamOutputForProtocol(const std::string& protocol) const {
    const std::string wanted = normalizeOutputStreamProtocol(protocol);
    for (std::size_t i = 0; i < project_.outputs.size(); ++i) {
      const OutputTarget& out = project_.outputs[i];
      if (normalizeOutputType(out.outputType) == "stream" &&
          normalizeOutputStreamProtocol(out.streamProtocol) == wanted) {
        return static_cast<int>(i);
      }
    }
    return -1;
  }

  // WHICH OUTPUT IS "THE PROGRAMME" for something that wants to copy it.
  //
  // The first window output, because that is the one an audience is looking
  // at; a show made only of streams falls back to the first output that is
  // not the one asking. -1 means there is nothing to mirror, which a caller
  // must treat as "render your own".
  int primaryProgrammeOutputIndex(int excludingIndex) const {
    for (int i = 0; i < static_cast<int>(project_.outputs.size()); ++i) {
      if (i == excludingIndex) {
        continue;
      }
      if (normalizeOutputType(project_.outputs[i].outputType) == "window") {
        return i;
      }
    }
    for (int i = 0; i < static_cast<int>(project_.outputs.size()); ++i) {
      if (i != excludingIndex) {
        return i;
      }
    }
    return -1;
  }

  // Created only when the operator actually turns a destination on, so an
  // untouched show never accumulates phantom outputs.
  int ensureStreamOutputForProtocol(const std::string& protocol) {
    const std::string wanted = normalizeOutputStreamProtocol(protocol);
    int existing = findStreamOutputForProtocol(wanted);
    if (existing >= 0) {
      return existing;
    }
    int previousFocus = project_.focusedOutputIndex;
    int index = addOutput(project_.focusedDeckIndex, "stream");
    if (index < 0 || index >= static_cast<int>(project_.outputs.size())) {
      return -1;
    }
    OutputTarget& out = project_.outputs[index];
    out.streamProtocol = wanted;
    out.name = (wanted == "srt")  ? "SRT Stream"
             : (wanted == "file") ? "Program Recording"
             : (wanted == "web")  ? "Web (with sound)"
                                  : "RTMP Stream";
    out.streamUrl = defaultOutputStreamUrl(wanted, index);
    out.streamEnabled = false;   // configured, not yet live
    out.enabled = false;
    // IT RECORDS THE PROGRAMME, NOT A DECK.
    //
    // This output was created hosting whatever deck happened to be focused,
    // and then recorded that deck alone for the rest of the session. On a
    // single-deck show the two were the same thing and nobody could tell.
    // With Super Deckboy they are not: an operator with a lower-thirds
    // playlist layered over a camera would record the camera, and a file
    // named "Program Recording" that does not contain the programme is the
    // worst kind of wrong -- it is only discovered afterwards.
    //
    // Mirroring is how a stream output already says "show what that one
    // shows", layer stack included, so it costs no new path.
    out.mirrorSourceOutputIndex = primaryProgrammeOutputIndex(index);
    // addOutput focuses what it creates; the Streaming page is not an output
    // picker, so put the operator's focus back where it was.
    project_.focusedOutputIndex = std::clamp(previousFocus, 0,
                                             static_cast<int>(project_.outputs.size()) - 1);
    markProjectDirty();
    return index;
  }

  std::string buildOutputStreamSpec(int outputIndex, int width, int height, double fpsHint) const {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) {
      return {};
    }
    const OutputTarget& output = project_.outputs[outputIndex];
    std::string protocol = normalizeOutputStreamProtocol(output.streamProtocol);
    const bool toWeb = outputStreamProtocolIsWeb(protocol);
    std::string url = trim(output.streamUrl);
    if (url.empty()) {
      url = defaultOutputStreamUrl(protocol, outputIndex);
    }
    std::string key = trim(output.streamKey);
    if (!key.empty() && outputStreamProtocolIsRtmp(protocol)) {
      if (url.back() != '/') url += '/';
      url += key;
    }
    url = applySrtUrlParameters(output, url);
    int bitrateKbps = std::clamp(output.streamBitrateKbps, 500, 50000);
    if (toWeb) {
      const int maxHeight = webEncodeHeight();
      const int qualityFloorKbps = maxHeight >= 2160 ? 30000
                                  : maxHeight >= 1440 ? 16000
                                  : maxHeight >= 1080 ? 8000 : 4000;
      bitrateKbps = std::max(bitrateKbps, qualityFloorKbps);
    }
    double fps = outputStreamProtocolIsFile(protocol)
      ? recordingFps(fpsHint) : outputStreamFps(fpsHint);
    std::string colorSpace = normalizeOutputColorSpace(output.outputColorSpace);
    std::ostringstream spec;
    spec << protocol << '|'
         << url << '|'
         << width << 'x' << height << '|'
         << std::fixed << std::setprecision(2) << fps << '|'
         << bitrateKbps << '|'
         << (toWeb ? webEncodeHeight() * 10 + webEncodeEase_ : 0) << '|'
         << colorSpace << '|';
    // An HDR recording is fed the compositor's raster, so a change of THAT
    // has to restart the encoder too: frames of one size down a pipe opened
    // for another are a sheared picture (measured, the first HDR take).
    if (hdrRecordingFor(outputIndex)) {
      const OutputRuntime& rt = outputRuntimes_[static_cast<std::size_t>(hdrRecordingSource(outputIndex))];
      // ...and so does a change of signal, or the file's tags would lie.
      spec << "hdr" << rt.compositorWidth << 'x' << rt.compositorHeight
           << (hdrSignalHlg(hdrRecordingSource(outputIndex)) ? "hlg" : "pq");
    } else {
      spec << "sdr";
    }
    return spec.str();
  }

  // A recording records HDR -- HEVC Main10 (or the chosen 10-bit mezzanine)
  // in PQ BT.2020 -- when the picture it records is HDR: its own output, or
  // the output it mirrors (the usual case: the recording mirrors Output 1).
  // It reads THAT output's float compositor. The recording output's own
  // renderer is a different GPU device, so it cannot take a zero-copy HDR
  // frame and composites the SDR conversion instead -- measured, a first HDR
  // recording of its own compositor had every highlight clipped at 203 nits.
  int hdrRecordingSource(int outputIndex) const {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size()) ||
        outputIndex >= static_cast<int>(outputRuntimes_.size())) return -1;
    const OutputTarget& out = project_.outputs[static_cast<std::size_t>(outputIndex)];
    // A file or a stream (SRT, RTMP). Not the Web Monitor: a browser's
    // MediaSource wants H.264 8-bit, and that is what it gets.
    if (outputStreamProtocolIsWeb(normalizeOutputStreamProtocol(out.streamProtocol))) return -1;
    const int mirror = out.mirrorSourceOutputIndex;
    if (mirror >= 0 && mirror < static_cast<int>(outputRuntimes_.size()) &&
        outputRuntimes_[static_cast<std::size_t>(mirror)].hdr &&
        outputRuntimes_[static_cast<std::size_t>(mirror)].compositorTexture) {
      return mirror;
    }
    return outputRuntimes_[static_cast<std::size_t>(outputIndex)].hdr ? outputIndex : -1;
  }
  bool hdrRecordingFor(int outputIndex) const {
    return hdrRecordingSource(outputIndex) >= 0;
  }

  // Turn the operator's recording NAME into a real path, stamped with the
  // start time. Two invariants:
  //   1. A recording never overwrites a previous take. The operator is running
  //      a live show; losing the last one to a same-named restart is not a
  //      recoverable mistake.
  //   2. It never writes inside a macOS .app bundle. A bare name lands in
  //      recordings/ beside the show, or in stateDir() when no show is open --
  //      the same rule the converted-media cache follows.
  // An absolute path from the operator is honoured as-is, minus the stamp.
  // ---- Program recording ---------------------------------------------------
  // Recording IS a stream output whose sink is a file, so it reuses the whole
  // egress path. These wrap that so the operator never has to know.
  int recordingOutputIndex() const { return findStreamOutputForProtocol("file"); }

  bool recordingActive() const {
    const int idx = recordingOutputIndex();
    if (idx < 0) return false;
    const OutputTarget& out = project_.outputs[idx];
    return out.enabled && out.streamEnabled;
  }

  double recordingElapsedSeconds() const {
    if (!recordingActive() || recordingStartedMs_ == 0) return 0.0;
    return (SDL_GetTicks() - recordingStartedMs_) / 1000.0;
  }

  // Size of the file being written right now. Cheap enough to poll per frame,
  // and it is the only honest confirmation that bytes are actually landing --
  // an armed output that is silently failing looks identical otherwise.
  std::uintmax_t recordingBytesOnDisk() const {
    if (lastRecordingPath_.empty()) return 0;
    std::error_code ec;
    auto n = fs::file_size(fs::path(lastRecordingPath_), ec);
    return ec ? 0 : n;
  }

  void toggleRecording() {
    const bool wasActive = recordingActive();
    int idx = wasActive ? recordingOutputIndex() : ensureStreamOutputForProtocol("file");
    if (idx < 0 || idx >= static_cast<int>(project_.outputs.size())) {
      failRemoteCommand("record: could not create a recording output");
      return;
    }
    OutputTarget& out = project_.outputs[idx];
    out.enabled = !wasActive;
    out.streamEnabled = !wasActive;
    markProjectDirty();
    playUiSound(UiSoundEffect::Toggle);
    if (wasActive) {
      const std::uintmax_t bytes = recordingBytesOnDisk();
      triggerToast(bytes > 0
        ? "RECORDING STOPPED - " + std::to_string(bytes / (1024 * 1024)) + " MB"
        : "RECORDING STOPPED");
      showLog("RECORD STOP", lastRecordingPath_);
      recordingStartedMs_ = 0;
    } else {
      recordingStartedMs_ = SDL_GetTicks();
      lastRecordingPath_.clear();   // filled in when the args are built
      triggerToast("RECORDING");
      showLog("RECORD START", recordingDirLabel());
    }
  }

  // Where recordings will land, for display. Mirrors resolveRecordingPath's
  // rules so the label can never disagree with what actually happens.
  std::string recordingDirLabel() const {
    if (!project_.recordingDir.empty()) return project_.recordingDir;
    fs::path base = (!currentProjectFile_.empty() && currentProjectFile_.has_parent_path())
      ? currentProjectFile_.parent_path()
      : Paths::stateDir();
    return (base / "recordings").string();
  }

  // True when recordings would land on the same volume Deckboy is running
  // from. Worth saying out loud: a live recording competes for seek bandwidth
  // with media playback, and a disk that fills takes the app down too.
  bool recordingSharesAppVolume() const {
    std::error_code ec;
    const fs::path rec(recordingDirLabel());
    const fs::path app = Paths::stateDir();
    return fs::path(rec).root_name().string() == fs::path(app).root_name().string();
  }

  void pickRecordingDir() {
    showFolderDialog([this](std::vector<std::string> chosen) {
      if (chosen.empty() || chosen.front().empty()) return;
      project_.recordingDir = chosen.front();
      markProjectDirty();
      triggerToast(recordingSharesAppVolume()
        ? "record folder set - SAME DISK as Deckboy"
        : "record folder set");
    });
  }

  std::string resolveRecordingPath(const std::string& nameOrPath) const {
    std::error_code ec;
    fs::path given(trim(nameOrPath));
    fs::path dir;
    fs::path stem = given.stem();
    std::string ext = given.extension().string();
    if (given.is_absolute() && given.has_parent_path()) {
      dir = given.parent_path();
    } else if (!project_.recordingDir.empty()) {
      // An explicitly chosen record volume. Separate from the encoder's output
      // directory on purpose: recording a live show to the same disk Deckboy is
      // reading media from costs seek bandwidth, and a disk that fills takes
      // both the recording AND the app down with it.
      dir = fs::path(project_.recordingDir);
    } else {
      fs::path base = (!currentProjectFile_.empty() && currentProjectFile_.has_parent_path())
        ? currentProjectFile_.parent_path()
        : Paths::stateDir();
      dir = base / "recordings";
    }
    if (stem.empty()) stem = "program";
    // The CODEC decides the container, not whatever extension the URL happens
    // to carry. A ProRes or DNxHR essence in an .mp4 wrapper is the kind of
    // file an edit suite bounces, and the default URL says .mp4 for everything.
    ext = recordingContainerExtension();
    const auto now = std::chrono::system_clock::now();
    const std::time_t seconds = std::chrono::system_clock::to_time_t(now);
    char stamp[32] = "";
    if (std::tm* lt = std::localtime(&seconds)) {
      std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", lt);
    }
    // The encoder can restart or segment twice in one second. Even before
    // the first file appears on disk, never hand it the same destination.
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
    static std::atomic<std::uint64_t> recordingSerial {0};
    const auto serial = recordingSerial.fetch_add(1, std::memory_order_relaxed);
    fs::create_directories(dir, ec);
    // Remembered so the UI can report the size of the file actually being
    // written. Mutable because the args builder is const; the alternative was
    // recomputing the timestamp for display, which would drift from the real
    // filename.
    lastRecordingPath_ = (dir / (stem.string() + "_" + stamp + "-" + std::to_string(ms) +
                                 "-" + std::to_string(serial) + ext)).string();
    return lastRecordingPath_;
  }

  std::vector<std::string> buildOutputStreamArgs(int outputIndex,
                                                 int width,
                                                 int height,
                                                 double fpsHint,
                                                 const std::string& videoInputPath,
                                                 const std::string& audioInputPath = {},
                                                 std::uint64_t takeFramesSoFar = 0) const {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) {
      return {};
    }
    const OutputTarget& output = project_.outputs[outputIndex];
    std::string protocol = normalizeOutputStreamProtocol(output.streamProtocol);
    std::string url = trim(output.streamUrl);
    if (url.empty()) {
      url = defaultOutputStreamUrl(protocol, outputIndex);
    }
    std::string key = trim(output.streamKey);
    if (!key.empty() && outputStreamProtocolIsRtmp(protocol)) {
      if (url.back() != '/') url += '/';
      url += key;
    }
    // Recording resolves to a real path with a timestamp stamped on so a
    // second take can never overwrite the first.
    const bool toFile = outputStreamProtocolIsFile(protocol);
    const bool toWeb = outputStreamProtocolIsWeb(protocol);
    if (toFile) {
      url = resolveRecordingPath(url);
    }
    if (toWeb) {
      // The private ingest socket for this output, opened before the spawn.
      const int port = (outputIndex >= 0 && outputIndex < kWebMonitorMaxOutputs)
        ? webMonitorSlots_[static_cast<std::size_t>(outputIndex)].ingestPort : 0;
      if (port <= 0) {
        return {};
      }
      url = "tcp://127.0.0.1:" + std::to_string(port);
    }
    url = applySrtUrlParameters(output, url);
    int bitrateKbps = std::clamp(output.streamBitrateKbps, 500, 50000);
    if (toWeb) {
      const int maxHeight = webEncodeHeight();
      const int qualityFloorKbps = maxHeight >= 2160 ? 30000
                                  : maxHeight >= 1440 ? 16000
                                  : maxHeight >= 1080 ? 8000 : 4000;
      bitrateKbps = std::max(bitrateKbps, qualityFloorKbps);
    }
    int bufferKbps = std::clamp(bitrateKbps * 2, 1000, 100000);
    double fps = outputStreamProtocolIsFile(protocol)
      ? recordingFps(fpsHint) : outputStreamFps(fpsHint);
    // GOP was hardcoded to one second. A keyframe every second is a lot of
    // bitrate spent on I-frames; most platforms want 2s, and some (YouTube)
    // require <= 4s. Now the operator's setting.
    int gop = std::max(1, static_cast<int>(std::lround(
      fps * std::clamp(output.streamKeyframeSeconds, 1, 10))));
    // A browser joins on a keyframe, so a web viewer waits up to one GOP for
    // its first picture: half a second, not the stream's usual two.
    if (toWeb) {
      gop = std::max(1, static_cast<int>(std::lround(fps * 0.5)));
    }
    // RTMPS is RTMP over TLS — same FLV muxer. It used to normalize to "srt"
    // and land here as mpegts, which no RTMP server would accept.
    // A recording follows its own EXTENSION -- an .mp4 written as mpegts is a
    // file most editors will not open.
    std::string mux = outputStreamProtocolIsRtmp(protocol) ? "flv"
                    : toWeb ? "mp4" : "mpegts";
    if (toFile) {
      const std::string ext = toLower(fs::path(url).extension().string());
      mux = (ext == ".mov")  ? "mov"
          : (ext == ".mkv")  ? "matroska"
          : (ext == ".ts")   ? "mpegts"
          : (ext == ".avi")  ? "avi"
                             : "mp4";
    }
    std::string colorSpace = normalizeOutputColorSpace(output.outputColorSpace);
    // HDR recording: the frames are the float compositor's, at its raster, as
    // 16-bit PQ BT.2020 R'G'B' -- converted to 10-bit BT.2020 Y'CbCr by the
    // encoder's scaler (matrix only; the transfer is already PQ).
    const bool hdrRecord = !toWeb && hdrRecordingFor(outputIndex);
    if (hdrRecord) {
      const OutputRuntime& rt = outputRuntimes_[static_cast<std::size_t>(hdrRecordingSource(outputIndex))];
      width = std::max(1, rt.compositorWidth);
      height = std::max(1, rt.compositorHeight);
    }
    std::ostringstream fpsText;
    if (toFile) {
      fpsText << exactRateToken(fps);
    } else {
      fpsText << std::fixed << std::setprecision(2) << fps;
    }

    std::vector<std::string> args {
      "ffmpeg",
      "-hide_banner",
      "-nostdin",
      "-loglevel", "error",
      // Sized in FRAMES, and these frames are raw BGRA: at 4K one packet is
      // 33MB, so the old flat 2048 authorised sixty-eight GIGABYTES of input
      // queue. When the encoder fell behind (it does at 4K) ffmpeg grew to
      // 1.5GB rather than applying backpressure, and the app kept shovelling.
      // Cap the queue by BYTES instead so the ceiling is the same at every
      // raster, and a slow encoder pushes back on the writer as it should.
      "-thread_queue_size", std::to_string(std::clamp(
        (256 * 1024 * 1024) /
          std::max(1, width * height * (hdrRecord ? 3 : 4)), 8, 512)),
      "-f", "rawvideo",
      "-pix_fmt", hdrRecord ? "p010le" : "bgra",
      "-video_size", std::to_string(width) + "x" + std::to_string(height),
      "-framerate", fpsText.str(),
      // KNOWN LIMITATION, measured twice. -framerate is a PROMISE the capture
      // path cannot keep: at 4K it delivers ~13fps against a declared 30,
      // because each frame is 33MB of raw BGRA down a pipe. Every undelivered
      // frame shortens the file, so a 20-second take lands as 8.07s and plays
      // ~2.5x fast.
      //
      // -use_wallclock_as_timestamps is the textbook fix and works when ffmpeg
      // is driven directly, but NOT here: retested after the deadlock and
      // -shortest bugs were fixed, it made the same take 2.17s. Do not reach
      // for it again without re-measuring.
      //
      // The real fix is to move fewer bytes -- NV12 is 12bpp against BGRA's 32,
      // which is 2.7x less down the pipe -- or to record a smaller raster.
      "-i", videoInputPath.empty() ? "pipe:0" : videoInputPath,
      // Real programme audio when a pipe is available, silence only as a
      // fallback. anullsrc was UNCONDITIONAL on Windows, so every SRT stream,
      // RTMP stream and file recording carried a silent audio track while the
      // deck audio sat buffered and unread. NDI was unaffected because it
      // reads those buffers directly.
      "-f", audioInputPath.empty() ? "lavfi" : "s16le"
    };
    // Even a collision with a recording from a different Deckboy process
    // must never overwrite an existing file.
    if (toFile) args.insert(args.begin() + 1, "-n");
    // ffmpeg 9.1 refuses -thread_queue_size on an input and bounds that queue
    // itself; with it there every stream and recording failed to start.
    dropInputThreadQueueIfRefused(args);
    if (hdrRecord) {
      // The INPUT says what it is: P010, BT.2020 NCL limited, in the output's
      // transfer -- the writer thread made it so (HdrEncoder::convertHalfToP010).
      // Untagged, ffmpeg took an earlier rgb48 version of this for SDR and
      // CONVERTED it, encoding an already-PQ signal twice (measured: 4000 nits
      // recorded as ~8900).
      args.insert(std::find(args.begin(), args.end(), "-i"),
                  {"-color_primaries", "bt2020",
                   "-color_trc", hdrSignalHlg(hdrRecordingSource(outputIndex)) ? "arib-std-b67" : "smpte2084",
                   "-colorspace", "bt2020nc", "-color_range", "tv"});
    }
    // Preserve Claude's existing bounded PCM probe on all configured pipes;
    // use a nonzero minimum duration only for the proven POSIX FILE case.
    // Windows, network and the lavfi fallback keep their prior exact argv.
#ifdef _WIN32
    deckboy::core::recording_audio::appendReleaseInput(args, audioInputPath, false);
#else
    deckboy::core::recording_audio::appendReleaseInput(args, audioInputPath, toFile);
#endif
    args.insert(args.end(), {"-map", "0:v:0", "-map", "1:a:0"});
    if (!hdrRecord) {
      args.insert(args.end(), {"-pix_fmt", "yuv420p"});
    }
    if (toFile) {
      // Normally the composite is scaled to the recording raster on the GPU
      // before readback, so the frames arriving here are already the right
      // size and this filter is absent. It is needed only where the captured
      // frame is SHARED with NDI, DeckLink, Spout, ST 2110 or the output delay:
      // those must have the programme raster, so the capture keeps it and the
      // encoder resizes instead. Slower than the GPU blit, and correct -- the
      // alternative was silently sending every one of them at the recording's
      // size.
      const int wantW = project_.recordingWidth;
      const int wantH = project_.recordingHeight;
      const bool resize = wantW > 0 && wantH > 0 && (wantW != width || wantH != height);
      if (resize) {
        // An HDR frame arrives as P010 already: the scale stays in Y'CbCr.
        args.insert(args.end(),
                    {"-vf", "scale=" + std::to_string(wantW) + ":" +
                            std::to_string(wantH) + ":flags=bicubic"});
      }
      const std::vector<std::string> codecArgs = hdrRecord ? hdrRecordingCodecArgs(hdrSignalHlg(hdrRecordingSource(outputIndex))) : recordingCodecArgs();
      args.insert(args.end(), codecArgs.begin(), codecArgs.end());
    } else if (hdrRecord) {
      // An HDR STREAM (SRT, RTMP -- RTMP carries HEVC as enhanced RTMP): the
      // writer's P010 straight into 10-bit HEVC, as an HDR recording.
      const std::vector<std::string> codecArgs =
        hdrRecordingCodecArgs(hdrSignalHlg(hdrRecordingSource(outputIndex)), true);
      args.insert(args.end(), codecArgs.begin(), codecArgs.end());
    } else {
      const auto codecArgs = deckboy::egress_codec::sdrStreamArgs(toWeb && webEncodeEase_ >= 1);
      args.insert(args.end(), codecArgs.begin(), codecArgs.end());
      if (toWeb) {
        // A fixed profile and level, so the page can name the codec to the
        // browser's MediaSource without parsing the stream: avc1.4D4029.
        // Respect the operator's Web Monitor maximum picture height. Keep the
        // source aspect ratio and never upscale a smaller programme raster.
        const int maxHeight = webEncodeHeight();
        const std::string level = maxHeight >= 2160 ? "5.2"
                                : maxHeight >= 1440 ? "5.1" : "4.2";
        args.insert(args.end(), {"-profile:v", "main", "-level:v", level,
                                 "-sc_threshold", "0",
                                 "-vf", "scale=-2:min(" + std::to_string(maxHeight) + "\\,ih):flags=bicubic"});
      }
    }
    if (!toFile && !(hdrRecord && !hardwareEncoderFor(HardwareCodec::Hevc10).empty())) {
      // zerolatency exists to cut STREAM delay: it disables lookahead and
      // B-frames, which costs real quality. A recording is not watched live,
      // so it keeps the encoder's normal behaviour. An HDR stream on a
      // hardware encoder has its own low-latency tune (hdrRecordingCodecArgs);
      // this one is x264's and x265's, and NVENC refuses it.
      args.insert(args.end(), {"-tune", "zerolatency"});
    }
    if (hdrRecord) {
      args.insert(args.end(), {
        "-colorspace", "bt2020nc",
        "-color_primaries", "bt2020",
        "-color_trc", hdrSignalHlg(hdrRecordingSource(outputIndex)) ? "arib-std-b67" : "smpte2084",
        "-color_range", "tv"
      });
    } else if (colorSpace == "bt709") {
      args.insert(args.end(), {
        "-colorspace", "bt709",
        "-color_primaries", "bt709",
        "-color_trc", "bt709"
      });
    } else if (colorSpace == "srgb") {
      args.insert(args.end(), {
        "-colorspace", "bt709",
        "-color_primaries", "bt709",
        "-color_trc", "iec61966-2-1"
      });
    }
    args.insert(args.end(), {"-fflags", "+genpts"});
    if (toFile) {
      // A real tmcd track, so the take can be conformed against a running
      // order. mov and mp4 both carry it; ';' in the value is the drop-frame
      // flag. Without this the file has no timecode at all, which on its own
      // disqualifies it as a deliverable.
      args.insert(args.end(),
                  {"-timecode", recordingStartTimecode(fps, takeFramesSoFar)});
    }
    if (!toFile || recordingCodecUsesBitrate()) {
      // Rate control belongs to the long-GOP codecs only. A mezzanine codec is
      // constant quality chosen by PROFILE; handing prores_ks a -b:v/-maxrate
      // is at best ignored and at worst refused.
      args.insert(args.end(), {
        "-g", std::to_string(gop),
        "-b:v", std::to_string(bitrateKbps) + "k",
        "-maxrate", std::to_string(bitrateKbps) + "k",
        "-bufsize", std::to_string(bufferKbps) + "k"
      });
    }
    if (toFile && !recordingCodecUsesBitrate()) {
      // Uncompressed audio alongside a mezzanine picture: a facility expects
      // PCM in a ProRes/DNx MOV, not a lossy AAC track.
      args.insert(args.end(), {"-c:a", "pcm_s16le", "-ar", "48000", "-ac", "2"});
    } else {
      args.insert(args.end(), {
        "-c:a", "aac",
        "-b:a", std::to_string(std::clamp(output.streamAudioBitrateKbps, 32, 512)) + "k",
        "-ar", "48000",
        "-ac", "2"
      });
    }
    if (toFile) {
      // -shortest ONLY for the anullsrc fallback, whose silence is INFINITE:
      // without it the recording never ends when the video pipe closes, it
      // keeps muxing silence forever (MEASURED: a 2s source produced a 26MB
      // file and was still growing when killed).
      //
      // It must NOT be applied to the real audio pipe. With a live pipe that
      // has not yet delivered a packet, -shortest lets ffmpeg treat the output
      // as already finished: it went on draining our video pipe -- eleven
      // GIGABYTES of it -- while reporting frame=0 and leaving the file at its
      // bare header. That pipe ends on its own when we close it at stop, so
      // there is nothing for -shortest to do here anyway.
      if (audioInputPath.empty()) {
        args.insert(args.end(), {"-shortest"});
      }
      // FRAGMENTED mp4, deliberately NOT +faststart. faststart rewrites the
      // whole file at close to move the moov atom to the front; shutdown
      // closes stdin and force-kills after 500ms, which on a show-length
      // recording lands mid-rewrite and leaves a file with NO moov atom at
      // all. MEASURED: ffprobe on such a file reports "moov atom not found"
      // and it will not open anywhere. A fragmented file is valid at every
      // instant, so a killed -- or crashed -- recording is still playable up
      // to the last keyframe. That matters more here than the marginal
      // compatibility faststart buys.
      if (mux == "mp4" || mux == "mov") {
        // +frag_keyframe starts a fragment at every keyframe. On a long-GOP
        // codec that is once per GOP, which is what we want. On an INTRA codec
        // -- ProRes, DNxHR -- every frame is a keyframe, so it would emit a
        // fragment per frame and bloat the file with thousands of moof boxes.
        // Those rely on the time-based cap alone.
        args.insert(args.end(), {"-movflags",
          recordingCodecUsesBitrate()
            ? "+frag_keyframe+empty_moov+default_base_moof"
            : "+empty_moov+default_base_moof"});
        // A fragment lands on every keyframe -- ONE PER GOP, and the GOP is in
        // FRAMES. At 4K the encoder runs well under realtime, so a 120-frame
        // GOP is most of a minute of wall clock: a short take reached its
        // second keyframe never, no fragment was ever emitted, and the moov sat
        // in the muxer's buffer until the process died. MEASURED: every
        // recording under a minute was exactly 28 bytes on disk -- the ftyp box
        // and nothing else. A time-based fragment cap makes the file grow on a
        // schedule the operator can actually observe.
        args.insert(args.end(), {"-frag_duration", "2000000"});
      }
      // Flush as we go. This was on the network branch only, on the reasoning
      // that latency is a streaming concern -- but an unflushed RECORDING is
      // worse than a late one: the bytes exist nowhere until the muxer decides
      // to write them, so a crash mid-show loses a take that looked healthy.
      args.insert(args.end(), {"-flush_packets", "1"});
    } else {
      // Low-latency muxing, for network sinks only. resend_headers is an
      // mpegts option and the mp4 muxer rejects it outright.
      args.insert(args.end(), {
        "-max_interleave_delta", "0",
        "-flush_packets", "1",
        "-muxdelay", "0",
        "-muxpreload", "0"
      });
      if (mux == "mpegts") {
        args.insert(args.end(), {"-mpegts_flags", "+resend_headers"});
      }
      if (toWeb) {
        // A fragment per keyframe, each self-contained: what MediaSource
        // appends, and what lets a late viewer start on any fragment.
        args.insert(args.end(), {"-movflags", "+frag_keyframe+empty_moov+default_base_moof"});
      }
    }
    args.insert(args.end(), {"-f", mux, url});
    return args;
  }

  std::string shellCommandString(const std::vector<std::string>& args) const {
    std::ostringstream command;
    bool first = true;
    for (const std::string& arg : args) {
      if (!first) {
        command << ' ';
      }
      first = false;
      command << shellQuoteSingle(arg);
    }
    return command.str();
  }

  static void setFdBlockingMode(int fd, bool blocking) {
#ifndef _WIN32
    if (fd < 0) {
      return;
    }
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) {
      return;
    }
    if (blocking) {
      flags &= ~O_NONBLOCK;
    } else {
      flags |= O_NONBLOCK;
    }
    fcntl(fd, F_SETFL, flags);
#else
    (void) fd;
    (void) blocking;
#endif
  }

  static bool writeOutputStreamBytesBlocking(
      const std::shared_ptr<OutputStreamWriterState>& writer,
      int fd,
      const std::uint8_t* bytes,
      size_t byteCount,
      const char* reason) {
    size_t offset = 0;
    while (offset < byteCount) {
      {
        std::lock_guard<std::mutex> lock(writer->mutex);
        if (writer->stop) {
          return false;
        }
      }
#ifdef _WIN32
      int written = _write(fd, bytes + offset, static_cast<unsigned int>(std::min(byteCount - offset, size_t(0x7FFFFFFFu))));
#else
      ssize_t written = write(fd, bytes + offset, byteCount - offset);
#endif
      if (written > 0) {
        offset += static_cast<size_t>(written);
        continue;
      }
#ifndef _WIN32
      if (written < 0 && errno == EINTR) {
        continue;
      }
      if (written < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
        deckboyDelay(1);
        continue;
      }
#endif
      std::lock_guard<std::mutex> lock(writer->mutex);
      if (writer->fileAudioStartupFailed) return false;
      writer->failed = true;
      writer->failureReason = reason ? reason : "stream write failed";
      writer->stop = true;
      writer->queue.clear();
      return false;
    }
    return true;
  }

  static bool writeOutputStreamBytesBestEffort(
      const std::shared_ptr<OutputStreamWriterState>& writer,
      int fd,
      const std::uint8_t* bytes,
      size_t byteCount,
      const char* reason,
      // An AUDIO write failure must not abort the take. The egress-wide failed
      // flag tears the encoder down and opens a NEW file, so a transient on the
      // audio pipe -- which happens around take boundaries, where ffmpeg has
      // connected but is being replaced -- cost the operator the top of the
      // next recording as a stray 0.05-second fragment. MEASURED: the teardown
      // reason was this failure path, twice across three takes.
      //
      // Video is the essence. Losing audio is a defect worth reporting, not
      // worth throwing the recording away for.
      bool fatal = true) {
    size_t offset = 0;
    while (offset < byteCount) {
      {
        std::lock_guard<std::mutex> lock(writer->mutex);
        if (writer->stop) {
          return false;
        }
      }
#ifdef _WIN32
      int written = _write(fd, bytes + offset, static_cast<unsigned int>(std::min(byteCount - offset, size_t(0x7FFFFFFFu))));
#else
      ssize_t written = write(fd, bytes + offset, byteCount - offset);
#endif
      if (written > 0) {
        offset += static_cast<size_t>(written);
        continue;
      }
#ifndef _WIN32
      if (written < 0 && errno == EINTR) {
        continue;
      }
      if (written < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
        return true;
      }
#endif
      std::lock_guard<std::mutex> lock(writer->mutex);
      if (!fatal) {
        return false;   // this pipe gives up; the take carries on without it
      }
      writer->failed = true;
      writer->failureReason = reason ? reason : "stream write failed";
      writer->stop = true;
      writer->queue.clear();
      return false;
    }
    return true;
  }

  // Hand PCM to the writer's audio thread.
  //
  // Bounded at about two seconds of 48k stereo: if the audio pipe ever does
  // stall, drop the oldest rather than grow without limit -- a gap beats the
  // app eating memory during a show.
  static void pushOutputStreamAudio(
      const std::shared_ptr<OutputStreamWriterState>& writer,
      const std::vector<std::int16_t>& samples) {
    if (!writer || samples.empty()) {
      return;
    }
    {
      std::lock_guard<std::mutex> lock(writer->audioMutex);
      const std::size_t kMaxPendingSamples = writer->realFileAudio ? deckboy::core::record_file_audio::filePendingLimit
                                                                   : deckboy::core::record_file_audio::pendingLimit;
      if (deckboy::core::record_file_audio::waiting(writer->realFileAudio,
              writer->audioPipeFd.load(std::memory_order_acquire) >= 0) &&
          deckboy::core::record_file_audio::exceedsPending(writer->pendingAudio.size(), samples.size())) {
        std::lock_guard<std::mutex> stateLock(writer->mutex);
        if (!writer->stop) {
          writer->failed = true;
          writer->fileAudioStartupFailed = true;
          writer->failureReason = "record audio pipe startup backlog exceeded";
          writer->stop = true;
        }
        writer->pendingAudio.clear();
        writer->cv.notify_all();
        writer->audioCv.notify_all();
        return;
      }
      writer->pendingAudio.insert(writer->pendingAudio.end(),
                                  samples.begin(), samples.end());
      if (writer->pendingAudio.size() > kMaxPendingSamples) {
        if (writer->preserveAudioTimeline) {
          // Dropping PCM shortens the audio timeline permanently. Restart
          // this live encoder instead, with a matching picture/sound epoch.
          std::lock_guard<std::mutex> stateLock(writer->mutex);
          writer->failed = true;
          writer->failureReason = "web audio encoder cannot keep up";
          writer->stop = true;
          writer->pendingAudio.clear();
          writer->cv.notify_one();
          writer->audioCv.notify_one();
          return;
        }
        writer->pendingAudio.erase(
          writer->pendingAudio.begin(),
          writer->pendingAudio.begin() +
            static_cast<std::ptrdiff_t>(writer->pendingAudio.size() -
                                        kMaxPendingSamples));
      }
    }
    writer->audioCv.notify_one();
  }

  void startOutputStreamWriter(OutputRuntime& runtime, bool preserveAudioTimeline, bool realFileAudio) {
#ifdef _WIN32
    int videoPipeFd = runtime.streamProcess.writeFd;
    int audioPipeFd = -1;  // audio muxed via ffmpeg stdin on Windows
    if (runtime.streamWriter || videoPipeFd < 0) {
      return;
    }
#else
    if (runtime.streamWriter || runtime.streamPipeFd < 0) {
      return;
    }
    int videoPipeFd = runtime.streamPipeFd;
    int audioPipeFd = runtime.streamAudioPipeFd;
#endif
    auto writer = std::make_shared<OutputStreamWriterState>();
    writer->preserveAudioTimeline = preserveAudioTimeline;
    writer->realFileAudio = realFileAudio;
    if (realFileAudio) writer->fileAudioDeadline = std::chrono::steady_clock::now() + deckboy::core::record_file_audio::connectTimeout;
    writer->videoPipeFd = videoPipeFd;
    writer->audioPipeFd.store(audioPipeFd, std::memory_order_release);
    writer->thread = std::thread([writer]() {
      deckboyReleaseSdlStateAtThreadExit();
      // An HDR packet's half floats, encoded here into P010, once per distinct
      // picture (the pacer's repeats share the same buffer, so they share this
      // too) -- and WHILE the previous picture is still going down the pipe.
      // Converting and writing one after the other added up: at 4K, 12-19 ms
      // of conversion plus ~12 of pipe held an HLG stream to 45 fps
      // (MEASURED). Two buffers and the write on its own thread make it the
      // longer of the two instead of the sum. One write in flight at a time,
      // so frames still go down the pipe in order.
      std::array<std::vector<std::uint8_t>, 2> encoded;
      std::array<std::shared_ptr<const std::vector<std::uint8_t>>, 2> encodedFrom;
      std::future<bool> inFlight;
      int inFlightBuffer = -1;
      std::size_t inFlightBytes = 0;
      std::shared_ptr<const std::vector<std::uint8_t>> inFlightHold;   // its bytes, alive until written
      auto finishWrite = [&]() -> bool {
        if (!inFlight.valid()) return true;
        const bool ok = inFlight.get();
        if (ok) {
          std::lock_guard<std::mutex> lock(writer->mutex);
          writer->packetsWritten += 1;
          writer->videoBytesWritten += static_cast<std::uint64_t>(inFlightBytes);
        }
        inFlightBuffer = -1;
        inFlightHold.reset();
        return ok;
      };
      for (;;) {
        OutputStreamPacket packet;
        {
          std::unique_lock<std::mutex> lock(writer->mutex);
          writer->cv.wait(lock, [&]() {
            return writer->stop || writer->finishing || !writer->queue.empty();
          });
          if (writer->stop || writer->queue.empty()) {
            break;
          }
          packet = std::move(writer->queue.front());
          writer->queue.pop_front();
        }

        // Audio is handed to its own thread (see OutputStreamWriterState): the
        // video write below BLOCKS, and doing both here is what deadlocked the
        // encoder.
        if (!packet.audioSamples.empty()) {
          pushOutputStreamAudio(writer, packet.audioSamples);
        }

        if (packet.videoBytes && !packet.videoBytes->empty() &&
            writer->videoPipeFd >= 0) {
          const std::vector<std::uint8_t>* bytes = packet.videoBytes.get();
          int buffer = -1;
          if (packet.hdrEncoder) {
            const std::size_t pixels = static_cast<std::size_t>(packet.width) * packet.height;
            if (packet.videoBytes->size() < pixels * 8) continue;
            for (int k = 0; k < 2; ++k) {
              if (encodedFrom[static_cast<std::size_t>(k)] == packet.videoBytes) buffer = k;
            }
            if (buffer < 0) {
              buffer = inFlightBuffer == 0 ? 1 : 0;   // never the one being written
              static const bool bench = [] {
                const char* e = std::getenv("DECKBOY_EGRESS_BENCH");
                return e && *e;
              }();
              const Uint64 c0 = SDL_GetPerformanceCounter();
              // P010: a luma plane, then interleaved chroma at half height.
              std::vector<std::uint8_t>& out = encoded[static_cast<std::size_t>(buffer)];
              out.resize(pixels * 3);
              auto* yPlane = reinterpret_cast<std::uint16_t*>(out.data());
              packet.hdrEncoder->convertHalfToP010(reinterpret_cast<const std::uint16_t*>(packet.videoBytes->data()),
                                                   packet.width, packet.height, packet.width * 4,
                                                   yPlane, yPlane + pixels);
              encodedFrom[static_cast<std::size_t>(buffer)] = packet.videoBytes;
              if (bench) {
                static int n = 0;
                static double sum = 0;
                sum += (SDL_GetPerformanceCounter() - c0) * 1000.0 / static_cast<double>(SDL_GetPerformanceFrequency());
                if (++n == 60) {
                  std::cerr << "hdr-writer convert=" << sum / n << "ms" << std::endl;
                  n = 0;
                  sum = 0;
                }
              }
            }
            bytes = &encoded[static_cast<std::size_t>(buffer)];
          }
          if (!finishWrite()) {
            break;
          }
          inFlightBuffer = buffer;
          inFlightBytes = bytes->size();
          inFlightHold = packet.videoBytes;
          const int fd = writer->videoPipeFd;
          inFlight = std::async(std::launch::async, [writer, fd, bytes]() {
            return writeOutputStreamBytesBlocking(writer, fd, bytes->data(), bytes->size(), "stream video stopped");
          });
        }
      }
      finishWrite();
      // Nothing more will be queued, so release anyone waiting on audio.
      {
        std::lock_guard<std::mutex> audioLock(writer->audioMutex);
        std::lock_guard<std::mutex> lock(writer->mutex);
        writer->stop = true;
        writer->videoDone = true;
      }
      writer->audioCv.notify_all();
    });
    writer->audioThread = std::thread([writer]() {
      deckboyReleaseSdlStateAtThreadExit();
      std::vector<std::int16_t> chunk;
      for (;;) {
        {
          std::unique_lock<std::mutex> lock(writer->audioMutex);
          if (writer->realFileAudio) {
            using deckboy::core::record_file_audio::Action;
            auto decision = [&]() {
              std::lock_guard<std::mutex> stopLock(writer->mutex);
              return deckboy::core::record_file_audio::next(
                writer->audioPipeFd.load(std::memory_order_acquire) >= 0, writer->stop,
                std::chrono::steady_clock::now() >= writer->fileAudioDeadline,
                writer->pendingAudio.size());
            };
            while (decision() == Action::Wait) {
              if (writer->audioPipeFd.load(std::memory_order_acquire) < 0) {
                writer->audioCv.wait_until(lock, writer->fileAudioDeadline);
              } else {
                writer->audioCv.wait(lock);
              }
            }
            const auto action = decision();
            if (action == Action::Fail) {
              std::lock_guard<std::mutex> stateLock(writer->mutex);
              if (!writer->stop) {
                writer->failed = true;
                writer->fileAudioStartupFailed = true;
                writer->failureReason = "record audio pipe connection timed out";
                writer->stop = true;
              }
              writer->pendingAudio.clear();
              writer->cv.notify_all();
              break;
            }
            if (action == Action::Abandon || action == Action::Finish) {
              // An operator stop before connection cannot deliver PCM. Do not
              // swap/discard it as if it had been sent to the encoder.
              if (action == Action::Abandon)
                std::cerr << "record: stopped before audio pipe connected; pending PCM not written\n";
              writer->pendingAudio.clear();
              break;
            }
          } else {
            writer->audioCv.wait(lock, [&]() {
              std::lock_guard<std::mutex> stopLock(writer->mutex);
              return writer->stop || (!writer->pendingAudio.empty() &&
                (!writer->preserveAudioTimeline || writer->audioPipeFd.load(std::memory_order_acquire) >= 0));
            });
          }
          if (writer->pendingAudio.empty()) {
            break;   // stopping, and nothing left to flush
          }
          chunk.swap(writer->pendingAudio);
          writer->pendingAudio.clear();
        }
        // Read the fd fresh each time: on Windows it is assigned once ffmpeg
        // connects to the named pipe, which happens after this thread starts.
        const int audioFd = writer->audioPipeFd.load(std::memory_order_acquire);
        if (audioFd < 0) {
          continue;   // encoder has not opened its end yet; drop this chunk
        }
        const std::uint8_t* audioBytes =
          reinterpret_cast<const std::uint8_t*>(chunk.data());
        const std::size_t audioByteCount = chunk.size() * sizeof(std::int16_t);
        const bool audioWritten = writer->preserveAudioTimeline
          ? writeOutputStreamBytesBlocking(writer, audioFd, audioBytes, audioByteCount,
                                          "web audio stopped")
          : writeOutputStreamBytesBestEffort(writer, audioFd, audioBytes, audioByteCount,
                                            "stream audio stopped", /*fatal=*/false);
        if (!audioWritten) {
          break;
        }
        {
          std::lock_guard<std::mutex> lock(writer->mutex);
          writer->audioBytesWritten += static_cast<std::uint64_t>(audioByteCount);
        }
      }
      std::lock_guard<std::mutex> lock(writer->mutex);
      writer->audioDone = true;
    });
    runtime.streamWriter = writer;
  }

  static void failFileAudioConnect(const std::shared_ptr<OutputStreamWriterState>& writer) {
    if (!writer || !writer->realFileAudio) return;
    {
      std::lock_guard<std::mutex> audioLock(writer->audioMutex);
      std::lock_guard<std::mutex> lock(writer->mutex);
      if (!deckboy::core::record_file_audio::connectFailure(writer->realFileAudio,
            writer->audioPipeFd.load(std::memory_order_acquire) >= 0, writer->stop)) return;
      writer->failed = true;
      writer->fileAudioStartupFailed = true;
      writer->failureReason = "record audio pipe connection failed";
      writer->stop = true;
      writer->pendingAudio.clear();
    }
    writer->cv.notify_all();
    writer->audioCv.notify_all();
  }

  std::string outputStreamWriterFailure(OutputRuntime& runtime) const {
    auto writer = runtime.streamWriter;
    if (!writer) {
      return {};
    }
    std::string reason;
    {
      std::lock_guard<std::mutex> lock(writer->mutex);
      if (!writer->failed) {
        return {};
      }
      reason = writer->failureReason.empty() ? "stream write failed" : writer->failureReason;
    }
    // and WHY, from the encoder itself (streamEncoderSaid)
    const std::string said = streamEncoderSaid(runtime);
    if (!said.empty()) reason += " -- the encoder said: " + said;
    return reason;
  }

  // TAKES FINISHING IN THE BACKGROUND. A stopped stream's last waits -- its
  // writer threads, the encoder writing the file's trailer, the remux -- run
  // here instead of on the render thread. Finished ones are reaped at the next
  // launch; quitting waits for all of them (joinStreamFinalizers), so no take
  // is ever cut short by closing Deckboy.
  struct StreamFinalizer {
    std::thread thread;
    std::shared_ptr<std::atomic<bool>> done;
    StreamFinalizer(std::thread t, std::shared_ptr<std::atomic<bool>> d)
      : thread(std::move(t)), done(std::move(d)) {}
    StreamFinalizer(StreamFinalizer&&) = default;
    StreamFinalizer& operator=(StreamFinalizer&&) = default;
    // One launched after the last join (a late teardown) is still waited for,
    // never abandoned: a joinable std::thread destroyed ends the process.
    ~StreamFinalizer() {
      if (thread.joinable()) thread.join();
    }
  };
  std::mutex streamFinalizersMutex_;
  std::vector<StreamFinalizer> streamFinalizers_;

  // A take that is stopped while pictures still wait for its encoder: they
  // belong to it, so the encoder gets them first, here in the background. They
  // used to be thrown away, and a short take on a slow machine lost its end.
  // Three seconds without one taken, or twelve in all, and it is closed as it is.
  static void letTakeFinish(const std::shared_ptr<OutputStreamWriterState>& writer) {
    {
      std::lock_guard<std::mutex> lock(writer->mutex);
      writer->finishing = true;
    }
    writer->cv.notify_all();
    const Uint64 began = SDL_GetTicks();
    Uint64 movedAt = began;
    std::uint64_t written = 0;
    for (;;) {
      bool done = false;
      {
        std::lock_guard<std::mutex> lock(writer->mutex);
        done = writer->failed || (writer->videoDone && writer->audioDone);
        if (writer->packetsWritten != written) {
          written = writer->packetsWritten;
          movedAt = SDL_GetTicks();
        }
      }
      const Uint64 now = SDL_GetTicks();
      if (done || now - movedAt > 3000 || now - began > 12000) return;
      deckboyDelay(5);
    }
  }

  void launchStreamFinalizer(std::function<void()> work) {
    auto done = std::make_shared<std::atomic<bool>>(false);
    std::thread thread([work = std::move(work), done]() {
      deckboyReleaseSdlStateAtThreadExit();
      work();
      done->store(true);
    });
    std::lock_guard<std::mutex> lock(streamFinalizersMutex_);
    for (auto it = streamFinalizers_.begin(); it != streamFinalizers_.end();) {
      if (it->done->load()) {
        it->thread.join();
        it = streamFinalizers_.erase(it);
      } else {
        ++it;
      }
    }
    streamFinalizers_.emplace_back(std::move(thread), done);
  }

  void joinStreamFinalizers() {
    std::vector<StreamFinalizer> pending;
    {
      std::lock_guard<std::mutex> lock(streamFinalizersMutex_);
      pending.swap(streamFinalizers_);
    }
    for (auto& finalizer : pending) {
      if (finalizer.thread.joinable()) {
        finalizer.thread.join();
      }
    }
  }

  // A TAKE THE GRAPHICS CARD'S ENCODER REFUSED. It can be listed, pass the
  // test frame and still refuse a take -- a consumer card allows only so many
  // encoder sessions at once, and NDI, OBS or a second recording may hold
  // them. ffmpeg then stops reading at the first frame, and the restart would
  // ask the same encoder again for ever, a new empty file every 1.5 s
  // (MEASURED, h264_amf on an NVIDIA machine: seven in ten seconds). So an
  // encoder that failed within 5 s of its start makes every take after it this
  // session encode on the CPU, at once, and says so. Called from the two
  // places that find the encoder has stopped reading (a failed write), never
  // from a STOP: true when it took the take down.
  bool refuseHardwareTakeIfEarly(OutputRuntime& runtime) {
    if (!runtime.streamUsedHardware || hardwareEncoderRefused_ || runtime.streamStartedAtMs == 0 ||
        SDL_GetTicks() - runtime.streamStartedAtMs >= 5000) {
      return false;
    }
    if (runtime.streamWriter) {
      std::lock_guard<std::mutex> lock(runtime.streamWriter->mutex);
      if (runtime.streamWriter->fileAudioStartupFailed) return false;
    }
    hardwareEncoderRefused_ = true;
    const std::string said = streamEncoderSaid(runtime);
    renderDiagnosticLog("record: the graphics card's encoder stopped " +
                        std::to_string(SDL_GetTicks() - runtime.streamStartedAtMs) +
                        " ms into the take; encoding on the CPU from now on" +
                        (said.empty() ? std::string() : " -- the encoder said: " + said));
    triggerToast("the graphics card would not encode: encoding on the CPU",
                 ToastKind::Warning, kToastReadableMs);
    // Never replay over a file that already contains data: keep that take
    // intact and use the existing segmented recovery for a later failure.
    std::error_code takeSizeError;
    const auto takeSize = fs::file_size(lastRecordingPath_, takeSizeError);
    const bool noTakeData = takeSizeError || takeSize == 0;
    const bool replay = runtime.streamToFile && noTakeData && runtime.recordPacerStartMs != 0 &&
                        !runtime.recordStartupUnavailable && !runtime.recordStartupPackets.empty();
    if (runtime.streamToFile) refusedTakePath_ = lastRecordingPath_;
    runtime.recordStartupReplayPending = replay;
    if (replay) {
      renderDiagnosticLog("record: retrying the buffered picture and sound on the CPU");
    } else if (runtime.streamToFile) {
      renderDiagnosticLog("record: startup prefix unavailable; the CPU retry starts a new timeline");
    }
    stopOutputStreamRuntime(runtime, false, replay);   // next frame starts again, on the CPU
    return true;
  }

  void stopOutputStreamRuntime(OutputRuntime& runtime, bool rollingSegment = false,
                               bool recoveringTake = false) {
    runtime.streamUsedHardware = false;
    if (!recoveringTake) flushOutputStreamAudioTail(runtime);
    runtime.streamLockedFps = 0.0;
    runtime.webFramesQueued = 0;
    runtime.webClockSeconds = 0.0;
    runtime.webAudioClockSeconds = 0.0;
    runtime.webClockUpdatedMs = 0;
    runtime.webClockDeck = -1;
    runtime.webClockSamples = 0;
    runtime.streamStartedAtMs = 0;
    runtime.streamMeasuredKbps = 0.0;
    // Captured BEFORE the platform split and acted on after it: the remux is
    // not a Windows feature, and it lived inside the #ifdef so a macOS or
    // Linux recording stayed fragmented forever.
    const bool remuxThisTake = runtime.streamToFile && project_.recordingRemuxOnStop;
    const std::string remuxPath = lastRecordingPath_;
    auto writer = runtime.streamWriter;
    runtime.streamWriter.reset();
    // A file's encoder gets the pictures still on their way to it first, in the
    // background (letTakeFinish); everything below that closes its pipes comes
    // after that. Also with an empty queue: one can be half written, and the pipe
    // holds more. Told to stop at once, it left those in there, a picture or two
    // at every STOP and at every roll to the next file.
    bool finishFirst = false;
    if (writer && runtime.streamToFile) {
      std::lock_guard<std::mutex> lock(writer->mutex);
      finishFirst = !writer->failed && !writer->stop;
    }
    const bool fileTake = runtime.streamToFile;
    const std::uint64_t doubled = runtime.recordFrames.repeated() + runtime.egressCadence.shownAgain,
                        leftOut = runtime.recordFrames.skipped() + runtime.egressCadence.neverShown,
                        ofOutput = runtime.egressCadence.neverShown;
    auto stopWriter = [writer, fileTake, doubled, leftOut, ofOutput]() {
      if (!writer) return;
      std::uint64_t sent = 0, lost = 0;
      std::size_t most = 0;
      {
        std::lock_guard<std::mutex> audioLock(writer->audioMutex);
        std::lock_guard<std::mutex> lock(writer->mutex);
        sent = writer->packetsWritten;
        lost = writer->packetsDropped;
        most = writer->mostQueued;
        writer->stop = true;
        writer->queue.clear();
      }
      writer->cv.notify_all();
      writer->audioCv.notify_all();
      // How the encoder kept up, for a log read afterwards: "it was behind"
      // was a guess on every short recording until now.
      std::cerr << "encoder: stopped after " << sent << " frames, at most " << most << " behind"
                << (lost ? ", " + std::to_string(lost) + " lost" : std::string()) << std::endl;
      // And how the pictures reached it: one written twice because the next
      // had not come, one left out because too many had.
      if (fileTake) {
        std::cerr << "recording: " << doubled << " pictures doubled, " << leftOut << " left out"
                  << (ofOutput ? " (" + std::to_string(ofOutput) + " the output never showed)" : std::string()) << std::endl;
      }
    };
#ifdef _WIN32
    void* const audioPipe = runtime.streamAudioPipeHandle;
    const bool audioConnecting = runtime.streamAudioPipeConnecting;
    const std::string audioPipeName = runtime.streamAudioPipeName;
    const int videoFd = runtime.streamProcess.writeFd;
    runtime.streamAudioPipeHandle = nullptr;
    runtime.streamAudioPipeName.clear();
    runtime.streamAudioPipeConnecting = false;
    runtime.streamProcess.writeFd = -1;
    auto closePipes = [writer, stopWriter, audioPipe, audioConnecting, audioPipeName, videoFd]() {
    stopWriter();
    // THE AUDIO PIPE'S SERVER END. Once its connector thread is started that
    // thread OWNS it: closing it here, while the thread sat in ConnectNamedPipe
    // for an encoder that had died without opening it, froze the whole app
    // (CloseHandle waits for synchronous I/O on the handle; CI, 2026-11-26),
    // and the thread then closed it a second time. So: wake the connector by
    // connecting a throwaway client -- ConnectNamedPipe returns, the thread sees
    // the writer stopped and closes everything itself. (If ffmpeg is connected
    // the open fails with the pipe busy, and the fd below is closed as before.)
    // A pipe no connector was started for is still ours to close.
    if (audioPipe) {
      if (audioConnecting) {
        HANDLE poke = CreateFileA(audioPipeName.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (poke != INVALID_HANDLE_VALUE) CloseHandle(poke);
      } else {
        CloseHandle(reinterpret_cast<HANDLE>(audioPipe));
      }
    }
    // Close the write pipe first so ffmpeg gets EOF on stdin and exits gracefully
    if (videoFd >= 0) _close(videoFd);
    // EOF on the AUDIO input, BEFORE joining its thread. Two reasons, and the
    // order is load-bearing for both.
    //
    // 1. ffmpeg needs EOF on input 1 or it never reaches its finalize: closing
    //    stdin only ends input 0, so the grace period below always expired into
    //    a force-kill with the mp4 header still unflushed. MEASURED: an
    //    eight-second recording produced a 28-byte file, the ftyp box alone.
    // 2. The audio writer BLOCKS on a full pipe. Joining it before closing its
    //    fd hangs the main thread for as long as the encoder is wedged -- which
    //    is exactly when a stop matters. Closing first makes the blocked write
    //    fail immediately and the thread exit.
    if (writer) {
      const int audioFd = writer->audioPipeFd.exchange(-1, std::memory_order_acq_rel);
      if (audioFd >= 0) {
        _close(audioFd);
      }
    }
    };
    if (!finishFirst) closePipes();
    // THE REST HAPPENS OFF THE RENDER THREAD (launchStreamFinalizer): the
    // writers finishing and ffmpeg writing its trailer took 300 ms at every
    // stop and every segment roll, all of it with every output frozen. The
    // process is handed over field by field -- ChildProcess kills in its
    // destructor, so a copy would end the encoder mid-trailer.
    auto encoder = std::make_shared<ChildProcess>();
    encoder->hProcess = runtime.streamProcess.hProcess;
    encoder->readFd = runtime.streamProcess.readFd;
    runtime.streamProcess.hProcess = INVALID_HANDLE_VALUE;
    runtime.streamProcess.readFd = -1;
    const bool encoderToFile = runtime.streamToFile;
    launchStreamFinalizer([this, writer, encoder, encoderToFile, finishFirst, closePipes,
                           remux = remuxThisTake ? remuxPath : std::string()]() {
      if (finishFirst) {
        letTakeFinish(writer);
        closePipes();
      }
      if (writer && writer->thread.joinable()) {
        writer->thread.join();
      }
      if (writer && writer->audioThread.joinable()) {
        writer->audioThread.join();
      }
      // Give ffmpeg a moment to exit gracefully before force-killing. A network
      // sink has nothing to finalize, so 500ms is plenty; a file has to flush and
      // write its trailer, and killing it early is exactly what corrupts the take
      // the operator is least able to redo.
      if (encoder->running()) {
        WaitForSingleObject(encoder->hProcess, encoderToFile ? 8000 : 500);
      }
      encoder->stop();
      if (!remux.empty()) {
        queueRecordingRemux(remux);
      }
    });
#else
    pid_t streamPid = runtime.streamPid;
    runtime.streamPid = -1;
    const int videoFd = runtime.streamPipeFd, audioInputFd = runtime.streamAudioPipeFd;
    runtime.streamPipeFd = -1;
    runtime.streamAudioPipeFd = -1;
    auto closePipes = [writer, stopWriter, streamPid, videoFd, audioInputFd, finishFirst]() {
    stopWriter();
    // One that has just been given the last pictures reads them to the end of the
    // pipe and finishes by itself; told to stop, it would leave them in there.
    if (streamPid > 0 && !finishFirst) {
      kill(streamPid, SIGTERM);
    }
    if (videoFd >= 0) close(videoFd);
    if (audioInputFd >= 0) close(audioInputFd);
    // The connector publishes into the writer, so the writer holds the fd.
    // Closed BEFORE the joins: a write blocked on a wedged encoder fails at
    // once instead of hanging the main thread (see the Windows branch).
    if (writer) {
      const int audioFd = writer->audioPipeFd.exchange(-1, std::memory_order_acq_rel);
      if (audioFd >= 0) {
        close(audioFd);
      }
    }
    };
    if (!finishFirst) closePipes();
    // THE ENCODER GOES FIRST, THEN THE WRITERS. A writer can be blocked inside
    // write() on a full FIFO, and on macOS and Linux closing that fd from this
    // thread does not wake it. ffmpeg stops reading once it has SIGTERM, so
    // joining first waited for a write that could never finish, while the
    // SIGKILL that would have ended it sat after the join: Deckboy hung on
    // quit with ffmpeg still alive (caught in CI on macOS). Once ffmpeg has
    // gone the blocked write fails with EPIPE and the thread returns.
    // The waiting happens off the render thread (see the Windows branch).
    const bool encoderToFile = runtime.streamToFile;
    const std::string audioPipePath = runtime.streamAudioPipePath;
    const std::string videoPipePath = runtime.streamVideoPipePath;
    runtime.streamAudioPipePath.clear();
    runtime.streamVideoPipePath.clear();
    launchStreamFinalizer([this, writer, streamPid, encoderToFile, audioPipePath, videoPipePath, finishFirst, closePipes,
                           remux = remuxThisTake ? remuxPath : std::string()]() {
      if (finishFirst) {
        letTakeFinish(writer);
        closePipes();
      }
      if (streamPid > 0) {
        int status = 0;
        // Same asymmetry as the Windows branch: a file has a trailer to write,
        // and SIGKILLing the muxer mid-finalize is what leaves an unopenable take.
        Uint64 deadline = SDL_GetTicks() + (encoderToFile ? 8000 : 500);
        bool told = !finishFirst;
        while (waitpid(streamPid, &status, WNOHANG) == 0 && SDL_GetTicks() < deadline) {
          if (!told && SDL_GetTicks() + 4000 > deadline) {
            kill(streamPid, SIGTERM);
            told = true;
          }
          deckboyDelay(10);
        }
        if (waitpid(streamPid, &status, WNOHANG) == 0) {
          kill(streamPid, SIGKILL);
          waitpid(streamPid, &status, 0);
        }
      }
      if (writer && writer->thread.joinable()) {
        writer->thread.join();
      }
      if (writer && writer->audioThread.joinable()) {
        writer->audioThread.join();
      }
      if (!audioPipePath.empty()) {
        unlink(audioPipePath.c_str());
      }
      if (!videoPipePath.empty()) {
        unlink(videoPipePath.c_str());
      }
      if (!remux.empty()) {
        queueRecordingRemux(remux);
      }
    });
#endif
    runtime.streamSpec.clear();
    runtime.streamToFile = false;
    // Per TAKE, not per session: take two must start its own frame clock.
    if (!recoveringTake) runtime.recordPacerStartMs = 0;
    // A roll continues the take, so its sound carries on through the line.
    if (!rollingSegment && !recoveringTake) {
      runtime.recordAudioDelayLine.clear();
      runtime.recordAudioDelayChunks = 0;
      runtime.recordClock = RecordClockSteer{};
      runtime.recordFrames.forgetCounts();
      runtime.recordSteady.restart();
      runtime.egressCadence.forgetCounts();
      // Kept for an encoder that is only starting again (they go by age then);
      // a take that is over gives the memory back.
      const auto index = static_cast<std::size_t>(&runtime - outputRuntimes_.data());
      if (index >= project_.outputs.size() || !project_.outputs[index].streamEnabled) runtime.recordFrames.clear();
      runtime.recordLastWritten = {};
    }
    if (!recoveringTake) {
      runtime.recordPrimingSinceMs = 0;
      runtime.recordFramesWritten = 0;
      runtime.recordFreshFrames = 0;
      runtime.lastFreshCaptureMs = 0;
    }
    // Per TAKE, not per segment: a roll is the same take continuing.
    if (!rollingSegment && !recoveringTake) {
      runtime.recordTakeFrames = 0;
      runtime.programAudioStates.erase(&runtime.streamAudioReadSamplesByDeck);
      if (runtime.meteredAudioSink == &runtime.streamAudioReadSamplesByDeck)
        runtime.meteredAudioSink = nullptr;
    }
    runtime.lastSegmentSizeCheckMs = 0;
    runtime.lastDropWarnMs = 0;
    runtime.recordDroppedFrames = 0;
    runtime.streamCommand.clear();
    if (!recoveringTake) {
      runtime.streamAudioReadSamplesByDeck.clear();
      runtime.streamAudioSampleRemainder = 0.0;
      runtime.recordStartupPackets.clear();
      runtime.recordStartupBytes = 0;
      runtime.recordStartupUnavailable = false;
      runtime.recordStartupReplayPending = false;
    }
    runtime.streamFrameWidth = 0;
    runtime.streamFrameHeight = 0;
    runtime.lastStreamCaptureSentAtMs = 0;
    resetOutputStreamFpsTelemetry(runtime);
  }

  // Stop a disabled output's encoder. Called from the render loop, which is the
  // ONLY place that runs for a disabled output: renderOutputWindow holds the
  // other teardown but the loop never calls it once the output is off, and
  // clearDisabledOutputWindow returns immediately for a stream output because
  // it has no window. So nothing stopped the encoder -- and turning an output
  // off is exactly what STOP RECORDING does. MEASURED: ffmpeg ran on holding
  // the file open, outlived the app, and the next start reused it, appending
  // three separate takes into one file (8s -> 20s -> 32s).
  //
  // Guarded so the common case (an output that has been off all show) costs a
  // pointer check per frame rather than a full teardown.
  void stopEgressForDisabledOutput(int outputIndex) {
    if (outputIndex == scopesOutputIndex() && scopesCaptureRenderer_) releaseScopesCapture();
    OutputRuntime* runtime = runtimeForOutput(outputIndex);
    if (!runtime) {
      return;
    }
    const bool egressAlive =
      runtime->streamWriter != nullptr
#ifdef _WIN32
      || runtime->streamProcess.running();
#else
      || runtime->streamPid > 0;
#endif
    if (!egressAlive) {
      return;
    }
    stopOutputStreamRuntime(*runtime);
    resetOutputStreamFpsTelemetry(*runtime);
  }

  void stopOutputStream(int outputIndex) {
    OutputRuntime* runtime = runtimeForOutput(outputIndex);
    if (!runtime) {
      return;
    }
    stopOutputStreamRuntime(*runtime);
  }

  // The encoder's stderr for output n, in the state folder (never the data
  // folder: a Mac bundle's is read-only).
  std::string outputStreamLogPath(int outputIndex) const {
    std::error_code ec;
    const fs::path dir = Paths::stateDir() / "logs";
    fs::create_directories(dir, ec);
    // Each launch its own file, four kept in turn: an encoder still finishing
    // (a rolled segment, a restart) wrote into the next one's truncated log,
    // and its words were reported as the new stream's (Codex review 11-26).
    static std::atomic<unsigned> launches {0};
    const char slot = static_cast<char>('a' + launches.fetch_add(1, std::memory_order_relaxed) % 4);
    return (dir / ("stream-" + std::to_string(outputIndex + 1) + "-" + slot + ".log")).string();
  }

  // The last two things the encoder said (it runs at -loglevel error, so only
  // errors), on one line; empty when it said nothing.
  static std::string streamEncoderSaid(const OutputRuntime& runtime) {
    if (runtime.streamLogPath.empty()) return {};
    std::ifstream in(runtime.streamLogPath, std::ios::binary);
    if (!in) return {};
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(in, line)) {
      while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
      if (!line.empty()) lines.push_back(line);
    }
    std::string said;
    for (std::size_t k = lines.size() > 2 ? lines.size() - 2 : 0; k < lines.size(); ++k) {
      if (!said.empty()) said += " / ";
      said += lines[k];
    }
    if (said.size() > 240) said = said.substr(0, 237) + "...";
    // STATUS quotes its values ("health_reason=..."): a quote inside would end
    // the field there for Companion and every script reading it
    std::replace(said.begin(), said.end(), '"', '\'');
    return said;
  }

#ifdef _WIN32
  // Windows: spawn ffmpeg with stdin pipe for video input.
  // The args should use "pipe:0" or "-" as the input path for reading from stdin.
  // A Windows child gets exactly one piped stdin, which video already uses, so
  // audio needs its own channel. A NAMED PIPE is the way: ffmpeg opens it by
  // path like any other input, and converting the handle to a CRT fd afterwards
  // means the existing writer code works unchanged.
  std::string createOutputAudioPipe(OutputRuntime& runtime, int outputIndex) {
    // UNIQUE PER START. The name used to be just pid-outputIndex, i.e. the same
    // string for every take on an output, and the pipe is created with
    // nMaxInstances = 1. Starting a second recording while the previous
    // instance was still closing therefore failed, and the encoder died and was
    // retried until the old handle finally went away. MEASURED: take one wrote
    // a single clean file; take two produced two stray 0.055-second fragments
    // first. The POSIX fifo path already stamps its name for this reason.
    static std::atomic<unsigned> pipeSerial {0};
    const std::string name = "\\\\.\\pipe\\deckboy-audio-" +
                             std::to_string(GetCurrentProcessId()) + "-" +
                             std::to_string(outputIndex) + "-" +
                             std::to_string(pipeSerial.fetch_add(1,
                                              std::memory_order_relaxed));
    HANDLE h = CreateNamedPipeA(
      name.c_str(),
      PIPE_ACCESS_OUTBOUND,
      PIPE_TYPE_BYTE | PIPE_WAIT,
      1,                      // one client: ffmpeg
      1 << 20, 1 << 20,       // 1MB each way, ample for 48k stereo
      0, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
      return {};
    }
    runtime.streamAudioPipeHandle = reinterpret_cast<void*>(h);
    runtime.streamAudioPipeName = name;
    runtime.streamAudioPipeConnecting = false;
    return name;
  }

  // ConnectNamedPipe BLOCKS until ffmpeg opens its end, so it cannot run on the
  // main thread -- arming an output would freeze the UI until the encoder got
  // round to it. Detached, and it publishes the fd when the connection lands.
  void connectOutputAudioPipeAsync(OutputRuntime& runtime) {
    HANDLE h = reinterpret_cast<HANDLE>(runtime.streamAudioPipeHandle);
    if (h == nullptr || h == INVALID_HANDLE_VALUE) return;
    auto writer = runtime.streamWriter;
    runtime.streamAudioPipeConnecting = true;   // from here the thread owns h (stopOutputStreamRuntime)
    std::thread([h, writer]() {
      deckboyReleaseSdlStateAtThreadExit();
      const BOOL ok = ConnectNamedPipe(h, nullptr);
      if (!ok && GetLastError() != ERROR_PIPE_CONNECTED) {
        CloseHandle(h);
        failFileAudioConnect(writer);
        return;
      }
      if (writer) {   // woken by the stop's throwaway client, not the encoder
        std::lock_guard<std::mutex> lock(writer->mutex);
        if (writer->stop) {
          CloseHandle(h);
          return;
        }
      }
      const int fd = _open_osfhandle(reinterpret_cast<intptr_t>(h), 0);
      if (fd < 0) {
        CloseHandle(h);
        failFileAudioConnect(writer);
        return;
      }
      if (writer) {
        // Teardown can win the race with ConnectNamedPipe. Publish only to a
        // live writer; otherwise this detached connector would leak its fd.
        {
          std::lock_guard<std::mutex> audioLock(writer->audioMutex);
          std::lock_guard<std::mutex> lock(writer->mutex);
          if (writer->stop) { _close(fd); return; }
          writer->audioPipeFd.store(fd, std::memory_order_release);
        }
        writer->audioCv.notify_one();
      } else {
        _close(fd);
      }
    }).detach();
  }

  bool spawnOutputStreamProcess(OutputRuntime& runtime,
                                const std::vector<std::string>& args) {
    if (args.empty()) {
      return false;
    }
    runtime.streamProcess.stop();
    SpawnOptions options = SpawnOptions::pipedStdin();
    options.stdinBufferBytes = std::size_t {1} << 20;
    if (!runtime.streamLogPath.empty()) {   // what the encoder says, kept (streamEncoderSaid)
      options.stderrMode = StdioMode::File;
      options.stderrPath = runtime.streamLogPath;
    }
    if (!spawnProcess(runtime.streamProcess, args, options)) {
      return false;
    }
    return runtime.streamProcess.writeFd >= 0;
  }
#else
  // ffmpeg opens its inputs in order and reads the video one before it opens
  // this, so waiting for it here would deadlock against the video writer that
  // has not started yet. Detached, polling the FIFO until ffmpeg's end is open
  // (ENXIO until then), and publishing to a live writer only -- the same
  // contract as the Windows named-pipe connector.
  void connectOutputAudioPipeAsync(OutputRuntime& runtime) {
    const std::string path = runtime.streamAudioPipePath;
    auto writer = runtime.streamWriter;
    if (path.empty() || !writer) return;
    std::thread([path, writer]() {
      deckboyReleaseSdlStateAtThreadExit();
      const Uint64 deadline = SDL_GetTicks() + 15000;
      int fd = -1;
      while (fd < 0 && SDL_GetTicks() < deadline) {
        {
          std::lock_guard<std::mutex> lock(writer->mutex);
          if (writer->stop) return;
        }
        fd = open(path.c_str(), O_WRONLY | O_NONBLOCK);
        if (fd >= 0) break;
        if (errno != ENXIO && errno != EINTR && errno != ENOENT) {
          failFileAudioConnect(writer);
          return;
        }
        deckboyDelay(10);
      }
      if (fd < 0) { failFileAudioConnect(writer); return; }
      setCloseOnExec(fd);
      setFdBlockingMode(fd, true);
      {
        std::lock_guard<std::mutex> audioLock(writer->audioMutex);
        std::lock_guard<std::mutex> lock(writer->mutex);
        if (writer->stop) { close(fd); return; }
        writer->audioPipeFd.store(fd, std::memory_order_release);
      }
      writer->audioCv.notify_one();
    }).detach();
  }

  bool spawnOutputStreamProcess(OutputRuntime& runtime,
                                const std::vector<std::string>& args,
                                const std::string& videoInputPath) {
    if (args.empty() || videoInputPath.empty()) {
      return false;
    }

    unlink(videoInputPath.c_str());
    if (mkfifo(videoInputPath.c_str(), 0600) != 0) {
      return false;
    }

    const std::string logPath = runtime.streamLogPath;   // read before the fork
    pid_t pid = fork();
    if (pid < 0) {
      unlink(videoInputPath.c_str());
      return false;
    }

    if (pid == 0) {
      if (!logPath.empty()) {   // what the encoder says, kept (streamEncoderSaid)
        int errFd = open(logPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (errFd >= 0) {
          dup2(errFd, STDERR_FILENO);
          close(errFd);
        }
      }
      int stdinFd = open("/dev/null", O_RDONLY);
      if (stdinFd >= 0) {
        dup2(stdinFd, STDIN_FILENO);
        close(stdinFd);
      }
      int stdoutFd = open("/dev/null", O_WRONLY);
      if (stdoutFd >= 0) {
        dup2(stdoutFd, STDOUT_FILENO);
        close(stdoutFd);
      }

      std::vector<char*> argv;
      argv.reserve(args.size() + 1);
      for (const auto& arg : args) {
        argv.push_back(const_cast<char*>(arg.c_str()));
      }
      argv.push_back(nullptr);
      execvp(argv[0], argv.data());
      _exit(127);
    }

    int videoFd = -1;
    Uint64 deadline = SDL_GetTicks() + 1000;
    while (videoFd < 0 && SDL_GetTicks() < deadline) {
      videoFd = open(videoInputPath.c_str(), O_WRONLY | O_NONBLOCK);
      if (videoFd >= 0) {
        break;
      }
      if (errno != ENXIO && errno != ENOENT && errno != EINTR) {
        break;
      }
      deckboyDelay(10);
    }
    if (videoFd < 0) {
      kill(pid, SIGTERM);
      int status = 0;
      waitpid(pid, &status, 0);
      unlink(videoInputPath.c_str());
      return false;
    }

    runtime.streamPid = pid;
    runtime.streamVideoPipePath = videoInputPath;
    runtime.streamPipeFd = videoFd;
    runtime.streamAudioPipeFd = -1;
    setCloseOnExec(runtime.streamPipeFd);
    setFdBlockingMode(runtime.streamPipeFd, true);
#ifdef F_SETPIPE_SZ
    (void) fcntl(runtime.streamPipeFd, F_SETPIPE_SZ, 1 << 20);   // 64 KB otherwise: a 4K picture was 500 waits
#endif
    return true;
  }
#endif

  void primeOutputStreamAudioReadPositions(int outputIndex, OutputRuntime& runtime) {
    runtime.streamAudioReadSamplesByDeck.clear();
    inputAudioRing_.primeEndPositions({0},
      runtime.inputAudioReadSamplesBySink[&runtime.streamAudioReadSamplesByDeck]);
    runtime.streamAudioDecks = streamAudioDecksForOutput(outputIndex);
    deckAudioRing_.primeEndPositions(runtime.streamAudioDecks,
                                     runtime.streamAudioReadSamplesByDeck);
    runtime.streamAudioOwedSamples = 0;
    runtime.streamAudioDecksQuiet = true;
  }

  // ── flushOutputStreamAudioTail ──────────────────────────────────────────────
  // The last few milliseconds of a take. The pull takes fewer samples than a
  // frame's worth whenever the decks are momentarily behind (see
  // collectOutputAudioFrameSamples), so when recording stops there is still
  // sound in the ring that was played but never written: MEASURED, the audio
  // track finished 50ms before the picture. This hands it over before the
  // writer is told to stop -- its audio thread drains what is pending before it
  // exits, so the samples reach the encoder.
  //
  // A deck that has gone quiet is not waited for and nothing is padded: a short
  // tail is honest, a tail of manufactured silence is not.
  void flushOutputStreamAudioTail(OutputRuntime& runtime) {
    if (!runtime.streamWriter || runtime.streamAudioDecks.empty() ||
        runtime.streamAudioOwedSamples == 0) {
      return;
    }
    const std::size_t mixable = deckAudioRing_.mixableSamples(
      runtime.streamAudioDecks, runtime.streamAudioReadSamplesByDeck, 2000);
    if (mixable == deckboy::core::DeckAudioRing::kUnlimited || mixable == 0) {
      return;
    }
    std::uint64_t take = std::min<std::uint64_t>(runtime.streamAudioOwedSamples, mixable);
    take -= take % 2;
    if (take == 0) {
      return;
    }
    std::vector<std::int32_t> mixed(static_cast<std::size_t>(take), 0);
    deckAudioRing_.mixDecks(runtime.streamAudioDecks,
                            runtime.streamAudioReadSamplesByDeck, mixed,
                            static_cast<std::size_t>(take), project_.decks.size());
    auto out = runtime.programAudioStates[&runtime.streamAudioReadSamplesByDeck].process(mixed);
    runtime.streamAudioOwedSamples -= take;
    pushOutputStreamAudio(runtime.streamWriter, out);
  }

  // NDI audio priming and sample collection — cross-platform (used by NDI send
  // and potentially DeckLink audio). Moved out of #ifndef _WIN32 so NDI audio
  // works on Windows.
  void primeOutputNdiAudioReadPositions(int outputIndex, OutputRuntime& runtime) {
    runtime.programAudioStates.erase(&runtime.ndiAudioReadSamplesByDeck);
    inputAudioRing_.primeEndPositions({0},
      runtime.inputAudioReadSamplesBySink[&runtime.ndiAudioReadSamplesByDeck]);
    runtime.ndiAudioReadSamplesByDeck.clear();
    deckAudioRing_.primeEndPositions(streamAudioDecksForOutput(outputIndex),
                                     runtime.ndiAudioReadSamplesByDeck);
  }

  std::vector<std::int16_t> collectOutputAudioFrameSamples(
      int outputIndex,
      std::map<int, std::uint64_t>& readSamplesByDeck,
      double& sampleRemainder,
      double fpsHint,
      std::uint64_t* owedSamples = nullptr,
      bool* quiet = nullptr,
      RecordClockSteer* steer = nullptr) {
    constexpr int kSampleRate = 48000;
    constexpr int kChannels = 2;

    // Must be the SAME rate the video is written at, or audio and video drift:
    // this decides how many samples accompany one frame.
    const double fps =
      (outputIndex >= 0 && outputIndex < static_cast<int>(project_.outputs.size()) &&
       outputStreamProtocolIsFile(
         normalizeOutputStreamProtocol(project_.outputs[outputIndex].streamProtocol)))
        ? recordingFps(fpsHint)
        : outputStreamFps(fpsHint);
    double exactFrames = (static_cast<double>(kSampleRate) / std::max(1.0, fps)) + sampleRemainder;
    int sampleFrames = std::max(1, static_cast<int>(std::floor(exactFrames)));
    sampleRemainder = exactFrames - static_cast<double>(sampleFrames);
    int interleavedSamples = sampleFrames * kChannels;

    // CARRY A SHORT CHUNK, DO NOT PAD IT. The decks push audio at the sound
    // card's cadence and this pull happens at the recording's frame rate, so
    // the ring is regularly a few milliseconds short of one frame's worth for a
    // moment. Taking the shortfall as silence wrote that hole into the file for
    // good -- three runs of 5-19ms in every five-second take, measured. The
    // samples are still in the ring (the read position only advanced by what
    // was mixed), so this takes fewer samples now and more on a later frame.
    // Nothing else is anchored to the chunk length: the encoder reads PCM as a
    // stream, and sync comes from the RATE, which this preserves exactly.
    //
    // The carry is capped, and the cap is a SYNC tolerance, not a buffer size.
    // Audio the recorder could not take yet is written later than the picture it
    // belongs with, and a deck never runs faster than realtime, so a debt taken
    // on is never repaid on its own -- it becomes a fixed offset for the rest of
    // the take. MEASURED with a 400ms cap: no holes anywhere, but the sound ran
    // up to 213ms ahead of the picture. Past the cap the chunk is filled out
    // with silence, which is also the honest answer for a deck that has stopped
    // and would otherwise starve the encoder -- on a network sink that wedges it
    // hard (see the note where a stream's audio is pushed).
    constexpr std::uint64_t kMaxCarrySamples = 48000 * kChannels * 6 / 100;  // 60ms
    if (owedSamples != nullptr) {
      const std::size_t mixable = deckAudioRing_.mixableSamples(
        streamAudioDecksForOutput(outputIndex), readSamplesByDeck);
      const bool decksQuiet = (mixable == deckboy::core::DeckAudioRing::kUnlimited);
      // A DECK THAT HAS JUST OPENED ITS MOUTH OWES NOTHING FOR THE SILENCE
      // BEFORE IT. Audio reaches this ring once the device has actually played
      // it, so the first ~130ms of a take is legitimately silent -- the sound
      // had not been heard yet either. Counting that as a debt made the take
      // start with a 90ms hole and then run permanently early. Measured on real
      // hardware: 90ms and 20ms holes at the head of every take, gone with this.
      if (quiet != nullptr) {
        if (*quiet && !decksQuiet) {
          *owedSamples = 0;
        }
        *quiet = decksQuiet;
      }
      *owedSamples += static_cast<std::uint64_t>(interleavedSamples);
      // The recording's clock reads the balance HERE, before the take: the
      // sound the ring holds unread less the sound the frames have asked for.
      if (steer != nullptr) {
        if (decksQuiet) {
          steer->quiet();
        } else {
          steer->observe((static_cast<double>(mixable) - static_cast<double>(*owedSamples)) /
                           static_cast<double>(kSampleRate * kChannels),
                         1.0 / std::max(1.0, fps));
        }
      }
      std::uint64_t take = std::min<std::uint64_t>(*owedSamples, mixable);
      if (*owedSamples - take > kMaxCarrySamples) {
        take = *owedSamples - kMaxCarrySamples;
      }
      // Whole sample frames only: half a frame would swap the channels for the
      // rest of the take.
      take -= take % static_cast<std::uint64_t>(kChannels);
      *owedSamples -= take;
      interleavedSamples = static_cast<int>(take);
      if (interleavedSamples <= 0) {
        return {};
      }
    }

    std::vector<std::int32_t> mixed(interleavedSamples, 0);

    deckAudioRing_.mixDecks(streamAudioDecksForOutput(outputIndex),
                            readSamplesByDeck, mixed,
                            static_cast<std::size_t>(interleavedSamples),
                            project_.decks.size());

    // Live input, summed with the deck mix. This reaches the STREAM and the
    // RECORDING but never the speakers, which is deliberate -- see
    // Project::audioInputToProgram.
    if (project_.audioInputToProgram) {
      if (OutputRuntime* runtime = runtimeForOutput(outputIndex)) {
        auto& inputRead = runtime->inputAudioReadSamplesBySink[&readSamplesByDeck];
        if (inputRead.empty()) inputAudioRing_.primeEndPositions({0}, inputRead);
        inputAudioRing_.mixDecks({0}, inputRead, mixed,
          static_cast<std::size_t>(interleavedSamples), 1);
      }
    }

    if (OutputRuntime* runtime = runtimeForOutput(outputIndex)) {
      const void* sink = &readSamplesByDeck;
      // Prefer the recorded/streamed mix for the monitor when it is present.
      if (!runtime->meteredAudioSink || sink == &runtime->streamAudioReadSamplesByDeck)
        runtime->meteredAudioSink = sink;
      return runtime->programAudioStates[sink].process(mixed);
    }
    std::vector<std::int16_t> out(interleavedSamples, 0);
    for (int i = 0; i < interleavedSamples; ++i) {
      out[i] = static_cast<std::int16_t>(std::clamp(mixed[i], -32768, 32767));
    }
    return out;
  }

  bool ensureOutputStreamRunning(int outputIndex, int width, int height, double fpsHint) {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) {
      return false;
    }
    OutputTarget& output = project_.outputs[outputIndex];
    OutputRuntime* runtime = runtimeForOutput(outputIndex);
    if (!runtime || !runtime->outputRenderer) {
      setOutputHealthState(outputIndex, OutputHealthState::Error, "stream runtime unavailable");
      return false;
    }
    if (!output.streamEnabled) {
      stopOutputStreamRuntime(*runtime);
      if (output.enabled) {
        setOutputHealthState(outputIndex, OutputHealthState::Armed);
      }
      return false;
    }
    Uint64 nowMs = SDL_GetTicks();
    if (runtime->streamStartFailed &&
        runtime->streamRestartBlockedUntilMs > nowMs) {
      setOutputHealthState(outputIndex, OutputHealthState::Recovering,
        runtime->streamFailureReason.empty() ? std::string("stream retrying")
                                             : "stream retrying: " + runtime->streamFailureReason);
      return false;
    }
    width = std::max(1, width);
    height = std::max(1, height);
    output.streamProtocol = normalizeOutputStreamProtocol(output.streamProtocol);
    output.streamBitrateKbps = std::clamp(output.streamBitrateKbps, 500, 50000);
    if (trim(output.streamUrl).empty()) {
      output.streamUrl = defaultOutputStreamUrl(output.streamProtocol, outputIndex);
    }
    std::string desiredSpec = buildOutputStreamSpec(outputIndex, width, height, fpsHint);
    bool processAlive = false;
#ifdef _WIN32
    processAlive = runtime->streamProcess.running();
#else
    processAlive = runtime->streamPid > 0;
#endif
    if (runtime->streamSpec == desiredSpec && processAlive) {
      if (output.enabled) {
        setOutputHealthState(outputIndex, OutputHealthState::Live);
      }
      return true;
    }
    // A RECORDING never restarts mid-take. Restarting closes the current file
    // and opens a new one, so a spec change a few frames in silently splits the
    // take in two and the operator loses the top of it in a stray fragment.
    // MEASURED: every recording produced an extra 0.088-second file -- two
    // frames -- before the real one, because the fps in the spec settles just
    // after the output comes up.
    //
    // A network sink genuinely should re-dial on a parameter change; a file
    // sink should keep writing with the parameters it opened with. The new
    // settings apply to the NEXT take, which is when the operator expects them.
    if (processAlive && !runtime->streamSpec.empty() && runtime->streamToFile) {
      if (output.enabled) {
        setOutputHealthState(outputIndex, OutputHealthState::Live);
      }
      return true;
    }

    // Captured and put back around the stop below. That call clears the take
    // counter -- correctly, it is the generic teardown -- but it runs HERE, on
    // the way in, immediately before the arguments are built. So the segment's
    // timecode offset was read after the thing that zeroes it and every
    // segment started at the take's base value, which is the whole defect this
    // counter exists to fix.
    const bool replayPending = runtime->recordStartupReplayPending;
    const std::uint64_t takeFramesSoFar = replayPending
      ? runtime->recordTakeFrames - std::min<std::uint64_t>(runtime->recordTakeFrames, runtime->recordStartupPackets.size())
      : runtime->recordTakeFrames;
    stopOutputStreamRuntime(*runtime, false, replayPending);
    runtime->recordTakeFrames = replayPending ? takeFramesSoFar + runtime->recordStartupPackets.size() : takeFramesSoFar;
    setOutputHealthState(outputIndex, OutputHealthState::Recovering, "starting stream");
    if (outputStreamProtocolIsWeb(normalizeOutputStreamProtocol(project_.outputs[outputIndex].streamProtocol))) {
      // Its viewers are on the web monitor, so routing an output to WEB
      // switches the monitor on; and the encoder needs its socket to exist.
      if (!project_.webMonitorEnabled) {
        setWebMonitorEnabled(true);
      }
      ensureWebIngest(outputIndex);
      {
        auto& slot = webMonitorSlots_[static_cast<std::size_t>(outputIndex)];
        std::lock_guard<std::mutex> lock(slot.mutex);
        const double rate = outputStreamFps(fpsHint);
        slot.avFragmentSeconds = std::max(1, static_cast<int>(std::lround(rate * 0.5))) / rate;
      }
    }
#ifdef _WIN32
    // Windows: video over stdin (pipe:0), audio over a named pipe. The pipe
    // must EXIST before ffmpeg starts, or its open fails and the encoder dies
    // with a confusing "no such file" on an input the operator never chose.
    const std::string audioPipeName = createOutputAudioPipe(*runtime, outputIndex);
    std::vector<std::string> args =
      buildOutputStreamArgs(outputIndex, width, height, fpsHint, "", audioPipeName,
                            takeFramesSoFar);
    // Remove -nostdin since we're piping video via stdin
    args.erase(std::remove(args.begin(), args.end(), "-nostdin"), args.end());
#else
    std::string videoInputPath = (fs::temp_directory_path() /
      ("deckboy_stream_video_" + std::to_string(outputIndex) + "_" + std::to_string(SDL_GetTicks()) + ".fifo")).string();
    // SOUND ON macOS AND LINUX. Only Windows had an audio pipe: here ffmpeg was
    // given no audio input at all and filled the track with anullsrc, so every
    // stream, recording and Web Monitor on these platforms carried SILENCE --
    // and the Web Monitor, which will not drop a sample, waited forever for a
    // pipe that never came and restarted its encoder in a loop. A FIFO beside
    // the video one, connected in the background as the Windows pipe is.
    std::string audioInputPath = (fs::temp_directory_path() /
      ("deckboy_stream_audio_" + std::to_string(outputIndex) + "_" + std::to_string(SDL_GetTicks()) + ".fifo")).string();
    unlink(audioInputPath.c_str());
    if (mkfifo(audioInputPath.c_str(), 0600) != 0) {
      audioInputPath.clear();   // silence, as before, rather than no stream
    }
    runtime->streamAudioPipePath = audioInputPath;
    std::vector<std::string> args = buildOutputStreamArgs(
      outputIndex, width, height, fpsHint, videoInputPath, audioInputPath, takeFramesSoFar);
#endif
    runtime->streamHdr = hdrRecordingFor(outputIndex) &&
      !outputStreamProtocolIsWeb(normalizeOutputStreamProtocol(project_.outputs[outputIndex].streamProtocol));
    if (runtime->streamHdr) {
      const OutputRuntime& source = outputRuntimes_[static_cast<std::size_t>(hdrRecordingSource(outputIndex))];
      runtime->streamHdrWidth = source.compositorWidth;
      runtime->streamHdrHeight = source.compositorHeight;
    }
    runtime->hdrRecordFrame = {};
    if (args.empty()) {
      runtime->streamStartFailed = true;
      runtime->streamRestartBlockedUntilMs = SDL_GetTicks() + 1500;
      stopOutputStreamRuntime(*runtime);
      setOutputHealthState(outputIndex, OutputHealthState::Error, "stream command invalid");
      return false;
    }
    runtime->streamLogPath = outputStreamLogPath(outputIndex);
#ifdef _WIN32
    if (!spawnOutputStreamProcess(*runtime, args)) {
#else
    if (!spawnOutputStreamProcess(*runtime, args, videoInputPath)) {
#endif
      stopOutputStreamRuntime(*runtime);
      if (!runtime->streamStartFailed && outputIndex == project_.focusedOutputIndex) {
        triggerToast("stream failed");
      }
      runtime->streamStartFailed = true;
      runtime->streamRestartBlockedUntilMs = SDL_GetTicks() + 1500;
      setOutputHealthState(outputIndex, OutputHealthState::Error, "stream process failed");
      return false;
    }
    runtime->streamSpec = desiredSpec;
    runtime->streamToFile = outputStreamProtocolIsFile(
      normalizeOutputStreamProtocol(project_.outputs[outputIndex].streamProtocol));
    // A LIVE STREAM KEEPS THE RATE IT DIALLED WITH.
    //
    // The rate is part of the encoder's command line, so changing it means a
    // new encoder, which means dropping the connection and dialling again. It
    // changes the moment a cue is taken -- the hint comes from the cue's own
    // fps, so 30.00 becomes 23.98 and the stream reconnects underneath the
    // operator at the worst possible moment.
    //
    // Down a wire that is fatal rather than untidy: the first encoder still
    // holds the socket, and an SRT or RTMP listener accepts ONE caller, so the
    // replacement blocks on connect for ever. It never reads its input, the
    // writer's blocking write never returns, and the stream is dead with the
    // health readout still saying "live". UDP survived only because it has no
    // connection to lose.
    runtime->streamLockedFps = runtime->streamToFile ? 0.0
                                                     : outputStreamFps(fpsHint);
    runtime->streamStartedAtMs = SDL_GetTicks();
    runtime->streamLastDrainAtMs = runtime->streamStartedAtMs;
    runtime->streamLastSeenWritten = 0;
    runtime->streamRateSampledAtMs = runtime->streamStartedAtMs;
    runtime->streamRateSampleBytes = 0;
    runtime->streamMeasuredKbps = 0.0;
    runtime->streamCommand = shellCommandString(args);
    {
      // Which encoder this take uses, in the log: a GPU or a CPU take differ
      // in what the machine can hold, and nothing else shows which it got.
      const auto codec = std::find(args.begin(), args.end(), std::string("-c:v"));
      const std::string encoder = (codec != args.end() && codec + 1 != args.end()) ? *(codec + 1) : std::string();
      runtime->streamUsedHardware = encoderIsHardware(encoder);
      if (!refusedTakePath_.empty()) {
        std::error_code ec;
        if (fs::exists(refusedTakePath_, ec) && fs::file_size(refusedTakePath_, ec) == 0 && !ec) {
          fs::remove(refusedTakePath_, ec);
        }
        refusedTakePath_.clear();
      }
      if (runtime->streamToFile) {
        renderDiagnosticLog("record: video encoder " + encoder +
                            (runtime->streamUsedHardware ? " (graphics card)" : ""));
      }
    }
    runtime->streamFrameWidth = width;
    runtime->streamFrameHeight = height;
    if (!replayPending) {
      runtime->streamAudioSampleRemainder = 0.0;
      primeOutputStreamAudioReadPositions(outputIndex, *runtime);
    }
    runtime->streamStartFailed = false;
    runtime->streamRestartBlockedUntilMs = 0;
#ifdef _WIN32
    const bool realAudioPipe = !audioPipeName.empty();
#else
    const bool realAudioPipe = !audioInputPath.empty();
#endif
    startOutputStreamWriter(*runtime, outputStreamProtocolIsWeb(
      normalizeOutputStreamProtocol(output.streamProtocol)),
      deckboy::core::record_file_audio::configured(runtime->streamToFile, realAudioPipe));
    // Must come AFTER the writer exists: the connect thread publishes the fd
    // into it once ffmpeg opens the pipe.
    connectOutputAudioPipeAsync(*runtime);
    if (replayPending && runtime->streamWriter) {
      auto writer = runtime->streamWriter;
      // Queue the original prefix before any new frame or audio. The video
      // buffers are shared; the PCM is copied in the same order.
      std::vector<std::int16_t> pcm;
      for (const auto& packet : runtime->recordStartupPackets) {
        pcm.insert(pcm.end(), packet.audioSamples.begin(), packet.audioSamples.end());
      }
      {
        std::lock_guard<std::mutex> lock(writer->mutex);
        writer->maxQueued = std::max(writer->maxQueued, runtime->recordStartupPackets.size() + 8);
        for (auto& packet : runtime->recordStartupPackets) {
          packet.audioSamples.clear(); // PCM is handed to the audio pipe below
          writer->queue.push_back(std::move(packet));
          ++writer->packetsQueued;
        }
      }
      pushOutputStreamAudio(writer, pcm);
      writer->cv.notify_one();
      runtime->recordStartupPackets.clear();
      runtime->recordStartupBytes = 0;
      runtime->recordStartupReplayPending = false;
      runtime->recordStartupUnavailable = true; // CPU retry, never cache it again
    }
    setOutputHealthState(outputIndex, OutputHealthState::Live);
    return true;
  }

  bool rotateCapturedFramePixels(const std::vector<std::uint8_t>& sourcePixels,
                                 int sourceW,
                                 int sourceH,
                                 int orientationDegrees,
                                 std::vector<std::uint8_t>& destPixels,
                                 int& destW,
                                 int& destH) const {
    int normalized = normalizeOutputOrientationDegrees(orientationDegrees);
    if (sourceW <= 0 || sourceH <= 0) {
      return false;
    }
    if (normalized == 0) {
      destW = sourceW;
      destH = sourceH;
      destPixels = sourcePixels;
      return true;
    }

    if (normalized == 90 || normalized == 270) {
      destW = sourceH;
      destH = sourceW;
    } else {
      destW = sourceW;
      destH = sourceH;
    }
    destPixels.assign(static_cast<size_t>(destW) * static_cast<size_t>(destH) * 4u, 0);
    if (destPixels.empty()) {
      return false;
    }

    for (int y = 0; y < sourceH; ++y) {
      for (int x = 0; x < sourceW; ++x) {
        int dx = x;
        int dy = y;
        if (normalized == 90) {
          dx = sourceH - 1 - y;
          dy = x;
        } else if (normalized == 180) {
          dx = sourceW - 1 - x;
          dy = sourceH - 1 - y;
        } else if (normalized == 270) {
          dx = y;
          dy = sourceW - 1 - x;
        }
        size_t srcOffset = (static_cast<size_t>(y) * static_cast<size_t>(sourceW) + static_cast<size_t>(x)) * 4u;
        size_t dstOffset = (static_cast<size_t>(dy) * static_cast<size_t>(destW) + static_cast<size_t>(dx)) * 4u;
        std::memcpy(destPixels.data() + dstOffset, sourcePixels.data() + srcOffset, 4u);
      }
    }
    return true;
  }

  // ── Program-monitor tap ───────────────────────────────────────────────────
  // The control window used to preview the *decoder's* frame. On the GPU
  // zero-copy path that meant a full-resolution hwframe download, which is far
  // too expensive per frame, so it ran at ~10fps and visibly trailed the
  // program feed. Instead, sample the output's finished composite here — on
  // the output's own render pass, once per presented frame — scaled down to a
  // preview-sized target first. The readback is ~0.5MB instead of 3-12MB, so
  // it can run every frame, and because it is taken from the same pass that
  // presents, the preview cannot drift away from the output.
  //
  // Tapped BEFORE warp/AOI/edge-blend (those are applied at present time in
  // presentOutputCompositorToWindow): the monitor shows the programme, not one
  // projector's correction of it. EXCEPT while the warp editor is open on this
  // output (previewTapShowsWarp): then the tap is drawn the way the window
  // presents it, so the warp shows in the monitor and the handles -- drawn
  // where the corners land -- sit on the picture's own corners. Before, they
  // floated over a flat picture and only the projector showed the warp.
  static constexpr int kPreviewTapMaxW = 640;
  static constexpr int kPreviewTapMaxH = 360;

  bool captureOutputPreviewTap(OutputRuntime& runtime, const SDL_Rect& sourceRect,
                               int outputIndex = -1, int presentW = 0, int presentH = 0) {
    if (!runtime.outputRenderer || !runtime.compositorTexture) {
      return false;
    }
    // Only a window warps, so an output with no window keeps the flat tap.
    const bool warped = presentW > 0 && presentH > 0 && previewTapShowsWarp(outputIndex);
    int srcW = std::max(1, warped ? presentW : sourceRect.w);
    int srcH = std::max(1, warped ? presentH : sourceRect.h);
    // Fit the output's aspect inside the preview budget; never upscale.
    double scale = std::min({1.0,
                             static_cast<double>(kPreviewTapMaxW) / srcW,
                             static_cast<double>(kPreviewTapMaxH) / srcH});
    int tapW = std::max(2, static_cast<int>(std::lround(srcW * scale)) & ~1);
    int tapH = std::max(2, static_cast<int>(std::lround(srcH * scale)) & ~1);

    // WITHOUT WAITING ON THE GPU, where the renderer allows it.
    //
    // SDL_RenderReadPixels makes the output pass wait for the GPU to finish
    // the frame. Measured with every core busy: that wait was 15-57ms of a
    // 16.7ms frame and every hitch the output showed was inside it -- the
    // control window's monitor was what made the programme stutter while a
    // game ran beside it. The staging ring copies and maps a frame from two
    // ticks back instead, which a monitor thumbnail can easily afford. The
    // ring is BGRA (it is shared with recording), so the tap target is too.
    const bool tapAsync = !runtime.previewTapReadbackUnavailable &&
                          egressReadbackMode() == kEgressReadbackAuto;
    const SDL_PixelFormat tapFormat = tapAsync ? SDL_PIXELFORMAT_BGRA32
                                               : SDL_PIXELFORMAT_RGBA32;
    if (runtime.previewTapTexture &&
        (runtime.previewTapTextureW != tapW || runtime.previewTapTextureH != tapH ||
         runtime.previewTapTexture->format != tapFormat)) {
      SDL_DestroyTexture(runtime.previewTapTexture);
      runtime.previewTapTexture = nullptr;
      runtime.previewTapTextureW = 0;
      runtime.previewTapTextureH = 0;
      if (runtime.previewTapReadback) {
        deckboy::gpu::destroyStagingReadback(runtime.previewTapReadback);
        runtime.previewTapReadback = nullptr;
      }
    }
    if (!runtime.previewTapTexture) {
      runtime.previewTapTexture = deckboyCreateTexture(runtime.outputRenderer,
                                                       tapFormat,
                                                       SDL_TEXTUREACCESS_TARGET,
                                                       tapW, tapH);
      if (!runtime.previewTapTexture) {
        return false;
      }
      runtime.previewTapTextureW = tapW;
      runtime.previewTapTextureH = tapH;
    }

    SDL_Texture* previousTarget = SDL_GetRenderTarget(runtime.outputRenderer);
    SDL_SetRenderTarget(runtime.outputRenderer, runtime.previewTapTexture);
    // Linear only for this downscale — nearest-neighbour minification of moving
    // video shimmers badly. The compositor's own nearest mode is restored
    // immediately so the real output present is untouched.
    SDL_ScaleMode previousScale = SDL_SCALEMODE_NEAREST;
    SDL_GetTextureScaleMode(runtime.compositorTexture, &previousScale);
    SDL_SetTextureScaleMode(runtime.compositorTexture, SDL_SCALEMODE_LINEAR);
    SDL_SetRenderDrawColor(runtime.outputRenderer, 0, 0, 0, 255);
    SDL_RenderClear(runtime.outputRenderer);
    if (warped) {
      // The window's own present, drawn small: the same warp, AOI, edge blend
      // and orientation, in the window's pixels, scaled down to the tap.
      SDL_SetRenderScale(runtime.outputRenderer,
                         static_cast<float>(tapW) / static_cast<float>(presentW),
                         static_cast<float>(tapH) / static_cast<float>(presentH));
      presentOutputCompositorToWindowLevels(outputIndex, presentW, presentH);
      SDL_SetRenderScale(runtime.outputRenderer, 1.0f, 1.0f);
    } else {
      SDL_FRect src {static_cast<float>(sourceRect.x), static_cast<float>(sourceRect.y),
                     static_cast<float>(srcW), static_cast<float>(srcH)};
      SDL_RenderTexture(runtime.outputRenderer, runtime.compositorTexture, &src, nullptr);
    }

    bool ok = false;
    bool tapDone = false;
    if (tapAsync) {
      if (!runtime.previewTapReadback) {
        runtime.previewTapReadback =
          deckboy::gpu::createStagingReadback(runtime.outputRenderer, tapW, tapH);
        runtime.previewTapReadbackUnavailable = runtime.previewTapReadback == nullptr;
        runtime.previewTapReadbackMisses = 0;
      }
      if (runtime.previewTapReadback) {
        tapDone = true;   // a miss holds the last picture; never block for one
        const std::size_t bytes = static_cast<std::size_t>(tapW) *
                                  static_cast<std::size_t>(tapH) * 4u;
        runtime.previewTapScratch.resize(bytes);
        const bool got = deckboy::gpu::stagingReadbackFrame(
          runtime.previewTapReadback, runtime.previewTapTexture,
          runtime.previewTapScratch.data(), bytes, tapW, tapH);
        if (got) {
          runtime.previewTapReadbackMisses = 0;
          runtime.previewTapPixels.resize(bytes);
          ok = SDL_ConvertPixels(tapW, tapH, SDL_PIXELFORMAT_BGRA32,
                                 runtime.previewTapScratch.data(), tapW * 4,
                                 SDL_PIXELFORMAT_RGBA32,
                                 runtime.previewTapPixels.data(), tapW * 4);
          if (ok) {
            runtime.previewTapW = tapW;
            runtime.previewTapH = tapH;
            runtime.previewTapWarped = warped;
            ++runtime.previewTapSerial;
          }
        } else if (++runtime.previewTapReadbackMisses >= 60) {
          // A second of nothing: the same retirement recording does, so the
          // monitor can never freeze on one picture while the output runs.
          deckboy::gpu::destroyStagingReadback(runtime.previewTapReadback);
          runtime.previewTapReadback = nullptr;
          runtime.previewTapReadbackUnavailable = true;
          tapDone = false;
        }
      }
    }
    if (tapDone) {
      // nothing more to read this frame
    } else if (SDL_Surface* captured = SDL_RenderReadPixels(runtime.outputRenderer, nullptr)) {
      std::size_t stride = static_cast<std::size_t>(captured->w) * 4u;
      std::size_t bytes = stride * static_cast<std::size_t>(captured->h);
      if (runtime.previewTapPixels.size() != bytes) {
        runtime.previewTapPixels.resize(bytes);
      }
      ok = !runtime.previewTapPixels.empty() &&
           SDL_ConvertPixels(captured->w, captured->h,
                             captured->format, captured->pixels, captured->pitch,
                             SDL_PIXELFORMAT_RGBA32,
                             runtime.previewTapPixels.data(),
                             static_cast<int>(stride));
      if (ok) {
        runtime.previewTapW = captured->w;
        runtime.previewTapH = captured->h;
        runtime.previewTapWarped = warped;
        ++runtime.previewTapSerial;
      }
      SDL_DestroySurface(captured);
    }

    SDL_SetTextureScaleMode(runtime.compositorTexture, previousScale);
    SDL_SetRenderTarget(runtime.outputRenderer, previousTarget);
    return ok;
  }

  void releaseOutputPreviewTap(OutputRuntime& runtime) {
    if (runtime.previewTapReadback) {
      deckboy::gpu::destroyStagingReadback(runtime.previewTapReadback);
      runtime.previewTapReadback = nullptr;
    }
    runtime.previewTapReadbackMisses = 0;
    runtime.previewTapScratch.clear();
    if (runtime.previewTapTexture) {
      SDL_DestroyTexture(runtime.previewTapTexture);
      runtime.previewTapTexture = nullptr;
    }
    runtime.previewTapTextureW = 0;
    runtime.previewTapTextureH = 0;
    runtime.previewTapPixels.clear();
    runtime.previewTapW = 0;
    runtime.previewTapH = 0;
    runtime.previewTapSerial = 0;
    runtime.previewTapWarped = false;
  }

  // Which output the control window's program monitor mirrors: the focused
  // deck's primary output, when that output is actually compositing.
  // The switched-off output whose composite the monitor shows, or -1: the
  // focused playlist's output, when it is off. DECKBOY_CPU_PREVIEW=1 keeps the
  // old monitor (the focused playlist alone, its look on the CPU), to compare.
  int monitorOnlyOutputIndex() {
    static const bool cpuPreview = [] {
      const char* e = std::getenv("DECKBOY_CPU_PREVIEW");
      return e && *e && *e != '0';
    }();
    if (cpuPreview) return -1;
    const auto tap = previewTapOutputIndex(/*allowOff=*/true);
    if (!tap || *tap < 0 || *tap >= static_cast<int>(project_.outputs.size())) return -1;
    const OutputTarget& out = project_.outputs[static_cast<std::size_t>(*tap)];
    // An output that shows the scopes is not the programme: the desk's
    // monitor keeps its own picture (and nothing would arm the analyser for
    // it while it is off).
    const std::string type = normalizeOutputType(out.outputType);
    if (out.enabled || type == "stream" || type == "scopes") return -1;
    return *tap;
  }

  // How big a switched-off output composites for the monitor: its own shape,
  // no larger than 1280x720. The monitor shows at most 640x360 of it, and the
  // effects and sources size themselves from what is drawn.
  std::pair<int, int> monitorOnlyRenderSize(int outputIndex) {
    auto [w, h] = outputRenderSizeForOutput(outputIndex);
    w = std::max(1, w);
    h = std::max(1, h);
    const double scale = std::min({1.0, 1280.0 / w, 720.0 / h});
    return {std::max(2, static_cast<int>(std::lround(w * scale)) & ~1),
            std::max(2, static_cast<int>(std::lround(h * scale)) & ~1)};
  }

  // allowOff: also answer with an output that is switched off (the monitor-
  // only pass asks this way). Otherwise an output that is off taps only while
  // the monitor-only pass is drawing it (monitorOnlyOutput_).
  // A lesson that is about one output puts that output on the monitor (the
  // two-screens lesson's Output 2); -1 otherwise, and always when no lesson runs.
  int lessonMonitorOutput_ = -1;
  // THE MONITOR'S OUTPUT, picked under the monitor (James 12-09 board, in 432
  // on 12-11): -1 is the playlist's main output, as before; otherwise that
  // output's own picture, so an output with a transition of its own can be
  // watched from the desk. Falls back to the playlist's output when the
  // picked one is off or gone.
  int monitorPickedOutput_ = -1;
  SDL_Rect monitorOutputPickRect_ {};

  void openMonitorOutputPicker(const SDL_Rect& at) {
    std::vector<std::pair<std::string, std::string>> choices;
    choices.push_back({"-1", deckboy::core::i18n::translate("The playlist's output")});
    for (int o = 0; o < static_cast<int>(project_.outputs.size()); ++o) {
      choices.push_back({std::to_string(o), outputLabel(o)});
    }
    openDropdown("monitor.output", at, choices, std::to_string(monitorPickedOutput_),
      [this](const std::string& token) { setMonitorOutput(std::atoi(token.c_str())); });
  }
  void setMonitorOutput(int o) {
    monitorPickedOutput_ = (o >= 0 && o < static_cast<int>(project_.outputs.size())) ? o : -1;
  }

  std::optional<int> previewTapOutputIndex(bool allowOff = false) {
    if (tutorial_.active && lessonMonitorOutput_ >= 0 &&
        lessonMonitorOutput_ < static_cast<int>(project_.outputs.size())) {
      return lessonMonitorOutput_;
    }
    // AN AUDITIONED DECK IS NOT ON ITS OUTPUT, so its output's composite is
    // black and tapping it would show the operator the nothing that the room
    // is correctly seeing. Refusing the tap drops the preview to the decoder
    // path, which draws the cue and applies its look itself -- see the
    // fallback in app_update.ipp.
    if (deckIsHeldOffOutput(project_.focusedDeckIndex)) {
      return std::nullopt;
    }
    if (monitorPickedOutput_ >= 0 && monitorPickedOutput_ < static_cast<int>(project_.outputs.size()) &&
        !warpEditorVisible() &&
        (project_.outputs[static_cast<std::size_t>(monitorPickedOutput_)].enabled || allowOff ||
         monitorPickedOutput_ == monitorOnlyOutput_)) {
      return monitorPickedOutput_;
    }
    auto primary = primaryOutputIndexForDeck(project_.focusedDeckIndex);
    if (!primary) {
      return std::nullopt;
    }
    // WHILE THE WARP EDITOR IS OPEN, THE MONITOR IS THE OUTPUT BEING WARPED.
    // The editor works on the focused output; the monitor tapped the deck's
    // primary one. With two window outputs on one deck -- a desk monitor and
    // the projector being lined up -- warping the projector left the monitor
    // on the other, flat output, and only the projector showed the warp
    // (James, 0.99.418). A stream draws no window, so it is never warped.
    if (warpEditorVisible()) {
      const int focused = project_.focusedOutputIndex;
      if (focused >= 0 && focused < static_cast<int>(project_.outputs.size()) && focused != *primary) {
        const OutputTarget& out = project_.outputs[static_cast<std::size_t>(focused)];
        const bool showsDeck = out.hostDeckIndex == project_.focusedDeckIndex ||
                               assignmentIndexForDeckOutput(project_.focusedDeckIndex, focused).has_value();
        if (out.enabled && outputHasScreen(out) && showsDeck) {
          return focused;
        }
      }
    }
    int outputIndex = *primary;
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) {
      return std::nullopt;
    }
    if (!project_.outputs[outputIndex].enabled && !allowOff && outputIndex != monitorOnlyOutput_) {
      return std::nullopt;
    }
    return outputIndex;
  }

  // How the recording frame gets off the GPU. AUTO takes the asynchronous
  // staging ring where the backend has one (D3D11 today) and falls back to the
  // plain synchronous read where it does not -- which is macOS and Linux.
  //
  // DECKBOY_EGRESS_READBACK=sync forces the fallback on a machine that HAS the
  // fast path, which is the only way to measure the other platforms' behaviour
  // from here. Measured on a 4K programme, 14s takes:
  //
  //     1080p50     700/700      1080p59.94  838/839
  //     2160p25     349/350      2160p50     326/700
  //
  // So the fallback is frame-exact for every raster and rate a show is likely
  // to deliver, and only 4K above 30p outruns it. The cost is the GPU round
  // trip inside SDL_RenderReadPixels (16.8-18.8ms at 4K); the CPU-side format
  // conversion is 2.9ms of it, so there is nothing to win by tightening this
  // side of the call. A ping-pong between two scale targets -- read the one the
  // GPU finished with last frame -- was tried and MEASURED NO BETTER (311 vs
  // 326 frames), because SDL copies and maps in a single call and the map waits
  // on the copy regardless of the texture's age. Closing the 4K gap needs a
  // real per-backend async path (GL pixel buffer objects, a Metal blit with a
  // completion handler), not a rearrangement of SDL calls.
  static constexpr int kEgressReadbackAuto = 0;
  static constexpr int kEgressReadbackSync = 1;

  static int egressReadbackMode() {
    static const int mode = [] {
      const char* env = std::getenv("DECKBOY_EGRESS_READBACK");
      if (!env || !*env) return kEgressReadbackAuto;
      return deckboy::core::utils::toLower(env) == "sync" ? kEgressReadbackSync
                                                          : kEgressReadbackAuto;
    }();
    return mode;
  }

  // The renderer an OUTPUT window gets. This is deliberately not the default on
  // every platform: recording reads each frame back off the GPU, and only two
  // backends can do that without stalling the render thread -- D3D11, through
  // its staging ring, and SDL_GPU, through SDL_DownloadFromGPUTexture. Anything
  // else falls back to a synchronous read that costs 16.8-18.8ms at 4K, which
  // 60fps (16.7ms a frame in total) simply cannot afford.
  //
  // So Windows keeps its default D3D11 renderer, and macOS and Linux ask for
  // "gpu" -- Metal and Vulkan underneath -- falling back to the default if it
  // will not create. DECKBOY_OUTPUT_RENDERER overrides the choice by driver
  // name, both to force "gpu" on a Windows desk (which is how this path gets
  // tested at all) and to get an operator back to the old behaviour in a hurry
  // if a driver misbehaves in the field.
  // STREAM-ONLY OUTPUTS ON SDL'S GPU RENDERER RENDER OFFSCREEN. That renderer
  // hands its frame to the GPU only at SDL_RenderPresent, and a stream output
  // never presented its hidden window (that would wait on a swapchain the
  // compositor throttles). So nothing it drew ever reached the GPU: the
  // recording read back one stale picture, or after a second of misses fell
  // back to the slow synchronous read. An offscreen renderer (no window) is
  // presented every frame, which only submits -- no swapchain, no vsync.
  // Direct3D 11 runs every draw at once and needs none of this.
  SDL_Renderer* createOffscreenGpuRenderer(bool hdr) {
#if SDL_VERSION_ATLEAST(3, 4, 0)
    if (hdr) {
      return nullptr;   // offscreen HDR is not offered; the window renderer is used
    }
    const char* forced = std::getenv("DECKBOY_OUTPUT_RENDERER");
#if defined(_WIN32)
    const bool wantsGpu = forced && std::string(forced) == "gpu";
#else
    const bool wantsGpu = !forced || !*forced || std::string(forced) == "gpu";
#endif
    if (!wantsGpu) {
      return nullptr;
    }
    return SDL_CreateGPURenderer(nullptr, nullptr);
#else
    (void) hdr;
    return nullptr;
#endif
  }

  SDL_Renderer* createOutputRenderer(SDL_Window* window, bool hdr = false) {
    // HDR: the renderer outputs scRGB (linear BT.709 primaries, 1.0 = 80 nits,
    // values above it reach the display's HDR range). Direct3D 11 on Windows,
    // SDL's GPU renderer (Metal/Vulkan) elsewhere. Asked first; the caller
    // checks the colourspace it actually got.
    if (hdr) {
      const SDL_PropertiesID props = SDL_CreateProperties();
      SDL_SetPointerProperty(props, SDL_PROP_RENDERER_CREATE_WINDOW_POINTER, window);
      SDL_SetNumberProperty(props, SDL_PROP_RENDERER_CREATE_OUTPUT_COLORSPACE_NUMBER, SDL_COLORSPACE_SRGB_LINEAR);
#ifdef _WIN32
      SDL_SetStringProperty(props, SDL_PROP_RENDERER_CREATE_NAME_STRING, "direct3d11");
#else
      SDL_SetStringProperty(props, SDL_PROP_RENDERER_CREATE_NAME_STRING, "gpu");
#endif
      SDL_Renderer* r = SDL_CreateRendererWithProperties(props);
      SDL_DestroyProperties(props);
      if (r) return r;
      std::cerr << "output-renderer: an HDR (scRGB) renderer could not be created: " << SDL_GetError()
                << " -- this output stays SDR" << std::endl;
    }
    if (const char* forced = std::getenv("DECKBOY_OUTPUT_RENDERER")) {
      if (*forced) {
        if (SDL_Renderer* r = SDL_CreateRenderer(window, forced)) {
          return r;
        }
        std::cerr << "output-renderer: DECKBOY_OUTPUT_RENDERER=" << forced
                  << " could not be created, falling back" << std::endl;
      }
    }
#if !defined(_WIN32)
    if (SDL_Renderer* r = SDL_CreateRenderer(window, "gpu")) {
      return r;
    }
#endif
    // NAMED ORDER, not SDL's default. Passing null lets SDL walk its own list,
    // and when D3D11 creation fails -- which it does under GPU resource
    // pressure, several app instances holding devices at once -- it falls
    // through to the DIRECT3D 9 renderer, which crashes inside the NVIDIA
    // driver: 0xC0000005 in nvd3dumx.dll under D3D_CreateRenderer. Caught by a
    // test harness whose recordings died at random, which looked for a while
    // like a bug in the effects it happened to be exercising.
    //
    // So the fallbacks are spelled out and D3D9 is not among them. Every one of
    // these is a renderer this app is actually tested on.
    return deckboyCreateRenderer(window);
  }

  // Whether an output's HDR leaves as HLG rather than PQ (Project::hdrHlgOutputs).
  bool hdrSignalHlg(int outputIndex) const {
    return outputIndex >= 0 && outputIndex < 32 && ((project_.hdrHlgOutputs >> outputIndex) & 1u) != 0;
  }

  // The HDR recording's frame: the whole float compositor read back and
  // encoded as 16-bit BT.2020, PQ or HLG as the HDR output it comes FROM asks
  // (core/hdr_to_sdr.hpp HdrEncoder) -- the signal is how that output's
  // picture leaves, whichever recording mirrors it -- stamped with the same
  // capture time as the BGRA frame so the pacer treats them as one.
  void captureHdrRecordFrame(OutputRuntime& runtime, OutputRuntime& into, Uint64 capturedAtMs) {
    const bool hlg = hdrSignalHlg(static_cast<int>(&runtime - outputRuntimes_.data()));
    std::vector<OutputRuntime::CapturedFrame> earlier;
    if (!readHdrCompositorSignal(runtime, into.hdrRecordFrame, hlg, &earlier)) return;
    into.hdrRecordFrame.capturedAtMs = capturedAtMs;
    const int index = static_cast<int>(&into - outputRuntimes_.data());
    for (auto& frame : earlier) keepForRecording(index, into, frame, capturedAtMs);
    keepForRecording(index, into, into.hdrRecordFrame, capturedAtMs);
  }

  // Into a file recording's queue, in the order they were drawn. Only frames
  // whose bytes are `shared`: a copy of a 4K one is a good part of a frame. An
  // output with a delay records what the delay lets out instead
  // (queueNewRecordingFrames).
  void keepForRecording(int outputIndex, OutputRuntime& runtime, const OutputRuntime::CapturedFrame& frame,
                        Uint64 capturedAtMs) {
    if (!frame.shared || !recordsToFile(outputIndex) ||
        std::clamp(project_.outputs[static_cast<std::size_t>(outputIndex)].outputDelayMs, 0, 5000) > 0) {
      return;
    }
    OutputRuntime::CapturedFrame kept;
    kept.width = frame.width;
    kept.height = frame.height;
    kept.capturedAtMs = capturedAtMs;
    kept.hdrEncoder = frame.hdrEncoder;
    kept.shared = frame.shared;
    runtime.recordSteady.arrived(capturedAtMs, recordingFps(runtime.egressFpsHint));
    runtime.recordFrames.push(std::move(kept));
    runtime.recordQueuedAtMs = capturedAtMs;
  }

  bool recordsToFile(int outputIndex) const {
    return outputIndex >= 0 && outputIndex < static_cast<int>(project_.outputs.size()) &&
           outputStreamProtocolIsFile(
             normalizeOutputStreamProtocol(project_.outputs[static_cast<std::size_t>(outputIndex)].streamProtocol));
  }

  // What the capture did not hand over itself: a synchronous read (into
  // `pixels`, which the next capture writes over) and a delayed output's
  // frames as their time comes, each one once.
  void queueNewRecordingFrames(int outputIndex, OutputRuntime& runtime, const OutputRuntime::CapturedFrame& current) {
    auto keep = [&](const OutputRuntime::CapturedFrame& frame) {
      if (frame.empty() || frame.capturedAtMs <= runtime.recordQueuedAtMs) return;
      OutputRuntime::CapturedFrame kept;
      kept.width = frame.width;
      kept.height = frame.height;
      kept.capturedAtMs = frame.capturedAtMs;
      kept.hdrEncoder = frame.hdrEncoder;
      kept.shared = frame.shared ? frame.shared : std::make_shared<const std::vector<std::uint8_t>>(frame.pixels);
      runtime.recordQueuedAtMs = frame.capturedAtMs;
      runtime.recordSteady.arrived(frame.capturedAtMs, recordingFps(runtime.egressFpsHint));
      runtime.recordFrames.push(std::move(kept));
    };
    const int delayMs =
      std::clamp(project_.outputs[static_cast<std::size_t>(outputIndex)].outputDelayMs, 0, 5000);
    if (delayMs > 0 && !runtime.streamHdr) {
      const Uint64 nowMs = SDL_GetTicks();
      for (const auto& frame : runtime.delayFrames) {
        if (nowMs >= frame.capturedAtMs + static_cast<Uint64>(delayMs)) keep(frame);
      }
      return;
    }
    keep(current);
  }

  // Can this picture go into the take that is open? Its size, and its kind:
  // BGRA for an SDR one, P010 or half floats for an HDR one.
  static bool fitsRecording(const OutputRuntime& runtime, const OutputRuntime::CapturedFrame& frame) {
    const std::size_t area = static_cast<std::size_t>(std::max(0, frame.width)) *
                             static_cast<std::size_t>(std::max(0, frame.height));
    if (area == 0) return false;
    if (runtime.streamHdr) {
      return frame.width == runtime.streamHdrWidth && frame.height == runtime.streamHdrHeight &&
             (frame.hdrEncoder || frame.bytes() == area * 3u);
    }
    return !frame.hdrEncoder && frame.bytes() == area * 4u &&
           (runtime.streamFrameWidth <= 0 ||
            (frame.width == runtime.streamFrameWidth && frame.height == runtime.streamFrameHeight));
  }

  // The float compositor of an HDR output, read back whole and encoded as
  // 16-bit BT.2020 R'G'B' (6 bytes a pixel), PQ or HLG. False when there is none.
  // `earlier`: the pictures the card was late with, oldest first, when more
  // than one has come at once. `frame` is always the newest.
  bool readHdrCompositorSignal(OutputRuntime& runtime, OutputRuntime::CapturedFrame& frame, bool hlg,
                               std::vector<OutputRuntime::CapturedFrame>* earlier = nullptr) {
    std::shared_ptr<const deckboy::core::hdr::HdrEncoder>& encoder = hdrRecordEncoders_[hlg ? 1 : 0];
    int& white = hdrRecordEncoderWhite_[hlg ? 1 : 0];
    if (!encoder || white != project_.hdrSdrWhiteNits) {
      encoder = std::make_shared<const deckboy::core::hdr::HdrEncoder>(
        project_.hdrSdrWhiteNits, hlg ? deckboy::core::hdr::Transfer::Hlg : deckboy::core::hdr::Transfer::Pq);
      white = project_.hdrSdrWhiteNits;
    }
    // A buffer nobody else holds any more (core/frame_buffers.hpp). Null while
    // they are being made, and when the writer is as far behind as it may be:
    // this frame is then not taken, and the one before it stands, as it does
    // while the card is still busy.
    auto pooledBuffer = [this](std::size_t bytes) {
      // What a recording can have out at once: five waiting in its queue, one
      // held, and the writer's. Half floats are three times the size.
      const std::size_t keep = bytes <= (std::size_t {32} << 20) ? 16 : 12;
      return hdrFrameBuffers_.get(bytes, keep, std::max(keep, egressWaitingBudget() / std::max<std::size_t>(1, bytes) + 8));
    };
    // GPU P010 FIRST (Direct3D 11): the shader does what the writer's CPU
    // conversion would, and the frame goes down the pipe as it comes back.
    if (runtime.hdr && runtime.compositorTexture && !runtime.hdrP010Unavailable) {
      const int w = runtime.compositorWidth, h = runtime.compositorHeight;
      if (runtime.hdrP010Readback && (runtime.hdrReadbackW != w || runtime.hdrReadbackH != h)) {
        deckboy::gpu::destroyHdrP010Readback(runtime.hdrP010Readback);
        runtime.hdrP010Readback = nullptr;
      }
      if (!runtime.hdrP010Readback) {
        runtime.hdrP010Readback = deckboy::gpu::createHdrP010Readback(runtime.outputRenderer, w, h, false, true);
        runtime.hdrReadbackW = w;
        runtime.hdrReadbackH = h;
        runtime.hdrP010Unavailable = runtime.hdrP010Readback == nullptr;
      }
      if (runtime.hdrP010Readback) {
        const std::size_t bytes = static_cast<std::size_t>(w) * h * 3;
        std::shared_ptr<std::vector<std::uint8_t>> buffer = pooledBuffer(bytes);
        // No buffer free: the picture is still asked for, and waits in the ring.
        const bool got = deckboy::gpu::hdrP010ReadbackFrame(
          runtime.hdrP010Readback, runtime.compositorTexture, static_cast<float>(project_.hdrSdrWhiteNits), hlg,
          buffer ? buffer->data() : nullptr, buffer ? bytes : 0);
        if (!buffer) return false;
        if (got) {
          frame.width = w;
          frame.height = h;
          frame.pixels.clear();
          frame.shared = buffer;
          frame.hdrEncoder = nullptr;   // P010 already: the writer sends it as it is
          for (;;) {
            std::shared_ptr<std::vector<std::uint8_t>> next = pooledBuffer(bytes);
            if (!next || !deckboy::gpu::hdrP010ReadbackAgain(runtime.hdrP010Readback, next->data(), bytes)) break;
            if (earlier) earlier->push_back(frame);
            frame.shared = next;
          }
          runtime.hdrP010Misses = 0;
          return true;
        }
        if (++runtime.hdrP010Misses >= 30) {
          std::cerr << "hdr-capture: GPU P010 produced nothing for " << runtime.hdrP010Misses
                    << " frames; converting on the CPU" << std::endl;
          deckboy::gpu::destroyHdrP010Readback(runtime.hdrP010Readback);
          runtime.hdrP010Readback = nullptr;
          runtime.hdrP010Unavailable = true;
        }
        return false;
      }
    }
    // ASYNCHRONOUS: the ring hands back a frame the GPU finished a few frames
    // ago and never waits. False is "nothing new yet": the previous frame
    // stands, as on the SDR path.
    if (runtime.hdr && runtime.compositorTexture && !runtime.hdrReadbackUnavailable) {
      const int w = runtime.compositorWidth, h = runtime.compositorHeight;
      if (runtime.hdrReadback && (runtime.hdrReadbackW != w || runtime.hdrReadbackH != h)) {
        deckboy::gpu::destroyStagingReadback(runtime.hdrReadback);
        runtime.hdrReadback = nullptr;
      }
      if (!runtime.hdrReadback) {
        runtime.hdrReadback = deckboy::gpu::createStagingReadback(runtime.outputRenderer, w, h, true, true);
        runtime.hdrReadbackW = w;
        runtime.hdrReadbackH = h;
        runtime.hdrReadbackUnavailable = runtime.hdrReadback == nullptr;
      }
      if (runtime.hdrReadback) {
        const std::size_t bytes = static_cast<std::size_t>(w) * h * 8;
        std::shared_ptr<std::vector<std::uint8_t>> buffer = pooledBuffer(bytes);
        const bool got = deckboy::gpu::stagingReadbackFrame(runtime.hdrReadback, runtime.compositorTexture,
                                                            buffer ? buffer->data() : nullptr, buffer ? bytes : 0, w, h);
        if (!buffer) return false;
        if (got) {
          frame.width = w;
          frame.height = h;
          frame.pixels.clear();
          frame.shared = buffer;
          frame.hdrEncoder = encoder;
          for (;;) {
            std::shared_ptr<std::vector<std::uint8_t>> next = pooledBuffer(bytes);
            if (!next || !deckboy::gpu::stagingReadbackAgain(runtime.hdrReadback, next->data(), bytes)) break;
            if (earlier) earlier->push_back(frame);
            frame.shared = next;
          }
          runtime.hdrReadbackMisses = 0;
          return true;
        }
        // A second of nothing is not a slow GPU, it is a path that does not
        // work here: retire it and read synchronously from now on.
        if (++runtime.hdrReadbackMisses >= 30) {
          std::cerr << "hdr-capture: asynchronous readback produced nothing for "
                    << runtime.hdrReadbackMisses << " frames; reading synchronously" << std::endl;
          deckboy::gpu::destroyStagingReadback(runtime.hdrReadback);
          runtime.hdrReadback = nullptr;
          runtime.hdrReadbackUnavailable = true;
        }
        return false;
      }
    }
    SDL_Surface* got = readHdrCompositorRaw(runtime);
    if (!got) return false;
    frame.shared = nullptr;   // the synchronous read fills `pixels`
    // Half floats are what the writer encodes, whatever the renderer read
    // back as -- one conversion for every HDR frame, so the writer only ever
    // has the one kind to turn into P010.
    if (got->format != SDL_PIXELFORMAT_RGBA64_FLOAT) {
      SDL_Surface* asHalf = SDL_ConvertSurfaceAndColorspace(got, SDL_PIXELFORMAT_RGBA64_FLOAT, nullptr,
                                                            SDL_COLORSPACE_SRGB_LINEAR, 0);
      SDL_DestroySurface(got);
      got = asHalf;
      if (!got) return false;
    }
    // The compositor's own half floats are handed over AS THEY ARE, with the
    // encoder; the writer thread encodes them (OutputStreamPacket::hdrEncoder).
    if (got->format == SDL_PIXELFORMAT_RGBA64_FLOAT) {
      const std::size_t row = static_cast<std::size_t>(got->w) * 8;
      frame.width = got->w;
      frame.height = got->h;
      frame.pixels.resize(row * static_cast<std::size_t>(got->h));
      for (int y = 0; y < got->h; ++y) {
        std::memcpy(frame.pixels.data() + row * static_cast<std::size_t>(y),
                    static_cast<const std::uint8_t*>(got->pixels) + static_cast<std::size_t>(got->pitch) * y, row);
      }
      frame.hdrEncoder = encoder;
      SDL_DestroySurface(got);
      return true;
    }
    frame.hdrEncoder = nullptr;
    return encodeHdrSurface(got, *encoder, frame);
  }

  // The readback alone (render thread): the compositor as the GPU holds it.
  SDL_Surface* readHdrCompositorRaw(const OutputRuntime& runtime) {
    if (!runtime.hdr || !runtime.compositorTexture || !runtime.outputRenderer) return nullptr;
    SDL_Texture* previous = SDL_GetRenderTarget(runtime.outputRenderer);
    SDL_SetRenderTarget(runtime.outputRenderer, runtime.compositorTexture);
    // The whole compositor, said explicitly: a null rect reads the current
    // VIEWPORT, which was 16 rows short of the raster, and frames shorter than
    // the encoder was told wrapped the recorded picture down the screen.
    const SDL_Rect whole {0, 0, runtime.compositorWidth, runtime.compositorHeight};
    SDL_Surface* got = SDL_RenderReadPixels(runtime.outputRenderer, &whole);
    SDL_SetRenderTarget(runtime.outputRenderer, previous);
    return got;
  }

  // Any thread: a read-back surface to 16-bit BT.2020 in the encoder's
  // transfer, and the surface freed. The scopes run this on their worker, off
  // the render thread.
  static bool encodeHdrSurface(SDL_Surface* got, const deckboy::core::hdr::HdrEncoder& encoder,
                                 OutputRuntime::CapturedFrame& frame) {
    if (!got) return false;
    // The compositor's own half floats, encoded directly (see convertHalf).
    if (got->format == SDL_PIXELFORMAT_RGBA64_FLOAT) {
      frame.width = got->w;
      frame.height = got->h;
      frame.pixels.resize(static_cast<std::size_t>(got->w) * got->h * 6);
      encoder.convertHalf(static_cast<const std::uint16_t*>(got->pixels), got->w, got->h, got->pitch / 2,
                          reinterpret_cast<std::uint16_t*>(frame.pixels.data()));
      SDL_DestroySurface(got);
      return true;
    }
    // Any other format: half floats to float, same linear colourspace both
    // sides, through SDL.
    SDL_Surface* f = SDL_ConvertSurfaceAndColorspace(got, SDL_PIXELFORMAT_RGBA128_FLOAT, nullptr,
                                                     SDL_COLORSPACE_SRGB_LINEAR, 0);
    SDL_DestroySurface(got);
    if (!f) return false;
    frame.width = f->w;
    frame.height = f->h;
    frame.pixels.resize(static_cast<std::size_t>(f->w) * f->h * 6);
    encoder.convert(static_cast<const float*>(f->pixels), f->w, f->h, f->pitch / 4,
                    reinterpret_cast<std::uint16_t*>(frame.pixels.data()));
    SDL_DestroySurface(f);
    return true;
  }
  std::array<std::shared_ptr<const deckboy::core::hdr::HdrEncoder>, 2> hdrRecordEncoders_;   // PQ, HLG
  deckboy::core::FrameBuffers hdrFrameBuffers_;   // readHdrCompositorSignal
  // How much memory the pictures waiting for a recording's encoder may take.
  static std::size_t egressWaitingBudget() {
    static const std::size_t bytes = deckboy::core::record_room::budget(SDL_GetSystemRAM());
    return bytes;
  }
  std::array<int, 2> hdrRecordEncoderWhite_ {};

  // ---- A recording that reads the programme instead of drawing it ---------
  //
  // A recording is a stream output with its own renderer, and every output
  // but the main one is on a graphics device of its own. So it drew the whole
  // show a second time, and a decoded 4K frame -- zero-copy on the programme
  // output's device -- was downloaded and uploaded again for it: ~21 ms a
  // frame at 4K, 31% of the programme's frames late (check_hotspots.py,
  // 2026-11-12). When it mirrors an output that already draws exactly that
  // picture, it now reads that output's composite instead.
  //
  // EXACTLY the same picture, or not at all. A recording's composite carries
  // its OWN per-output extras, not its source's (time overlay, opacity, matte,
  // overlay, live captions, the lesson caption, key+fill), so the source and
  // the recording must both have none; anything else on the recording (NDI,
  // DeckLink, Spout, ST 2110, a delay, a rotation, the web monitor, scopes,
  // the control monitor's tap) keeps the old path. The source by number, or
  // -1 for "draw your own".
  bool outputAddsItsOwnPicture(int outputIndex) const {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) return true;
    const OutputTarget& o = project_.outputs[static_cast<std::size_t>(outputIndex)];
    const bool matte = o.matteAspect != "off" && !o.matteAspect.empty() && o.matteOpacity > 0.001;
    const bool overlay = o.overlayEnabled && !o.overlayImagePath.empty() && o.overlayOpacity > 0.001;
    return o.outputTimeOverlayEnabled || o.outputAlpha < 0.999f || matte || overlay ||
           o.deckLinkKeyFill || liveCaptionsShownOn(outputIndex) ||
           (tutorial_.active && tutorial_.deskEatenOutput == outputIndex);
  }

  int egressProgrammeSource(int outputIndex) {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size()) ||
        outputIndex >= static_cast<int>(outputRuntimes_.size())) {
      return -1;
    }
    if (const char* off = std::getenv("DECKBOY_RECORD_OWN_COMPOSITE"); off && *off && *off != '0') return -1;
    const OutputTarget& o = project_.outputs[static_cast<std::size_t>(outputIndex)];
    const OutputRuntime& rt = outputRuntimes_[static_cast<std::size_t>(outputIndex)];
    if (!o.enabled || !o.streamEnabled || normalizeOutputType(o.outputType) != "stream" || rt.streamHdr ||
        outputStreamProtocolIsWeb(normalizeOutputStreamProtocol(o.streamProtocol))) {
      return -1;
    }
    if (o.ndiEnabled || o.ndiKeyEnabled || o.deckLinkEnabled || o.spoutEnabled || o.st2110Enabled ||
        std::clamp(o.outputDelayMs, 0, 5000) > 0 ||
        normalizeOutputOrientationDegrees(o.outputOrientationDegrees) != 0 ||
        webMonitorWatching(outputIndex) || scopesWatching(outputIndex) || outputAddsItsOwnPicture(outputIndex)) {
      return -1;
    }
    if (std::optional<int> tap = previewTapOutputIndex(); tap && *tap == outputIndex) return -1;
    const int source = o.mirrorSourceOutputIndex;
    if (source < 0 || source == outputIndex || source >= static_cast<int>(project_.outputs.size()) ||
        source >= static_cast<int>(outputRuntimes_.size()) || project_.outputCanvasEnabled) {
      return -1;
    }
    const OutputTarget& src = project_.outputs[static_cast<std::size_t>(source)];
    const OutputRuntime& srt = outputRuntimes_[static_cast<std::size_t>(source)];
    if (!src.enabled || normalizeOutputType(src.outputType) == "stream" || !srt.outputRenderer ||
        !srt.compositorTexture || srt.hdr || src.outputTestCardEnabled || src.deckLinkKeyFill ||
        outputAddsItsOwnPicture(source)) {
      return -1;
    }
    // The source must draw the picture at the SHAPE this recording would
    // composite at. Its size may differ -- a show fixed at 1920x1080 on a
    // fullscreen 4K window composites at 4K, the same picture, sharper -- and
    // the capture scales it to the recording's own raster
    // (egressProgrammeRaster), so the file is the size it always was.
    const auto [rasterW, rasterH] = outputRenderSizeForOutput(source);
    const long long across = static_cast<long long>(srt.compositorWidth) * rasterH;
    const long long down = static_cast<long long>(srt.compositorHeight) * rasterW;
    if (rasterW <= 0 || rasterH <= 0 || std::llabs(across - down) * 200 > down) return -1;   // > 0.5% apart
    return source;
  }

  // An output's recording objects made on `renderer` (its own or another's),
  // released before that renderer goes: SDL frees a renderer's textures with
  // it, and the pointers here would dangle.
  void releaseEgressGpu(OutputRuntime& runtime) {
    if (runtime.egressScaleTexture) {
      SDL_DestroyTexture(runtime.egressScaleTexture);
      runtime.egressScaleTexture = nullptr;
    }
    runtime.egressScaleW = 0;
    runtime.egressScaleH = 0;
    if (runtime.egressReadback) {
      deckboy::gpu::destroyStagingReadback(runtime.egressReadback);
      runtime.egressReadback = nullptr;
    }
    runtime.egressReadbackW = 0;
    runtime.egressReadbackH = 0;
    runtime.egressReadbackUnavailable = false;
    runtime.egressReadbackMisses = 0;
    runtime.egressGpuRenderer = nullptr;
  }
  void releaseEgressGpuOn(SDL_Renderer* renderer) {
    if (!renderer) return;
    for (OutputRuntime& other : outputRuntimes_) {
      if (other.egressGpuRenderer == renderer) releaseEgressGpu(other);
    }
  }

  // hdrOnly: the HDR stream or recording is this output's ONLY consumer, so
  // its own SDR picture would be read back and thrown away. MEASURED: that
  // was 8-12 ms of a 1080p frame's render thread, and what held a 60 Hz HDR
  // output to 25 once the stream captured every frame.
  // clipPicture, clipFps: the clip on top, and which of its pictures this is.
  bool captureOutputFrameForEgress(int outputIndex,
                                   OutputRuntime& runtime,
                                   const SDL_Rect& requestedRect,
                                   double fpsHint,
                                   bool hdrOnly = false,
                                   OutputRuntime* gpuFrom = nullptr,
                                   std::uint64_t clipPicture = 0,
                                   double clipFps = 0.0) {
    // `g` holds the picture: this output, or the output whose composite a
    // recording reads (egressProgrammeSource). Everything else -- the frame,
    // the pacer, the misses -- is this output's own.
    OutputRuntime& g = gpuFrom ? *gpuFrom : runtime;
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size()) || !g.outputRenderer) {
      return false;
    }
    if (runtime.egressGpuRenderer != g.outputRenderer) {
      // Made on the other renderer: remade on this one, and the held frame
      // (from the old one) is kept until a new frame replaces it.
      releaseEgressGpu(runtime);
      runtime.egressGpuRenderer = g.outputRenderer;
    }
    Uint64 nowMs = SDL_GetTicks();
    // A recording captures at ITS OWN rate. This used the stream rate, which
    // follows the display refresh or a 30fps default -- so asking for a 50 or
    // 59.94 recording still only ever captured ~30 frames a second and the file
    // came out short no matter how fast the readback and the encoder were.
    double captureFps =
      (outputIndex >= 0 && outputIndex < static_cast<int>(project_.outputs.size()) &&
       outputStreamProtocolIsFile(
         normalizeOutputStreamProtocol(project_.outputs[outputIndex].streamProtocol)))
        ? recordingFps(fpsHint)
        : outputStreamFps(fpsHint);
    // Which of the output's pictures it takes: EgressCadence says how, and why.
    const bool recording = recordsToFile(outputIndex);
    if (recording) runtime.recordFrames.setRate(captureFps);
    runtime.egressFpsHint = fpsHint;
    const OutputRuntime::CapturedFrame& held = hdrOnly ? runtime.hdrRecordFrame : runtime.latestCapturedFrame;
    const bool haveOne = held.width > 0 && held.height > 0 && !held.empty();
    if (!runtime.egressCadence.take(static_cast<double>(SDL_GetTicksNS()) / 1e6, 1000.0 / std::max(1.0, captureFps),
                                    haveOne, recording,
                                    std::abs(clipFps - captureFps) < captureFps * 0.02 ? clipPicture : 0)) {
      return true;
    }
    if (hdrOnly) {
      const int source = hdrRecordingSource(outputIndex);
      // A source showing the test card has already handed over its programme
      // (renderOutputCompositor); reading it now would record the card.
      if (source >= 0 && !project_.outputs[static_cast<std::size_t>(source)].outputTestCardEnabled) {
        captureHdrRecordFrame(outputRuntimes_[static_cast<std::size_t>(source)], runtime, nowMs);
      }
      runtime.lastEgressCaptureAtMs = nowMs;
      return true;
    }
    SDL_Rect captureRect = requestedRect;
    captureRect.w = std::max(1, captureRect.w);
    captureRect.h = std::max(1, captureRect.h);
    captureRect.x = std::max(0, captureRect.x);
    captureRect.y = std::max(0, captureRect.y);
    if (g.compositorTexture) {
      int texW = std::max(1, g.compositorWidth);
      int texH = std::max(1, g.compositorHeight);
      if (captureRect.x >= texW || captureRect.y >= texH) {
        return false;
      }
      captureRect.w = std::min(captureRect.w, texW - captureRect.x);
      captureRect.h = std::min(captureRect.h, texH - captureRect.y);
    } else {
      captureRect.x = 0;
      captureRect.y = 0;
    }

    int captureW = std::max(1, captureRect.w);
    int captureH = std::max(1, captureRect.h);

    // ── Scale to the RECORDING raster on the GPU, before readback ───────────
    // Reading the full programme raster back and letting something downstream
    // resize it is what made a broadcast rate unreachable: at 4K the readback
    // alone costs 21-24ms per frame (MEASURED), i.e. a ~45fps ceiling before
    // the encoder is handed anything, on the render thread. Blitting the
    // composite into a target already at the delivery raster is a GPU
    // operation, and the readback then moves (recW*recH)/(progW*progH) of the
    // bytes -- a quarter, for 1080 off a 4K programme.
    //
    // Only the file-recording output takes this path. NDI, DeckLink and Spout
    // read the same captured frame and must keep the programme raster.
    SDL_Texture* readbackTarget = g.compositorTexture;
    SDL_Rect readbackRect = captureRect;
    // EVERY file recording takes this path, including the default one that
    // follows the input raster. It was gated on an explicit recording size,
    // which meant the DEFAULT configuration -- the one most shows will use --
    // fell through to the synchronous readback and its 21ms-per-frame stall at
    // 4K. MEASURED: 320 frames where 360 were owed, purely from that.
    //
    // The blit is 1:1 when no resize is asked for, and nearly free; its real
    // job is putting the frame into a BGRA target we own, which is what the
    // asynchronous staging readback needs.
    // The captured frame is SHARED. NDI, DeckLink, Spout, ST 2110 and the output
    // delay buffer all read `latestCapturedFrame`, and they must have the
    // PROGRAMME raster. Scaling it to the recording's raster silently dropped
    // every one of them to the recording size -- a 4K NDI send became 1080
    // because someone armed a 1080 recording on the same output. The comment
    // above claimed this could not happen; the guard did not enforce it, and
    // these are independent per-output flags that can all be on at once.
    //
    // So the fast path is taken only when the recording is the frame's ONLY
    // consumer, which is the ordinary case. Where it is not, the capture keeps
    // the programme raster and the recording is scaled by the encoder instead
    // (see recordingScaleFilterArgs) -- slower, and correct.
    const OutputTarget& egressOutput = project_.outputs[outputIndex];
    const bool sharedWithOtherEgress =
      egressOutput.ndiEnabled || egressOutput.ndiKeyEnabled ||
      egressOutput.deckLinkEnabled || egressOutput.spoutEnabled ||
      egressOutput.st2110Enabled ||
      (runtime.hdr && scopesWatching(outputIndex) && !scopesReadsHdr(outputIndex, runtime)) ||
      std::clamp(egressOutput.outputDelayMs, 0, 5000) > 0;
    const bool webEgress = outputStreamProtocolIsWeb(
      normalizeOutputStreamProtocol(egressOutput.streamProtocol));
    const bool scaledEgress =
      (outputStreamProtocolIsFile(
        normalizeOutputStreamProtocol(egressOutput.streamProtocol)) || webEgress) &&
      !sharedWithOtherEgress &&
      g.compositorTexture;
    const int readbackMode = egressReadbackMode();
    if (scaledEgress) {
      // 0 means "follow the input", which is the default and the sane one: a
      // recording should look like what went in unless someone says otherwise.
      const int webHeight = std::min(captureH, webEncodeHeight());
      // A take already writing keeps the size it opened at, whatever the
      // programme does meanwhile (see sendOutputStreamFrame): the picture is
      // fitted into it, letterboxed if its shape changed.
      const bool takeRunning = !webEgress && runtime.streamToFile && !runtime.streamSpec.empty() &&
                               runtime.streamFrameWidth > 0 && runtime.streamFrameHeight > 0;
      // Read from another output's composite (egressProgrammeSource): the
      // recording's own raster, which is what it would have composited at,
      // not the size the source happens to draw.
      int ownW = captureW, ownH = captureH;
      if (gpuFrom) {
        const auto [rasterW, rasterH] = outputRenderSizeForOutput(
          project_.outputs[static_cast<std::size_t>(outputIndex)].mirrorSourceOutputIndex);
        if (rasterW > 0 && rasterH > 0) {
          ownW = rasterW;
          ownH = rasterH;
        }
      }
      const int targetW = webEgress
        ? std::max(2, static_cast<int>(std::lround(static_cast<double>(captureW) * webHeight / captureH / 2.0)) * 2)
        : takeRunning ? runtime.streamFrameWidth
        : project_.recordingWidth > 0 ? project_.recordingWidth : ownW;
      const int targetH = webEgress ? std::max(2, webHeight / 2 * 2)
        : takeRunning ? runtime.streamFrameHeight
        : project_.recordingHeight > 0 ? project_.recordingHeight : ownH;
      if (runtime.egressScaleTexture &&
          (runtime.egressScaleW != targetW || runtime.egressScaleH != targetH)) {
        SDL_DestroyTexture(runtime.egressScaleTexture);
        runtime.egressScaleTexture = nullptr;
      }
      if (!runtime.egressScaleTexture) {
        // The held frame is now the WRONG SIZE. The async path serves the
        // previous picture whenever the staging ring has nothing ready, so
        // without dropping it here the first frames of a take after a raster
        // change are the old raster -- and the encoder is started from the
        // first frame it sees, so it locks to the old size for the whole take.
        // MEASURED: a recording asked for 1280x720 came back 1920x1080.
        runtime.latestCapturedFrame = {};
        // BGRA32 so the staging readback lands in exactly the byte order the
        // encoder is fed (-pix_fmt bgra) and no conversion pass is needed.
        runtime.egressScaleTexture = deckboyCreateTexture(
          g.outputRenderer, SDL_PIXELFORMAT_BGRA32,
          SDL_TEXTUREACCESS_TARGET, targetW, targetH);
        runtime.egressScaleW = targetW;
        runtime.egressScaleH = targetH;
      }
      if (runtime.egressScaleTexture) {
        SDL_Texture* savedTarget = SDL_GetRenderTarget(g.outputRenderer);
        SDL_SetRenderTarget(g.outputRenderer, runtime.egressScaleTexture);
        SDL_SetRenderDrawColor(g.outputRenderer, 0, 0, 0, 255);
        SDL_RenderClear(g.outputRenderer);
        const SDL_FRect src {static_cast<float>(captureRect.x),
                             static_cast<float>(captureRect.y),
                             static_cast<float>(captureW),
                             static_cast<float>(captureH)};
        // Fitted, not stretched: the same shape fills the target exactly, and
        // a picture whose shape changed mid-take is letterboxed in black.
        const double fit = std::min(static_cast<double>(targetW) / captureW,
                                    static_cast<double>(targetH) / captureH);
        const float fitW = static_cast<float>(captureW * fit);
        const float fitH = static_cast<float>(captureH * fit);
        const SDL_FRect dst {(static_cast<float>(targetW) - fitW) * 0.5f,
                             (static_cast<float>(targetH) - fitH) * 0.5f, fitW, fitH};
        const bool sameShape = static_cast<long long>(targetW) * captureH == static_cast<long long>(targetH) * captureW;
        SDL_RenderTexture(g.outputRenderer, g.compositorTexture, &src, sameShape ? nullptr : &dst);
        SDL_SetRenderTarget(g.outputRenderer, savedTarget);
        readbackTarget = runtime.egressScaleTexture;
        readbackRect = SDL_Rect {0, 0, targetW, targetH};
        captureW = targetW;
        captureH = targetH;
      }
    }

    // Say which path this recording is taking, once, whenever it changes. The
    // difference between them is the difference between keeping up at 4K and
    // delivering a third of the frames, and until now the only way to know
    // which one an operator was on was to infer it from the damage.
    if (outputStreamProtocolIsFile(
          normalizeOutputStreamProtocol(egressOutput.streamProtocol))) {
      const int path = !scaledEgress ? 0 : (readbackMode != kEgressReadbackAuto ? 1 : 2);
      if (runtime.egressPathLogged != path) {
        runtime.egressPathLogged = path;
        const char* how =
          path == 0 ? "programme-raster SYNCHRONOUS readback (the frame is shared "
                      "with NDI/DeckLink/Spout/ST2110 or an output delay, so it "
                      "cannot be scaled; the encoder resizes instead)"
        : path == 1 ? "scaled, synchronous readback (forced by "
                      "DECKBOY_EGRESS_READBACK)"
                    : "scaled, asynchronous readback";
        std::cerr << "recording-capture: output " << outputIndex << " using "
                  << how << " at " << captureW << "x" << captureH << std::endl;
        showLog("RECORD PATH", how);
      }
    }

    size_t stride = static_cast<size_t>(captureW) * 4u;
    size_t frameBytes = stride * static_cast<size_t>(captureH);
    // Sized only where the frame is read into `pixels`: the pooled read below
    // never touches it, and resizing it there would zero 33 MB a frame at 4K.
    auto ensurePixels = [&]() {
      if (runtime.latestCapturedFrame.pixels.size() != frameBytes) {
        runtime.latestCapturedFrame.pixels.resize(frameBytes);
      }
      return !runtime.latestCapturedFrame.pixels.empty();
    };
    const int orientationDegrees =
      normalizeOutputOrientationDegrees(project_.outputs[outputIndex].outputOrientationDegrees);

    // A second at 30fps: long enough that a slow GPU or a filling ring is not
    // mistaken for a stall, short enough that a bad take is not lost.
    constexpr int kEgressAsyncStallFrames = 30;
    bool asyncCaptured = false;
    // ── Asynchronous path ──────────────────────────────────────────────────
    // Only for the scaled recording target, which is a plain RGBA render target
    // we own. Everything else keeps the synchronous readback below.
    // The staging ring does not yet carry the original composition timestamp.
    // Web audio is current, so use the already-scaled synchronous readback
    // for this live sink rather than adding unmeasured picture latency.
    if (scaledEgress && !webEgress && readbackMode == kEgressReadbackAuto &&
        readbackTarget == runtime.egressScaleTexture) {
      if (runtime.egressReadback &&
          (runtime.egressReadbackW != captureW || runtime.egressReadbackH != captureH)) {
        deckboy::gpu::destroyStagingReadback(runtime.egressReadback);
        runtime.egressReadback = nullptr;
      }
      if (!runtime.egressReadback && !runtime.egressReadbackUnavailable) {
        runtime.egressReadback = deckboy::gpu::createStagingReadback(
          g.outputRenderer, captureW, captureH, false, /*everyFrame=*/true);
        runtime.egressReadbackW = captureW;
        runtime.egressReadbackH = captureH;
        // A renderer with no asynchronous path says so once. Without this the
        // creation was attempted EVERY FRAME for the whole session, on the
        // render thread, for a null that was never going to change.
        runtime.egressReadbackUnavailable = runtime.egressReadback == nullptr;
      }
      if (runtime.egressReadback) {
        // Straight into the egress buffer. The earlier version allocated and
        // zero-filled an 8MB temporary EVERY FRAME and then walked it twice
        // more (memcpy, then a format conversion) -- about 24MB of pointless
        // traffic per frame on the render thread.
        //
        // AND INTO A POOLED BUFFER, handed to the writer as it is, as the HDR
        // frames already were. Read into `pixels`, every frame was copied a
        // SECOND time on the render thread when it was published to the
        // writer, into a 33 MB buffer allocated fresh for that frame and freed
        // after it. MEASURED at 4K60 on Direct3D 11: the recording's share of
        // each frame was 18-24 ms median, which does not fit in a 16.7 ms
        // frame, so recording at 4K dropped the programme's frames; pooled, it
        // is 4.5 ms. A rotated output still reads into `pixels`, because the
        // rotation works there.
        //
        // Every picture the card has ready, oldest first: one as a rule, more
        // when it was late. All of them go to the recording, the newest is held.
        bool got = false;
        for (;;) {
          std::shared_ptr<std::vector<std::uint8_t>> buffer = pooledEgressBuffer(runtime, frameBytes);
          if (!(got ? deckboy::gpu::stagingReadbackAgain(runtime.egressReadback, buffer->data(), buffer->size())
                    : deckboy::gpu::stagingReadbackFrame(runtime.egressReadback, runtime.egressScaleTexture,
                                                         buffer->data(), buffer->size(), captureW, captureH))) {
            break;
          }
          auto& latest = runtime.latestCapturedFrame;
          latest.width = captureW;
          latest.height = captureH;
          if (orientationDegrees != 0) {
            auto turned = std::make_shared<std::vector<std::uint8_t>>();
            if (!rotateCapturedFramePixels(*buffer, captureW, captureH, orientationDegrees, *turned, latest.width,
                                           latest.height)) {
              break;
            }
            latest.shared = std::move(turned);
          } else {
            latest.shared = std::move(buffer);
          }
          std::vector<std::uint8_t>().swap(latest.pixels);
          if (!runtime.streamHdr) keepForRecording(outputIndex, runtime, latest, SDL_GetTicks());
          got = true;
        }
        if (got) {
          captureW = runtime.latestCapturedFrame.width;
          captureH = runtime.latestCapturedFrame.height;
        }
        // NOT a return: this used to hand the frame straight back, which
        // skipped the orientation rotation below -- so a rotated output
        // recorded UNROTATED on the asynchronous path and rotated on the
        // synchronous one. Falling through means both paths agree.
        asyncCaptured = got;
        // A HELD FRAME IS ONLY EVER A STOPGAP.
        //
        // Missing a frame is normal: the ring is filling, or the GPU is a frame
        // behind, and repeating the last picture is exactly right. Missing
        // EVERY frame is not -- the recording becomes one still image for its
        // whole length while the capture reports itself healthy, which is what
        // a macOS take did: three recordings of different live content came
        // back byte-identical.
        //
        // So the miss is counted, and after a second of nothing the
        // asynchronous path is retired for the session and the synchronous read
        // takes over. Slower, and it always produces a picture.
        if (got) {
          runtime.egressReadbackMisses = 0;
        } else if (++runtime.egressReadbackMisses >= kEgressAsyncStallFrames) {
          std::cerr << "recording-capture: asynchronous readback produced nothing for "
                    << runtime.egressReadbackMisses
                    << " frames; falling back to the synchronous read"
                    << std::endl;
          showLog("RECORD PATH", "async stalled -- switched to synchronous readback");
          deckboy::gpu::destroyStagingReadback(runtime.egressReadback);
          runtime.egressReadback = nullptr;
          runtime.egressReadbackUnavailable = true;
          runtime.egressReadbackMisses = 0;
          // The synchronous read is not late, so the sound stops waiting for
          // it, all but what the queue holds: a tenth of a second skipped once
          // beats being late for the take.
          runtime.recordAudioDelayChunks = std::min(runtime.recordAudioDelayChunks, runtime.recordFrames.cushion());
          while (runtime.recordAudioDelayLine.size() > runtime.recordAudioDelayChunks) {
            runtime.recordAudioDelayLine.pop_front();
          }
        }
        // Nothing ready: keep the previous picture. The CFR pacer will repeat
        // it, which is exactly the right behaviour -- a held frame, never a
        // gap in the timeline. The held frame was already rotated when it was
        // captured, so this one DOES return early.
        if (!got && runtime.latestCapturedFrame.width > 0) {
          runtime.lastEgressCaptureAtMs = nowMs;
          return true;
        }
      }
    }

    bool ok = asyncCaptured;
    if (!asyncCaptured) {
      // The synchronous read fills `pixels`, so the frame lives there now.
      if (!ensurePixels()) {
        return false;
      }
      runtime.latestCapturedFrame.shared = nullptr;
    }
    SDL_Texture* previousTarget = SDL_GetRenderTarget(g.outputRenderer);
    if (!asyncCaptured && readbackTarget) {
      SDL_SetRenderTarget(g.outputRenderer, readbackTarget);
    }
    // SDL3: read into a temporary surface, then convert into the persistent
    // BGRA egress buffer (SDL2 wrote the requested format directly).
    if (SDL_Surface* captured = asyncCaptured
          ? nullptr
          : SDL_RenderReadPixels(g.outputRenderer, &readbackRect)) {
      if (SDL_ISPIXELFORMAT_FLOAT(captured->format)) {
        // An HDR output's float compositor. Plain SDL_ConvertPixels assumes a
        // default HDR headroom for linear float and tonemaps: measured, SDR
        // white at 203 of 255 and 75% bars at 161 in every snapshot, NDI and
        // SDI frame. Said explicitly: white is 1.0, no headroom, so SDR comes
        // out exact and HDR highlights clip at white.
        const SDL_PropertiesID srcProps = SDL_CreateProperties();
        SDL_SetFloatProperty(srcProps, SDL_PROP_SURFACE_SDR_WHITE_POINT_FLOAT, 1.0f);
        SDL_SetFloatProperty(srcProps, SDL_PROP_SURFACE_HDR_HEADROOM_FLOAT, 1.0f);
        ok = captured->w == captureW && captured->h == captureH &&
             SDL_ConvertPixelsAndColorspace(captured->w, captured->h,
                                            captured->format, SDL_COLORSPACE_SRGB_LINEAR, srcProps,
                                            captured->pixels, captured->pitch,
                                            SDL_PIXELFORMAT_BGRA32, SDL_COLORSPACE_SRGB, 0,
                                            runtime.latestCapturedFrame.pixels.data(),
                                            static_cast<int>(stride));
        SDL_DestroyProperties(srcProps);
      } else {
        ok = captured->w == captureW && captured->h == captureH &&
             SDL_ConvertPixels(captured->w, captured->h,
                               captured->format, captured->pixels, captured->pitch,
                               SDL_PIXELFORMAT_BGRA32,
                               runtime.latestCapturedFrame.pixels.data(),
                               static_cast<int>(stride));
      }
      SDL_DestroySurface(captured);
    }
    if (!asyncCaptured && readbackTarget) {
      SDL_SetRenderTarget(g.outputRenderer, previousTarget);
    }
    if (!ok) {
      return false;
    }

    if (orientationDegrees != 0 && !asyncCaptured) {   // the asynchronous one is turned already
      std::vector<std::uint8_t> rotatedPixels;
      int rotatedW = captureW;
      int rotatedH = captureH;
      if (!rotateCapturedFramePixels(
            runtime.latestCapturedFrame.pixels,
            captureW,
            captureH,
            orientationDegrees,
            rotatedPixels,
            rotatedW,
            rotatedH)) {
        return false;
      }
      runtime.latestCapturedFrame.pixels.swap(rotatedPixels);
      captureW = rotatedW;
      captureH = rotatedH;
    }

    nowMs = SDL_GetTicks();
    runtime.latestCapturedFrame.width = captureW;
    runtime.latestCapturedFrame.height = captureH;
    runtime.latestCapturedFrame.capturedAtMs = nowMs;
    runtime.lastEgressCaptureAtMs = nowMs;
    // The asynchronous read has put its pictures in the recording's queue
    // itself; this frame is the last of them.
    if (asyncCaptured && !runtime.streamHdr && recording) runtime.recordQueuedAtMs = nowMs;
    if (runtime.streamHdr) {
      const int source = hdrRecordingSource(outputIndex);
      // A source showing the test card has already handed over its programme
      // (renderOutputCompositor); reading it now would record the card.
      if (source >= 0 && !project_.outputs[static_cast<std::size_t>(source)].outputTestCardEnabled) {
        captureHdrRecordFrame(outputRuntimes_[static_cast<std::size_t>(source)], runtime, nowMs);
      }
    }

    int delayMs = std::clamp(project_.outputs[outputIndex].outputDelayMs, 0, 5000);
    if (delayMs <= 0) {
      runtime.delayFrames.clear();
      return true;
    }

    OutputRuntime::CapturedFrame delayedFrame;
    delayedFrame.width = captureW;
    delayedFrame.height = captureH;
    delayedFrame.capturedAtMs = nowMs;
    delayedFrame.pixels.assign(runtime.latestCapturedFrame.data(),
                               runtime.latestCapturedFrame.data() + runtime.latestCapturedFrame.bytes());
    runtime.delayFrames.push_back(std::move(delayedFrame));

    size_t maxFrames = static_cast<size_t>(std::clamp(delayMs / 8 + 12, 16, 900));
    while (runtime.delayFrames.size() > maxFrames) {
      runtime.delayFrames.pop_front();
    }
    while (runtime.delayFrames.size() > 2 &&
           nowMs > runtime.delayFrames.front().capturedAtMs + static_cast<Uint64>(delayMs + 2500)) {
      runtime.delayFrames.pop_front();
    }
    return true;
  }

  // A buffer for the asynchronous readback to write into: one nobody else
  // holds any more (the writer has written it, and no packet, held frame or
  // publication still points at it), or a new one. A handful at most, since
  // the writer's queue is bounded.
  std::shared_ptr<std::vector<std::uint8_t>> pooledEgressBuffer(OutputRuntime& runtime, std::size_t bytes) {
    auto buffer = runtime.egressFrames.get(bytes, 12, std::max<std::size_t>(12, egressWaitingBudget() / std::max<std::size_t>(1, bytes) + 8));
    return buffer ? buffer : std::make_shared<std::vector<std::uint8_t>>(bytes);   // none made yet: this picture still counts
  }

  const OutputRuntime::CapturedFrame* outputFrameForEgress(int outputIndex, OutputRuntime& runtime) const {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) {
      return nullptr;
    }
    const OutputTarget& output = project_.outputs[outputIndex];
    int delayMs = std::clamp(output.outputDelayMs, 0, 5000);
    if (delayMs > 0) {
      Uint64 nowMs = SDL_GetTicks();
      const OutputRuntime::CapturedFrame* selected = nullptr;
      for (const auto& frame : runtime.delayFrames) {
        if (frame.width <= 0 || frame.height <= 0 || frame.pixels.empty()) {
          continue;
        }
        if (nowMs >= frame.capturedAtMs + static_cast<Uint64>(delayMs)) {
          selected = &frame;
        }
      }
      if (selected) {
        return selected;
      }
    }
    if (runtime.latestCapturedFrame.width > 0 &&
        runtime.latestCapturedFrame.height > 0 &&
        !runtime.latestCapturedFrame.empty()) {
      return &runtime.latestCapturedFrame;
    }
    return nullptr;
  }

  const OutputRuntime::CapturedFrame* ensureBlackOutputFrameForEgress(
      int outputIndex,
      OutputRuntime& runtime,
      int width,
      int height) {
    if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size())) {
      return nullptr;
    }
    width = std::max(1, width);
    height = std::max(1, height);
    int orientationDegrees = normalizeOutputOrientationDegrees(project_.outputs[outputIndex].outputOrientationDegrees);
    if (orientationDegrees == 90 || orientationDegrees == 270) {
      std::swap(width, height);
    }
    size_t frameBytes = static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
    if (runtime.latestCapturedFrame.pixels.size() != frameBytes) {
      runtime.latestCapturedFrame.pixels.assign(frameBytes, 0u);
    } else {
      std::fill(runtime.latestCapturedFrame.pixels.begin(), runtime.latestCapturedFrame.pixels.end(), 0u);
    }
    if (runtime.latestCapturedFrame.pixels.empty()) {
      return nullptr;
    }
    runtime.latestCapturedFrame.shared = nullptr;   // the black frame is in `pixels`
    Uint64 nowMs = SDL_GetTicks();
    runtime.latestCapturedFrame.width = width;
    runtime.latestCapturedFrame.height = height;
    runtime.latestCapturedFrame.capturedAtMs = nowMs;
    runtime.lastEgressCaptureAtMs = nowMs;
    return &runtime.latestCapturedFrame;
  }

  void sendOutputStreamFrame(int outputIndex, int width, int height, double fpsHint) {
    OutputRuntime* runtime = runtimeForOutput(outputIndex);
    if (!runtime) {
      return;
    }
    const OutputRuntime::CapturedFrame* frame = outputFrameForEgress(outputIndex, *runtime);
    if (runtime->streamHdr) {
      // The encoder takes the HDR frame (P010 from the writer): never the BGRA one, and
      // only at the raster it was started with (the spec restarts it on a
      // change; until then a frame of another size is not sent).
      const auto& hdrFrame = runtime->hdrRecordFrame;
      frame = (hdrFrame.empty() || hdrFrame.width != runtime->streamHdrWidth ||
               hdrFrame.height != runtime->streamHdrHeight) ? nullptr : &hdrFrame;
    }
    if ((!frame || frame->width <= 0 || frame->height <= 0 || frame->empty()) &&
        width > 0 && height > 0 && !runtime->streamHdr) {
      // A placeholder the size of what the capture makes. For a recording
      // scaled on the GPU that is the RECORDING's raster, not the
      // programme's: the encoder is started at the first frame's size, so a
      // programme-sized placeholder locked a 1080p take of a 4K programme to
      // 4K, and every real frame after it went down the pipe misread --
      // MEASURED, a flat grey picture, the video track 5 s of a 12 s take.
      int placeholderW = width;
      int placeholderH = height;
      if (runtime->egressScaleTexture && runtime->egressScaleW > 0 && runtime->egressScaleH > 0) {
        placeholderW = runtime->egressScaleW;
        placeholderH = runtime->egressScaleH;
      }
      frame = ensureBlackOutputFrameForEgress(outputIndex, *runtime, placeholderW, placeholderH);
    }
    if (!frame || frame->width <= 0 || frame->height <= 0 || frame->empty()) {
      return;
    }

    std::string writerFailure = outputStreamWriterFailure(*runtime);
    if (!writerFailure.empty() && refuseHardwareTakeIfEarly(*runtime)) return;
    if (!writerFailure.empty()) {
      if (writerFailure != runtime->streamFailureReason) {   // once per reason, not every retry
        std::cerr << "stream: output " << (outputIndex + 1) << ": " << writerFailure << std::endl;
      }
      runtime->streamStartFailed = true;
      runtime->streamRestartBlockedUntilMs = SDL_GetTicks() + 1500;
      setOutputHealthState(outputIndex, OutputHealthState::Error, writerFailure);
      stopOutputStreamRuntime(*runtime);
      if (outputIndex == project_.focusedOutputIndex) {
        triggerToast(writerFailure);
      }
      return;
    }

    if (!ensureOutputStreamRunning(outputIndex, frame->width, frame->height, fpsHint)) {
      return;
    }
    runtime = runtimeForOutput(outputIndex);
    // A FILE KEEPS THE SIZE IT OPENED AT. A recording never restarts mid-take
    // (ensureOutputStreamRunning), so its encoder still expects the take's
    // first raster -- and when the programme changed size under it (turning a
    // window output back on switches the show to the display's own size), the
    // frames that followed went down the pipe at the new size with nothing to
    // stop them: the recording fell further behind every second and RECORD
    // OFF never came back (found 2026-11-13; in released builds too). The
    // usual capture now scales into the take's size (captureOutputFrameForEgress);
    // a frame of another size that still gets here starts the next segment at
    // its own size, as the size cap does, with the timecode carried on.
    if (runtime && runtime->streamToFile && !runtime->streamHdr && runtime->streamFrameWidth > 0 &&
        (frame->width != runtime->streamFrameWidth || frame->height != runtime->streamFrameHeight)) {
      std::cerr << "recording: output " << (outputIndex + 1) << " changed size mid-take ("
                << runtime->streamFrameWidth << "x" << runtime->streamFrameHeight << " -> " << frame->width
                << "x" << frame->height << "); continuing in a new segment" << std::endl;
      showLog("RECORD SEGMENT", "the picture changed size: new file at " + std::to_string(frame->width) + "x" +
                                  std::to_string(frame->height));
      stopOutputStreamRuntime(*runtime, /*rollingSegment=*/true);
      return;
    }
    // Starting the encoder may have just made it an HDR one, AFTER the frame
    // above was chosen: the first packet of every HDR take was a BGRA frame,
    // two thirds of an rgb48 one, and every frame after it landed 1440 rows
    // out of place (measured). So the HDR frame is chosen again, here.
    if (runtime && runtime->streamHdr) {
      const auto& hdrFrame = runtime->hdrRecordFrame;
      if (hdrFrame.empty() || hdrFrame.width != runtime->streamHdrWidth ||
          hdrFrame.height != runtime->streamHdrHeight) {
        return;
      }
      frame = &hdrFrame;
    }
    bool processAlive = false;
#ifdef _WIN32
    processAlive = runtime && runtime->streamProcess.running();
#else
    processAlive = runtime && runtime->streamPid > 0;
#endif
    if (!processAlive || !runtime->streamWriter) {
      return;
    }
    // ── Frame pacing ───────────────────────────────────────────────────────
    // A network stream sends only what is NEW: a duplicate frame costs
    // bandwidth and buys nothing, and the receiver has its own clock.
    //
    // A RECORDING is the opposite. The muxer stamps frames by arrival order at
    // the declared rate, so a frame we fail to deliver does not slow the file
    // down -- it shortens it. That is the whole "20-second take is 8 seconds
    // long and plays 2.5x fast" defect: it was never a timestamp problem, it
    // was a frame-COUNT problem. So the recording delivers exactly
    // rate x elapsed frames, repeating the last picture to cover a gap, which
    // is what a broadcast recorder does and what makes the duration correct by
    // construction instead of dependent on the capture keeping up.
    const bool toFileSink = outputStreamProtocolIsFile(
      normalizeOutputStreamProtocol(project_.outputs[outputIndex].streamProtocol));
    const bool toWebSink = outputStreamProtocolIsWeb(
      normalizeOutputStreamProtocol(project_.outputs[outputIndex].streamProtocol));
    // Roll onto a new file at the operator's cap or the filesystem's. The take
    // keeps running; only the file changes, and the next frame opens the next
    // segment with a fresh timestamped name.
    if (toFileSink && shouldRollRecordingSegment(*runtime)) {
      // Rolling, not stopping: the take continues into the next file, so its
      // frame count -- and therefore its timecode -- must carry over.
      stopOutputStreamRuntime(*runtime, /*rollingSegment=*/true);
      return;
    }
    if (toFileSink) {
      watchRecordingDisk(SDL_GetTicks(),
                         runtime->recordFramesWritten > static_cast<std::uint64_t>(recordingFps(fpsHint) / 2.0));
    }
    int pacerRepeats = 1;
    // What a recording writes this tick: each picture once, in order, and the
    // last one again where none has come (core/record_frame_queue.hpp).
    std::vector<OutputRuntime::CapturedFrame> writing;
    bool anyFresh = false;
    if (toFileSink) {
      const Uint64 nowMs = SDL_GetTicks();
      auto& queue = runtime->recordFrames;
      queue.setRate(std::max(1.0, recordingFps(fpsHint)));
      // The black placeholder above is not a picture: it stands in only when
      // none comes at all.
      const bool placeholder = !runtime->streamHdr && !runtime->latestCapturedFrame.shared &&
                               runtime->egressScaleTexture && frame == &runtime->latestCapturedFrame &&
                               runtime->egressReadback && !runtime->egressReadbackUnavailable;
      if (!placeholder) queueNewRecordingFrames(outputIndex, *runtime, *frame);
      if (runtime->recordPacerStartMs == 0) {
        // The clock starts once the queue holds what it is meant to: a start
        // on an empty one wrote the first picture over and over. And once they
        // come evenly: the encoder and the readback have only just opened, and
        // a take began with the pictures that held up. Half a second at most; a
        // quarter for an output that draws nothing yet.
        // Ones still there from a moment ago are as good (an encoder that was
        // refused and started again); older ones belong to an earlier take.
        queue.keepOnly([&](const OutputRuntime::CapturedFrame& one) {
          return fitsRecording(*runtime, one) && one.capturedAtMs + 500 >= nowMs;
        });
        if (runtime->recordPrimingSinceMs == 0) runtime->recordPrimingSinceMs = nowMs;
        const Uint64 waited = nowMs - runtime->recordPrimingSinceMs;
        if (!queue.ready() && waited < 250) return;
        // A hardware attempt may be refused after it starts. Begin its bounded
        // replayable prefix as soon as the cushion exists, rather than discarding
        // half a second of the take while waiting for a steady-start verdict.
        if (queue.ready() && !runtime->streamUsedHardware &&
            !runtime->recordSteady.steady(recordingFps(fpsHint)) && waited < 500) return;
        queue.startWith(queue.cushion() + 1);
        runtime->egressCadence.forgetCounts();
        for (OutputRuntime& one : outputRuntimes_) one.recordGapLinesLeft = 8;
        runtime->recordPacerStartMs = nowMs;
        // The sound starts here too: what was played while the pictures
        // gathered belongs to none of them.
        primeOutputStreamAudioReadPositions(outputIndex, *runtime);
        runtime->recordFramesWritten = 0;
        runtime->recordFreshFrames = 0;
        runtime->lastFreshCaptureMs = nowMs;
        runtime->recordClock.restart(nowMs);
        // The sound waits as long as the picture does (recordAudioDelayLine).
        // An HDR take's picture comes out of the ring of the output it reads.
        bool lateReadback = runtime->egressReadback && !runtime->egressReadbackUnavailable;
        if (runtime->streamHdr) {
          const int source = hdrRecordingSource(outputIndex);
          const OutputRuntime* from = source >= 0 ? &outputRuntimes_[static_cast<std::size_t>(source)] : nullptr;
          lateReadback = from && ((from->hdrP010Readback && !from->hdrP010Unavailable) ||
                                  (from->hdrReadback && !from->hdrReadbackUnavailable));
        }
        runtime->recordAudioDelayChunks =
          (lateReadback ? static_cast<std::size_t>(deckboy::gpu::kAsyncReadbackDepth) : 0) + queue.cushion();
      }
      const double rate = std::max(1.0, recordingFps(fpsHint));
      // Owed by the take's own clock, which follows the sound card while a
      // deck is sounding (RecordClockSteer) and is the PC's clock otherwise.
      runtime->recordClock.advance(nowMs);
      const std::uint64_t owed =
        static_cast<std::uint64_t>(runtime->recordClock.seconds * rate) + 1;
      // ── Dropped-frame alarm ──────────────────────────────────────────────
      // The pacer knows exactly what the timeline owes and exactly what has
      // been delivered, so a shortfall is measurable rather than inferred. Both
      // AJA and OBS treat this as a first-class warning, and rightly: a
      // recording that quietly runs short looks perfectly healthy until an
      // editor opens it. Deckboy dropped frames silently, which is how a
      // twenty-second take became eight seconds with nobody the wiser.
      //
      // Reported once a second while it persists, so a wedged disk is loud
      // without spamming the operator every frame.
      // The asynchronous readback is a PIPELINE: the frame handed to the writer
      // is kAsyncReadbackDepth behind the one just rendered, so a perfectly
      // healthy recording sits a constant few frames behind what the pacer says
      // is owed. Reporting that as a drop meant EVERY 4K take raised
      // "RECORDING DROPPING FRAMES - 3 behind" once a second for its whole
      // length and drove the output into an error state -- while the file came
      // out 449 frames of 450. An alarm that cries wolf on every take is worse
      // than no alarm, because the operator learns to ignore the one that
      // matters. MEASURED after this: 4K at 30, 50 and 60 all silent, and the
      // genuinely starved synchronous path at 2160p50 still shouts.
      //
      // The floor is a QUARTER SECOND of frames, not a frame count, because
      // that is the thing an operator can act on: "you are 5 frames behind at
      // 60" is jitter the pacer absorbs, while "you are a quarter second
      // behind" is a disk or an encoder in trouble. A starved capture sits
      // HUNDREDS behind and trips this instantly.
      const std::uint64_t pacerAllowance = std::max<std::uint64_t>(
        static_cast<std::uint64_t>(deckboy::gpu::kAsyncReadbackDepth) + 2u,
        static_cast<std::uint64_t>(rate / 4.0));
      // Two different faults, and they need two different tests.
      //
      // Counting FRESH frames against the recording rate looks right and is
      // not: a 30fps source recorded at 60 is half repeats BY DEFINITION, so
      // that test fires on a perfectly good take. It was fired on every
      // standard above the source rate before this was noticed.
      //
      // What actually matters is whether the picture has gone STALE -- the
      // capture stopped producing anything new -- because the pacer will
      // happily paper over that with repeats and hand back a duration-correct
      // file of one still image, reporting no fault at all.
      // A STILL IS NOT A STALL, and an alarm that cannot tell them apart is
      // worse than no alarm -- it teaches the operator to ignore the one that
      // matters. Recording a slide, a graphic, a paused clip or an audio cue
      // produces no new picture BY DESIGN, and this used to raise the output
      // into an ERROR state and toast about it once a second for the length of
      // the take.
      //
      // So it asks whether the picture is SUPPOSED to be moving. A still-kind
      // cue, an audio cue, a deck with nothing live, and a transport that is
      // not playing are all legitimately frozen. Everything else -- a video, a
      // camera, a capture card, an NDI source, mid-playback -- is not, and a
      // frozen picture there is the fault this alarm was written for.
      //
      // A still with an animating effect stack still produces fresh frames, so
      // it never reaches here in the first place.
      const bool pictureShouldBeMoving = [&]() {
        if (outputIndex < 0 || outputIndex >= static_cast<int>(project_.outputs.size()) ||
            project_.decks.empty()) {
          return false;
        }
        const int lastDeck = static_cast<int>(project_.decks.size()) - 1;
        const int wanted = project_.outputs[static_cast<std::size_t>(outputIndex)].hostDeckIndex;
        const int hostDeck = std::clamp(wanted, 0, lastDeck);
        const Cue* live = activeCuePtr(hostDeck);
        if (!live) return false;                      // nothing on air
        if (live->kind == CueKind::Audio) return false;  // no picture at all
        if (isDefaultStillDurationCueKind(live->kind)) return false;
        const DeckRuntime* deckRuntime = runtimeForDeck(hostDeck);
        if (!deckRuntime || !deckRuntime->mediaEngine) return false;
        return deckRuntime->mediaEngine->state() == TransportState::Playing;
      }();
      // THREE SECONDS, AND ONCE. Half a second of an unchanged picture is not
      // a fault -- a slide, a held last frame, a shot of a locked-off camera
      // on a still set, or simply a video of something that is not moving.
      // What this is for is a file that will be ONE FRAME for its whole
      // length, and that is still obvious after three seconds.
      //
      // It also said it once a second for the length of the take, which is how
      // an alarm teaches an operator to ignore it. Now it speaks once per
      // stall and goes quiet again the moment the picture moves.
      if (pictureShouldBeMoving && runtime->lastFreshCaptureMs != 0 &&
          nowMs - runtime->lastFreshCaptureMs > 3000) {
        if (!runtime->recordStallWarned) {
          runtime->recordStallWarned = true;
          runtime->lastDropWarnMs = nowMs;
          const std::string msg =
            "RECORDING PICTURE STALLED - no new frame for " +
            std::to_string((nowMs - runtime->lastFreshCaptureMs) / 1000) + "s";
          setOutputHealthState(outputIndex, OutputHealthState::Error, msg);
          triggerToast(msg);
          showLog("RECORD STALL", msg);
          std::cerr << "record-drop: " << msg << " (output " << outputIndex
                    << ")" << std::endl;
        }
      }
      // And the original: are we DELIVERING what the timeline owes? With the
      // catch-up in place this should not happen, which is exactly why it is
      // worth keeping -- if it fires, the writer is not draining.
      if (owed > runtime->recordFramesWritten + pacerAllowance) {
        const std::uint64_t behind = owed - runtime->recordFramesWritten;
        if (nowMs - runtime->lastDropWarnMs >= 1000) {
          runtime->lastDropWarnMs = nowMs;
          const std::string msg =
            "RECORDING DROPPING FRAMES - " + std::to_string(behind) + " behind";
          setOutputHealthState(outputIndex, OutputHealthState::Error, msg);
          triggerToast(msg);
          showLog("RECORD DROP", msg);
          // Also to stderr. The three lines above reach the operator's screen
          // and the show log, which is the right place for an operator -- but
          // it left the condition invisible to anything reading the process's
          // output: a support bundle, a CI harness, a field diagnosis over ssh.
          // A recording running short is exactly the thing you want in the log
          // you actually have.
          std::cerr << "record-drop: " << msg << " (output " << outputIndex
                    << ")" << std::endl;
        }
        runtime->recordDroppedFrames = behind;
      }
      if (runtime->recordFramesWritten >= owed) {
        return;   // ahead of schedule; nothing is due yet
      }
      // CATCH UP, within reason. One frame per render tick can never close a
      // deficit -- if the loop runs at 9fps and the recording wants 30, the
      // file comes out a third of its length however long the take is.
      //
      // Two earlier attempts at this wedged the encoder, and it is worth being
      // clear why they cannot now: back then every packet COPIED the raster
      // (33MB at 4K) and the writer had a single mailbox slot, so a burst
      // meant megabytes of copying to produce one written frame. Packets now
      // share one immutable buffer and the writer has a real queue, so a
      // repeat costs a pointer.
      //
      // Capped at four a tick and bounded by the queue anyway: a recorder that
      // is behind should recover over a second, not empty its deficit into the
      // encoder in one go and lurch.
      const std::uint64_t behindNow = owed - runtime->recordFramesWritten;
      pacerRepeats = static_cast<int>(std::min<std::uint64_t>(behindNow, 4u));
      const auto& startupWriter = runtime->streamWriter;
      {
        std::lock_guard<std::mutex> lock(startupWriter->mutex);
        startupWriter->maxQueued = deckboy::core::record_room::pictures(frame->bytes(), rate, egressWaitingBudget());
      }
#ifdef _WIN32
      if (processorDraws_) {
        std::size_t queued = 0;
        {
          std::lock_guard<std::mutex> lock(startupWriter->mutex);
          queued = startupWriter->queue.size();
        }
        const bool first = startupWriter->encoderFirst.update(queued, rate, static_cast<double>(SDL_GetTicks()) / 1000.0);
        if (first != startupWriter->encoderIsFirst) {
          startupWriter->encoderIsFirst = first;
          runtime->streamProcess.goFirst(first);
        }
      }
#endif
      if (startupWriter && deckboy::core::record_file_audio::waiting(startupWriter->realFileAudio,
              startupWriter->audioPipeFd.load(std::memory_order_acquire) >= 0)) {
        // The sole producer reserves a bounded prefix BEFORE consuming PCM.
        // The writer can only remove queued picture slots after this check.
        std::lock_guard<std::mutex> lock(startupWriter->mutex);
        if (startupWriter->stop || startupWriter->failed) return;
        pacerRepeats = deckboy::core::record_file_audio::reserveStartupSlots(pacerRepeats,
          startupWriter->queue.size(), startupWriter->maxQueued);
        if (pacerRepeats == 0) return;
      } else {
        // No more than the writer has room for, asked BEFORE a picture or its
        // sound is taken: what it refused was gone, sound and all.
        std::lock_guard<std::mutex> lock(startupWriter->mutex);
        const std::size_t room = startupWriter->maxQueued - std::min(startupWriter->queue.size(), startupWriter->maxQueued);
        pacerRepeats = static_cast<int>(std::min(static_cast<std::size_t>(pacerRepeats), room));
        if (pacerRepeats == 0) {
          startupWriter->packetsDropped += 1;   // the encoder is not draining
          return;
        }
      }
      for (int i = 0; i < pacerRepeats; ++i) {
        std::optional<OutputRuntime::CapturedFrame> next = queue.next();
        while (next && !fitsRecording(*runtime, *next)) {
          // From before the take, or before it changed size or kind.
          next = queue.waiting() > 0 ? queue.next() : std::nullopt;
        }
        if (next) {
          runtime->recordLastWritten = std::move(*next);
          anyFresh = true;
        } else if (!fitsRecording(*runtime, runtime->recordLastWritten)) {
          runtime->recordLastWritten = {};   // nothing yet: this tick's own frame
          runtime->recordLastWritten.width = frame->width;
          runtime->recordLastWritten.height = frame->height;
          runtime->recordLastWritten.capturedAtMs = frame->capturedAtMs;
          runtime->recordLastWritten.hdrEncoder = frame->hdrEncoder;
          runtime->recordLastWritten.shared =
            frame->shared ? frame->shared : std::make_shared<const std::vector<std::uint8_t>>(frame->pixels);
        }
        writing.push_back(runtime->recordLastWritten);
      }
    } else if (toWebSink) {
      // Raw video has no timestamps. Its frame count must follow the same
      // clock as PCM, including when rendering supplies a repeated picture.
      const Uint64 nowMs = SDL_GetTicks();
      const double elapsed = runtime->webClockUpdatedMs == 0 ? 0.0
        : static_cast<double>(nowMs - runtime->webClockUpdatedMs) / 1000.0;
      runtime->webClockUpdatedMs = nowMs;
      runtime->webClockSeconds += elapsed;
      const auto clock = deckAudioRing_.clockSample(streamAudioDecksForOutput(outputIndex), runtime->webClockDeck);
      if (clock.deckIndex >= 0) {
        if (clock.deckIndex != runtime->webClockDeck || clock.samples < runtime->webClockSamples) {
          // A different deck, a cleared ring, or audio returning after silence:
          // keep the mux timeline continuous and establish a new sample origin.
          runtime->webAudioClockSeconds = runtime->webClockSeconds - clock.ageSeconds;
        } else {
          runtime->webAudioClockSeconds += static_cast<double>(clock.samples - runtime->webClockSamples) / 96000.0;
        }
        runtime->webClockSamples = clock.samples;
        runtime->webClockSeconds = runtime->webAudioClockSeconds + clock.ageSeconds;
      }
      runtime->webClockDeck = clock.deckIndex;
      const double rate = outputStreamFps(fpsHint);
      const std::uint64_t owed = static_cast<std::uint64_t>(
        std::max(0.0, runtime->webClockSeconds) * rate) + 1;
      if (runtime->webFramesQueued >= owed) return;
      if (owed - runtime->webFramesQueued > static_cast<std::uint64_t>(rate * 2.0)) {
        // A sustained overload cannot be repaired by sending old audio with
        // a current picture. Rejoin at a new, synchronized encoder epoch --
        // and LIGHTER, a step at a time, or a machine that cannot encode this
        // picture in time restarts forever and nobody ever sees a monitor.
        stepDownWebEncode();
        stopOutputStreamRuntime(*runtime);
        setOutputHealthState(outputIndex, OutputHealthState::Recovering, "web encoder cannot keep up");
        return;
      }
      pacerRepeats = static_cast<int>(std::min<std::uint64_t>(owed - runtime->webFramesQueued, 4));
      // Only the main thread adds packets. Reserving capacity before pulling
      // PCM prevents audio advancing when the corresponding video is refused.
      std::lock_guard<std::mutex> lock(runtime->streamWriter->mutex);
      pacerRepeats = std::min(pacerRepeats, static_cast<int>(
        OutputStreamWriterState::kMaxQueuedPackets - runtime->streamWriter->queue.size()));
      if (pacerRepeats == 0) return;
    } else if (runtime->lastStreamCaptureSentAtMs == frame->capturedAtMs) {
      return;
    }

    width = frame->width;
    height = frame->height;
    size_t stride = static_cast<size_t>(width) * 4u;
    size_t frameBytes = stride * static_cast<size_t>(height);
    if (frameBytes == 0) {
      return;
    }
    OutputStreamPacket packet;   // a stream's; a recording's are made below, one for each of `writing`
    packet.width = width;
    packet.height = height;
    packet.capturedAtMs = frame->capturedAtMs;
    // Published once per CAPTURED frame, then shared by every packet the pacer
    // emits from it. capturedAtMs is the identity: the pacer hands the same
    // frame back for each repeat, and re-copying it was pure waste.
    if (toFileSink) {
      runtime->egressPublished = nullptr;
    } else if (frame->shared) {
      runtime->egressPublished = frame->shared;   // pooled, written in place: no copy
      runtime->egressPublishedAtMs = frame->capturedAtMs;
    } else if (!runtime->egressPublished ||
        runtime->egressPublishedAtMs != frame->capturedAtMs ||
        runtime->egressPublished->size() != frame->pixels.size()) {
      runtime->egressPublished =
        std::make_shared<const std::vector<std::uint8_t>>(frame->pixels);
      runtime->egressPublishedAtMs = frame->capturedAtMs;
    }
    packet.videoBytes = runtime->egressPublished;
    packet.hdrEncoder = frame->hdrEncoder;
    // One entry per frame this tick will WRITE, filled below for a file sink
    // and handed out to the packets as they are queued. A network sink pushes
    // straight down the audio pipe instead and leaves this empty.
    std::vector<std::vector<std::int16_t>> audioChunks;
    // Cross-platform. This was inside #ifndef _WIN32, so on Windows the packet
    // NEVER carried audio -- the deck mix sat buffered and unread while the
    // encoder muxed silence. Gated on the writer actually having somewhere to
    // put it, which on Windows arrives once ffmpeg connects to the named pipe.
    {
      // The connector publishes the fd into the writer on every platform.
      const bool haveAudioSink = runtime->streamWriter &&
                                 runtime->streamWriter->audioPipeFd.load(
                                   std::memory_order_acquire) >= 0;
      // Real FILE and WEB audio collect from frame zero while connecting.
      // A FILE with no real input uses FFmpeg's anullsrc and must not consume
      // the deck ring or manufacture PCM for a non-existent descriptor.
      const bool realFileAudio = toFileSink && runtime->streamWriter &&
        runtime->streamWriter->realFileAudio;
      if (deckboy::core::record_file_audio::collect(haveAudioSink, toWebSink, realFileAudio)) {
        // ── ONE FRESH CHUNK PER FRAME WRITTEN, NOT PER FRAME CAPTURED ──────
        //
        // The pacer repeats a picture when the capture loop falls behind the
        // wall clock, so one captured frame can become up to four written
        // frames. The audio arithmetic is "48000/fps samples accompany one
        // frame", which is right for the frames that get WRITTEN -- so a
        // repeat needs its own chunk, read fresh from the ring.
        //
        // It used to collect one chunk and let the repeats COPY it along with
        // the raster. The sample count still matched the frame count, which is
        // why this survived every duration and frame-count check, but the
        // samples were duplicates: every repeated frame replayed its 1/fps of
        // audio. MEASURED, at 25fps against a marker clip: clicks arrived
        // 1.033s apart instead of 1.000s, a constant 3.3% stretch, because the
        // pacer was repeating about one frame in thirty. It grew to 10% at
        // 60fps, where the loop had less slack -- and shrank back to 3.8% when
        // the label texture cache freed up the main thread, which is what
        // pointed here. Video was unaffected throughout: a repeated FRAME is
        // correct output, a repeated SAMPLE is not.
        //
        // Collected before the writer lock is taken: the ring has its own
        // mutex and pushOutputStreamAudio takes the audio mutex, so gathering
        // these underneath writer->mutex would be a lock-order inversion.
        const int audioChunksNeeded = std::max(1, pacerRepeats);
        if (toFileSink) {
          audioChunks.reserve(static_cast<std::size_t>(audioChunksNeeded));
          for (int i = 0; i < audioChunksNeeded; ++i) {
            std::vector<std::int16_t> chunk = collectOutputAudioFrameSamples(
              outputIndex,
              runtime->streamAudioReadSamplesByDeck,
              runtime->streamAudioSampleRemainder,
              fpsHint,
              &runtime->streamAudioOwedSamples,
              &runtime->streamAudioDecksQuiet,
              &runtime->recordClock);
            if (runtime->recordAudioDelayChunks > 0) {
              // Through the delay line: out comes the chunk from as many
              // frames ago as the picture is behind, or silence the same
              // length while it fills, so every written frame still carries
              // exactly its share of samples.
              const std::size_t length = chunk.size();
              runtime->recordAudioDelayLine.push_back(std::move(chunk));
              if (runtime->recordAudioDelayLine.size() > runtime->recordAudioDelayChunks) {
                chunk = std::move(runtime->recordAudioDelayLine.front());
                runtime->recordAudioDelayLine.pop_front();
              } else {
                chunk.assign(length, 0);
              }
            }
            audioChunks.push_back(std::move(chunk));
          }
        } else {
          // A NETWORK SINK MUST NEVER WAIT ON THE VIDEO QUEUE FOR ITS AUDIO.
          //
          // The encoder is given two inputs -- raw video on a pipe, PCM on a
          // second one -- and it reads them in one loop. Starve the audio and
          // it blocks there, which means it stops draining video, which means
          // the writer's 3.7MB blocking write never returns, which means the
          // queue fills, which means no further packet can be enqueued -- and
          // the audio only ever travelled ON a packet. That loop has no way
          // out of itself: measured, every network stream delivered exactly
          // two frames and 66ms of audio and then sat there for ever with the
          // health readout still saying "live".
          //
          // So audio goes straight to the audio thread, which has always had
          // its own pipe, its own mutex and its own condition variable. It is
          // one frame's worth per frame WRITTEN either way (the collector pads
          // with silence when a deck is quiet, so a silent show still feeds
          // the encoder), which is what keeps the counts -- and therefore the
          // sync -- aligned.
          //
          // TODAY THIS LOOP RUNS ONCE. pacerRepeats is only ever raised inside
          // the toFileSink branch above; a stream returns early on a repeated
          // capture and never emits the same picture twice. The loop is here
          // so the two sinks compute audio the same way and a future change
          // that lets a stream repeat cannot reintroduce the recording's bug.
          // It is NOT fixing a fault a stream can currently have -- an earlier
          // version of this comment claimed it was, on a reading of the code
          // rather than a measurement, and that was wrong.
          for (int i = 0; i < audioChunksNeeded; ++i) {
            pushOutputStreamAudio(
              runtime->streamWriter,
              collectOutputAudioFrameSamples(
                outputIndex,
                runtime->streamAudioReadSamplesByDeck,
                runtime->streamAudioSampleRemainder,
                fpsHint,
                toWebSink ? &runtime->streamAudioOwedSamples : nullptr,
                toWebSink ? &runtime->streamAudioDecksQuiet : nullptr));
          }
        }
      }
    }

    auto writer = runtime->streamWriter;
    bool writerFailed = false;
    std::string writerFailureReason;
    {
      std::lock_guard<std::mutex> lock(writer->mutex);
      writerFailed = writer->failed;
      writerFailureReason = writer->failureReason;
    }
    if (writerFailed && refuseHardwareTakeIfEarly(*runtime)) return;
    if (writerFailed) {
      runtime->streamStartFailed = true;
      runtime->streamRestartBlockedUntilMs = SDL_GetTicks() + 1500;
      // WHY, from the encoder itself: "stream video stopped" alone could not
      // tell a bad address from a missing codec (CI, 2026-11-26).
      std::string reason = writerFailureReason.empty() ? "stream write failed" : writerFailureReason;
      const std::string said = streamEncoderSaid(*runtime);
      if (!said.empty()) reason += " -- the encoder said: " + said;
      if (reason != runtime->streamFailureReason) {   // once per reason, not every retry
        std::cerr << "stream: output " << (outputIndex + 1) << ": " << reason << std::endl;
      }
      setOutputHealthState(outputIndex, OutputHealthState::Error, reason);
      stopOutputStreamRuntime(*runtime);
      if (outputIndex == project_.focusedOutputIndex) {
        triggerToast("stream stopped");
      }
      return;
    }
    int accepted = 0;
    {
      std::lock_guard<std::mutex> lock(writer->mutex);
      for (int repeat = 0; repeat < pacerRepeats; ++repeat) {
        if (writer->queue.size() >= writer->maxQueued) {
          // Genuinely lost: the encoder is not draining. Counted so the pacer's
          // accounting stays honest -- it used to increment regardless, so a
          // file that ran short still reported every frame delivered.
          writer->packetsDropped += 1;
          break;
        }
        if (toFileSink) {
          const auto& one = writing[static_cast<std::size_t>(repeat)];
          packet.width = one.width;
          packet.height = one.height;
          packet.capturedAtMs = one.capturedAtMs;
          packet.videoBytes = one.shared;
          packet.hdrEncoder = one.hdrEncoder;
        }
        // The last repeat may move; the others share the same buffer, so each
        // costs a pointer rather than a raster.
        if (repeat + 1 < pacerRepeats) {
          writer->queue.push_back(packet);
        } else {
          writer->queue.push_back(std::move(packet));
        }
        writer->packetsQueued += 1;
        writer->mostQueued = std::max(writer->mostQueued, writer->queue.size());
        ++accepted;
      }
    }
    if (toFileSink && runtime->streamUsedHardware && !runtime->recordStartupUnavailable) {
      const std::size_t budget = egressWaitingBudget();
      const double rate = std::max(1.0, recordingFps(fpsHint));
      for (int i = 0; i < accepted; ++i) {
        const auto& one = writing[static_cast<std::size_t>(i)];
        const bool newPicture = runtime->recordStartupPackets.empty() ||
          runtime->recordStartupPackets.back().videoBytes != one.shared;
        const std::size_t videoSize = newPicture && one.shared ? one.shared->size() : 0;
        const std::size_t audioSize = static_cast<std::size_t>(i) < audioChunks.size()
          ? audioChunks[static_cast<std::size_t>(i)].size() * sizeof(std::int16_t) : 0;
        if (runtime->recordStartupPackets.size() >= static_cast<std::size_t>(rate * 3.0) ||
            videoSize > budget - std::min(budget, runtime->recordStartupBytes) ||
            audioSize > budget - std::min(budget, runtime->recordStartupBytes + videoSize)) {
          runtime->recordStartupPackets.clear();
          runtime->recordStartupBytes = 0;
          runtime->recordStartupUnavailable = true;
          break;
        }
        OutputStreamPacket saved;
        saved.width = one.width;
        saved.height = one.height;
        saved.capturedAtMs = one.capturedAtMs;
        saved.videoBytes = one.shared;
        saved.hdrEncoder = one.hdrEncoder;
        if (static_cast<std::size_t>(i) < audioChunks.size())
          saved.audioSamples = audioChunks[static_cast<std::size_t>(i)];
        runtime->recordStartupPackets.push_back(std::move(saved));
        runtime->recordStartupBytes += videoSize + audioSize;
      }
    }
    // EACH QUEUED FRAME'S SOUND GOES TO THE AUDIO THREAD NOW, not when the
    // writer reaches that frame. It used to ride on the packet, and the
    // writer only moves to the next packet once the picture before it is
    // down the pipe -- while ffmpeg reads the sound in 1024-sample blocks and
    // will not read more picture while the sound is short of it. At 60 fps a
    // frame carries 800 samples, so four frames in the sound was short of a
    // block, ffmpeg waited for sound, the writer waited for ffmpeg, and the
    // take stopped dead: MEASURED, ProRes at 60 fps wrote a 0-byte file, four
    // frames delivered, for the whole take (H.264's AAC path happened not to
    // stall). A network sink already pushes its sound straight to the thread
    // for the same reason. The chunks are the accepted frames' own, in order,
    // so the counts -- and the sync -- are what they were; a refused frame's
    // sound goes with it. Outside writer->mutex: pushOutputStreamAudio takes
    // the audio mutex, and the audio thread takes them the other way round.
    for (int i = 0; i < accepted && static_cast<std::size_t>(i) < audioChunks.size(); ++i) {
      if (!audioChunks[static_cast<std::size_t>(i)].empty()) {
        pushOutputStreamAudio(writer, audioChunks[static_cast<std::size_t>(i)]);
      }
    }
    // ── Is it draining? ────────────────────────────────────────────────────
    //
    // Health used to be set to Live purely because a process existed and a
    // socket had opened. It said "live" for eleven seconds about a stream that
    // had delivered two frames and would never deliver another. A sink that
    // has not accepted a packet in three seconds while frames are waiting is
    // not live, and the operator is the person who most needs to know.
    if (!toFileSink) {
      const Uint64 nowMs = SDL_GetTicks();
      std::uint64_t written = 0;
      std::uint64_t queued = 0;
      std::uint64_t vbytes = 0;
      {
        std::lock_guard<std::mutex> lock(writer->mutex);
        written = writer->packetsWritten;
        queued = writer->queue.size();
        vbytes = writer->videoBytesWritten;
      }
      if (written != runtime->streamLastSeenWritten) {
        runtime->streamLastSeenWritten = written;
        runtime->streamLastDrainAtMs = nowMs;
      } else if (queued > 0 && runtime->streamLastDrainAtMs > 0 &&
                 nowMs - runtime->streamLastDrainAtMs > 3000) {
        setOutputHealthState(outputIndex, OutputHealthState::Error,
                             "stream stalled - the far end is not taking frames");
      }
      // DELIVERED FRAMES PER SECOND, sampled about once a second.
      //
      // Not a bit rate: videoBytesWritten counts the BGRA handed to the
      // encoder, which at 720p24 is 707 Mb/s of raster and says nothing about
      // what reaches the far end -- ffmpeg owns the compressed size and does
      // not report it back. Frames delivered is the number that actually
      // answers "is it keeping up", and it is ours to measure honestly.
      (void) vbytes;
      if (runtime->streamRateSampledAtMs > 0 &&
          nowMs - runtime->streamRateSampledAtMs >= 1000) {
        const double secs = static_cast<double>(nowMs - runtime->streamRateSampledAtMs) / 1000.0;
        const std::uint64_t delta =
          written >= runtime->streamRateSampleBytes ? written - runtime->streamRateSampleBytes : 0;
        runtime->streamMeasuredKbps = static_cast<double>(delta) / secs;   // fps
        runtime->streamRateSampledAtMs = nowMs;
        runtime->streamRateSampleBytes = written;
      }
    }
    if (!toFileSink) {
      // Mark the capture dealt with even when the queue refused it. Its audio
      // has already gone, and the next capture is 16ms away -- retrying a
      // stale frame would collect that frame's audio a second time and walk
      // the two apart.
      runtime->lastStreamCaptureSentAtMs = frame->capturedAtMs;
    }
    if (accepted == 0) {
      return;
    }
    writer->cv.notify_one();
    runtime->lastStreamCaptureSentAtMs = frame->capturedAtMs;
    if (toWebSink) runtime->webFramesQueued += static_cast<std::uint64_t>(accepted);
    if (toFileSink) {
      runtime->recordFramesWritten += static_cast<std::uint64_t>(accepted);
      runtime->recordTakeFrames += static_cast<std::uint64_t>(accepted);
      if (anyFresh) {
        runtime->recordFreshFrames += 1;
        runtime->lastFreshCaptureMs = SDL_GetTicks();
        runtime->recordStallWarned = false;   // it moved; it may warn again
      }
    }
  }

