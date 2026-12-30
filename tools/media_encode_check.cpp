// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// The media encoder's decisions (core/media_encode.hpp): which format a job
// picks, the ffmpeg command it makes, what a result is refused for, why a
// failure happened, names, settings as text and the HDR to SDR table. No
// ffmpeg is run here; tools/check_media_encoder.py runs the real thing.
//
//   deckboy-media-encode-check                                    the checks
//   deckboy-media-encode-check --plan PROBE SETTINGS SRC DST LUT  the commands,
//       one argument a line, attempts separated by an empty line (PROBE is a
//       file holding ffprobe's answer), for the check that runs them
//   deckboy-media-encode-check --cube pq|hlg OUT                  the table
//   deckboy-media-encode-check --verify PROBE SETTINGS LUT RESULTPROBE

#include "core/atomic_file.hpp"
#include "core/file_look.hpp"
#include "core/media_encode.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <future>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <thread>

using namespace deckboy::encode;

namespace {

int fails = 0;
void check(bool ok, const char* what, const std::string& info = {}) {
  std::printf("  %-74s %s%s\n", what, ok ? "ok" : "FAIL  ", ok ? "" : info.c_str());
  if (!ok) ++fails;
}

std::string read(const char* path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

Facts clip(int w = 1920, int h = 1080, const char* pix = "yuv420p", double fps = 25.0, double seconds = 10.0) {
  Facts f;
  f.known = f.video = true;
  f.width = f.codedWidth = w;
  f.height = f.codedHeight = h;
  f.fps = fps;
  f.seconds = seconds;
  f.frames = std::llround(fps * seconds);
  f.codec = "h264";
  f.pixelFormat = pix;
  f.bits = bitsOf(pix);
  f.alpha = alphaIn(pix);
  f.sound.push_back({"aac", 2, 48000, seconds});
  return f;
}
Facts hdrClip() {
  Facts f = clip(3840, 2160, "yuv420p10le");
  f.codec = "hevc";
  f.matrix = "bt2020nc";
  f.primaries = "bt2020";
  f.transfer = "smpte2084";
  return f;
}
Machine machine(const char* h264 = "", const char* hevc = "") {
  Machine m;
  m.h264Card = h264;
  m.hevcCard = hevc;
  m.lutFile = "/tmp/pq.cube";
  return m;
}
Plan plan(const Facts& f, const Settings& s, const Machine& m = machine()) { return planEncode(f, s, m, "in.mov", "out.mp4"); }
std::string joined(const Plan& p, std::size_t i = 0) {
  std::string t;
  if (i < p.attempts.size()) for (const auto& a : p.attempts[i].args) t += a + " ";
  return t;
}
bool has(const std::string& all, const std::string& part) { return all.find(part) != std::string::npos; }
Settings goal(const char* id) { return settingsForGoal(id, Settings {}); }
Settings format(const char* id) {
  Settings s;
  s.goal = "custom";
  s.formatId = id;
  return s;
}
// What a perfect result of a plan would probe as.
Facts perfect(const Plan& p) {
  Facts f = clip(p.width, p.height, p.bits > 8 ? "yuv422p10le" : "yuv420p", p.fps, p.seconds);
  f.frames = p.frames;
  f.alpha = p.alpha;
  if (p.hdr) f.transfer = "smpte2084";
  f.sound.clear();
  for (const int c : p.channels) f.sound.push_back({"aac", c, 48000, p.soundSeconds});
  return f;
}

int checks() {
  std::puts("the job picks the format:");
  check(plan(clip(), goal("play")).formatId == "h264", "an ordinary clip plays as H.264");
  check(plan(clip(1920, 1080, "yuv422p10le"), goal("play")).formatId == "h265", "a 10-bit one as H.265");
  check(plan(hdrClip(), goal("play")).formatId == "h265" && plan(hdrClip(), goal("play")).hdr, "an HDR one as H.265, still HDR");
  check(plan(clip(7680, 1080), goal("play")).formatId == "h265", "one wider than 4096 as H.265");
  check(plan(clip(1920, 1080, "yuva444p10le"), goal("play")).formatId == "prores4444", "a transparent one as ProRes 4444");
  check(plan(clip(), goal("editor")).formatId == "prores", "an editor gets ProRes 422");
  check(plan(clip(1920, 1080, "argb"), goal("editor")).formatId == "prores4444", "and 4444 when there is transparency");
  check(plan(clip(), goal("sound")).formatId == "wav" && !plan(clip(), goal("sound")).video, "sound only is a WAV");
  check(goal("editor").after == After::File && goal("sound").after == After::File && goal("play").after == After::Switch,
        "only the playing jobs change the cue");
  { Settings s = goal("play"); s.formatId = "vp9"; check(plan(clip(), s).formatId == "vp9", "a named format wins over the job's"); }

  std::puts("a copy that must play smoothly here:");
  {
    const Facts uhd = clip(3840, 2160, "yuv420p10le");
    const Settings play = goal("play");
    const Plan first = plan(uhd, play);
    check(!easier(uhd, play, play, first, 2.4), "a smooth one stays as it is");
    check(!easier(uhd, play, play, first, 0.0), "and so does one nobody could time");
    const auto eight = easier(uhd, play, play, first, 1.1);
    check(eight && eight->width == 0 && plan(uhd, *eight).formatId == "h264" && plan(uhd, *eight).bits == 8, "a slow 10-bit one gives up its ten bits first");
    const auto small = eight ? easier(uhd, play, *eight, plan(uhd, *eight), 1.0) : std::nullopt;
    check(small && plan(uhd, *small).width == 2560 && plan(uhd, *small).height == 1440, "then size, by what is missing");
    Settings ten = play;
    ten.depth = Depth::Ten;
    const auto kept = easier(uhd, ten, ten, plan(uhd, ten), 1.0);
    check(kept && plan(uhd, *kept).bits == 10 && plan(uhd, *kept).width == 2560, "ten bits asked for by hand stay, and the size goes");
    Settings big = play;
    big.width = 3840;
    big.height = 2160;
    big.depth = Depth::Eight;
    check(!easier(uhd, big, big, plan(uhd, big), 0.5), "a size asked for by hand stays");
    const auto hdr = easier(hdrClip(), play, play, plan(hdrClip(), play), 1.0);
    check(hdr && plan(hdrClip(), *hdr).hdr && plan(hdrClip(), *hdr).width < hdrClip().width, "HDR stays HDR, and gets smaller");
    const Facts tall = clip(2160, 3840);
    const auto upright = easier(tall, play, play, plan(tall, play), 1.0);
    check(upright && plan(tall, *upright).height == 2560 && plan(tall, *upright).width == 1440, "a clip standing up stays so");
    const Settings editor = goal("editor");
    check(!easier(uhd, editor, editor, plan(uhd, editor), 0.5), "no other job is touched");
    check(!easier(uhd, format("h265"), format("h265"), plan(uhd, format("h265")), 0.5), "nor a format named by hand");
    check(has(joined(plan(clip(), play)), "-tune fastdecode") && !has(joined(plan(clip(), goal("small"))), "fastdecode"),
          "and it is made to decode fast");
  }

  std::puts("a completed recording's safe replacement:");
  {
    namespace fs = dbfs;
    std::error_code ec;
    const auto tmp = fs::temp_directory_path(ec);
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path dir = tmp / ("deckboy-safe-remux-check-" + std::to_string(stamp));
    const bool made = !ec && fs::create_directory(dir, ec) && !ec;
    check(made, "a private test directory is ready");
    if (made) {
      const fs::path original = dir / "recording.mov";
      const fs::path staged = dir / "recording.remux.mov";
      { std::ofstream out(original, std::ios::binary); out << "original take"; }
      using deckboy::core::replacePreparedFileAtomically;
      check(!replacePreparedFileAtomically(staged, original), "a missing prepared copy cannot replace the take");
      check(read(original.string().c_str()) == "original take", "the failed rename leaves the original intact");
      { std::ofstream out(staged, std::ios::binary); out << "complete rewritten take"; }
      const fs::path obstructed = dir / "blocked.mov";
      fs::create_directory(obstructed, ec);
      { std::ofstream out(obstructed / "keep.txt"); out << "keep"; }
      check(!replacePreparedFileAtomically(staged, obstructed), "a destination that cannot be replaced reports failure");
      check(read(staged.string().c_str()) == "complete rewritten take" &&
            read((obstructed / "keep.txt").string().c_str()) == "keep",
            "a failed install keeps the completed rewrite and existing destination");
      check(replacePreparedFileAtomically(staged, original), "a completed rewrite can replace the original atomically");
      check(read(original.string().c_str()) == "complete rewritten take" && !fs::exists(staged, ec),
            "the final recording is the whole rewritten file");
      fs::remove_all(dir, ec);
    }
  }

  std::puts("a drive that does not answer:");
  {
    using deckboy::core::FileLook;
    std::promise<void> back;
    const std::shared_future<void> comesBack = back.get_future().share();
    // Detached workers own their test state, even if a check fails.
    const auto asked = std::make_shared<std::atomic<int>>(0);
    FileLook look([asked, comesBack](const std::string& path) {
      ++*asked;
      if (path.rfind("/mnt/dead/", 0) == 0) comesBack.wait();
      return FileLook::Found {path.find("gone") == std::string::npos, 42};
    });
    auto settles = [&look](const std::string& path, double now, FileLook::Answer to) {
      for (int i = 0; i < 400; ++i) {
        if (look.look(path, now) == to) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
      return false;
    };
    check(look.look("/mnt/dead/a.mov", 0.0) == FileLook::Answer::Waiting, "the caller does not wait for it");
    for (int i = 0; i < 50; ++i) {
      look.look("/mnt/dead/folder" + std::to_string(i) + "/clip.mov", 0.1);
    }
    check(settles("/mnt/live/b.mov", 0.2, FileLook::Answer::There), "another drive still answers");
    check(settles("/mnt/live/gone.mov", 0.2, FileLook::Answer::Gone), "and says what is not there");
    check(look.room("/mnt/live/b.mov", 0.3) == 42, "and how much room it has");
    check(look.look("/mnt/dead/a.mov", 3.0) == FileLook::Answer::Silent, "after two seconds it is called silent");
    check(asked->load() == 3, "one worker waits on the dead mount, across fifty clip folders");
    back.set_value();
    check(settles("/mnt/dead/a.mov", 3.1, FileLook::Answer::There), "and it is believed again when it comes back");
    check(settles("/mnt/dead/folder49/clip.mov", 3.1, FileLook::Answer::There),
          "queued clip folders recover when their drive answers");
    check(FileLook::driveOf("Z:\\show\\a.mov") == "Z:" && FileLook::driveOf("z:/other/b.mov") == "Z:" &&
          FileLook::driveOf("\\\\?\\Z:\\show\\a.mov") == "Z:", "Windows drive aliases have one worker key");
    check(FileLook::driveOf("\\\\nas\\media\\x\\a.mov") == "//nas/media" &&
          FileLook::driveOf("//nas/media") == "//nas/media" &&
          FileLook::driveOf("//nas/media/") == "//nas/media" &&
          FileLook::driveOf("//?/UNC/nas/media/show/a.mov") == "//nas/media" &&
          FileLook::driveOf("//nas/other/a.mov") != "//nas/media", "one UNC share, including its root and long-path alias");
    check(FileLook::driveOf("/Volumes/Show/clips/a.mov") == "/Volumes/Show" &&
          FileLook::driveOf("/Volumes/Show/other/b.mov") == "/Volumes/Show" &&
          FileLook::driveOf("/Volumes/Show") == "/Volumes/Show" &&
          FileLook::driveOf("/Volumes/Other/clips/a.mov") == "/Volumes/Other", "one worker per macOS mounted volume");
    check(FileLook::driveOf("/mnt/dead") == "/mnt/dead" &&
          FileLook::driveOf("/mnt//dead/folder/a.mov") == "/mnt/dead" &&
          FileLook::driveOf("/media/me/Show/folder/a.mov") == "/media/me/Show" &&
          FileLook::driveOf("/run/media/me/Show/folder/a.mov") == "/run/media/me/Show", "Linux mount roots, not their clip folders");
    check(FileLook::driveOf("clip.mov") == FileLook::driveOf("relative/clips/b.mov"), "relative paths share the working drive key");
    using deckboy::core::Mount;
    std::vector<Mount> table;
    for (const char* line : {"/dev/sda1 / ext4 rw 0 0", "nas:/x /home/me/My\\040Show nfs4 rw 0 0",
                             "/dev/sdb1 /home/me/My\\040Show/usb fuseblk rw 0 0", "me@box:/ /srv/clips fuse.sshfs rw 0 0", "short"}) {
      Mount m;
      if (deckboy::core::parseMountLine(line, m)) table.push_back(m);
    }
    auto on = [&table](const char* path) { return deckboy::core::mountIn(table, path); };
    check(table.size() == 4 && on("/home/me/My Show/a/b/c.mov").at == "/home/me/My Show" && on("/home/me/My Show/a.mov").network &&
          on("/home/me/My Shows/a.mov").at == "/", "a share mounted anywhere is known by the system's table");
    check(!on("/home/me/My Show/usb/a.mov").network && on("/srv/clips/a.mov").network && !on("/srv/other.mov").network,
          "the deepest mount wins, and a local disk is not a share");
    check(!deckboy::core::isOnNetworkDrive("https://nas/a.mov") && !deckboy::core::isOnNetworkDrive(""), "an address is not a drive");
  }

  std::puts("who encodes:");
  {
    const Plan p = plan(clip(), goal("play"), machine("h264_amf"));
    check(p.attempts.size() == 2 && p.attempts[0].encoder == "h264_amf" && p.attempts[1].encoder == "libx264",
          "the card first, the CPU if it refuses");
    check(has(joined(p), "format=nv12") && !has(joined(p), "format=yuv420p") && has(joined(p, 1), "format=yuv420p"),
          "each gets its own pixel layout", joined(p));
    check(has(joined(p), "-qp_i") && !has(joined(p), "-crf"), "and its own quality knob", joined(p));
    check(plan(clip(), goal("small"), machine("h264_nvenc")).attempts.size() == 1, "a small file is made on the CPU");
    Settings cpu = goal("play");
    cpu.maker = Maker::Cpu;
    check(plan(clip(), cpu, machine("h264_nvenc")).attempts.front().encoder == "libx264", "CPU means the CPU");
    check(plan(clip(), goal("play"), machine("h264_videotoolbox")).attempts.size() == 3, "Apple's is asked twice, for Intel Macs");
    const std::string va = joined(plan(clip(1920, 1080, "yuv420p10le"), goal("play"), machine("", "hevc_vaapi")));
    check(has(va, "-vaapi_device") && has(va, "format=p010le") && has(va, "hwupload"), "VAAPI gets its device and its upload", va);
    check(has(joined(plan(hdrClip(), goal("play"), machine("", "hevc_nvenc"))), "-profile:v main10"), "10-bit on a card is Main10");
    // The decoder, filter and software output limits have different ffmpeg
    // scopes. A GPU attempt must keep its original command; the CPU fallback
    // and a forced CPU job must both be bounded when they start beside a show.
    Machine twelve = machine("h264_nvenc");
    twelve.logicalCpus = 12;
    check(!has(joined(plan(clip(), goal("play"), twelve), 1), "-threads:v"),
          "with nothing on air the CPU encoder keeps every core");
    twelve.showLive = true;
    const Plan bounded = plan(clip(), goal("play"), twelve);
    const std::string software = joined(bounded, 1);
    const auto inputAt = software.find("-i in.mov");
    const auto decodeAt = software.find("-threads:v 1 ");
    const auto encodeAt = software.find("-threads:v 3 ");
    check(inputAt != std::string::npos && decodeAt < inputAt && encodeAt != std::string::npos &&
              encodeAt > software.find("-c:v libx264 ") && encodeAt > inputAt && has(software, "-filter_threads 1"),
          "CPU fallback caps decoder, filter and encoder in the correct scopes", software);
    check(!has(joined(bounded), "-threads:v") && !has(joined(bounded), "-filter_threads"),
          "hardware encoder is unaffected", joined(bounded));
    const std::string forced = joined(plan(clip(), cpu, twelve));
    check(has(forced, "-c:v libx264 ") && has(forced, "-threads:v 3 ") &&
              forced.find("-threads:v 3 ") > forced.find("-c:v libx264 "),
          "forcing CPU retains the worker budget");
    check(x264WorkerBudget(0) == 1 && x264WorkerBudget(4) == 1 && x264WorkerBudget(8) == 2 &&
              x264WorkerBudget(12) == 3 && x264WorkerBudget(32) == 4,
          "CPU budget reserves cores on small and large desks");
    const Plan old = plan(clip(), format("h264_gpu"));
    check(old.attempts.size() == 1 && old.attempts[0].encoder == "libx264", "h264_gpu with no card still works");
  }

  std::puts("colour:");
  {
    const Plan sdr = plan(hdrClip(), format("h264"));
    check(sdr.toneMapped && !sdr.hdr && has(joined(sdr), "lut3d=file=") && has(joined(sdr), "color_trc=bt709"), "HDR into H.264 becomes SDR", joined(sdr));
    check(!sdr.notes.empty(), "and says so");
    Machine none = machine();
    none.lutFile.clear();
    check(!plan(hdrClip(), format("h264"), none).problem.empty(), "never without the table: that would be the washed-out copy");
    check(has(joined(plan(hdrClip(), format("h265"))), "transfer=smpte2084") && !has(joined(plan(hdrClip(), format("h265"))), "lut3d"), "HDR into H.265 stays HDR");
    check(has(joined(plan(clip(1920, 1080, "rgba"), format("h264"))), "out_color_matrix=bt709"), "RGB gets the HD matrix, not ffmpeg's SD one");
    Settings big = format("h264");
    big.width = 1920;
    big.height = 1080;
    big.shape = Shape::Bars;
    check(has(joined(plan(clip(720, 576), big)), "in_color_matrix=bt601:out_range=limited:out_color_matrix=bt709"), "SD made HD changes matrix",
          joined(plan(clip(720, 576), big)));
    check(!has(joined(plan(clip(), format("h264"))), "scale="), "a clip that needs no change is not touched", joined(plan(clip(), format("h264"))));
    const Plan flat = plan(clip(1920, 1080, "yuva444p10le"), format("h264"));
    check(!flat.alpha && !flat.notes.empty(), "losing transparency is said first");
    check(plan(clip(1920, 1080, "yuv422p10le"), format("prores")).bits == 10, "ten bits stay ten in ProRes");
    check(plan(clip(1920, 1080, "yuv444p12le"), format("ffv1")).filter.find("format=yuv444p12le") != std::string::npos, "lossless keeps the clip's own samples");
  }

  std::puts("shape:");
  {
    auto size = [](const Placed& p) { return std::to_string(p.outW) + "x" + std::to_string(p.outH) + " in " + std::to_string(p.innerW) + "x" + std::to_string(p.innerH); };
    check(size(place(1440, 1080, 1920, 1080, Shape::Fit, false, 2)) == "1440x1080 in 1440x1080", "4:3 into 1080p, fit: no bars, no stretch");
    check(size(place(1440, 1080, 1920, 1080, Shape::Bars, false, 2)) == "1920x1080 in 1440x1080", "with bars");
    check(size(place(1440, 1080, 1920, 1080, Shape::Fill, false, 2)) == "1920x1080 in 1920x1440", "filled and cropped");
    check(size(place(1440, 1080, 1920, 1080, Shape::Stretch, false, 2)) == "1920x1080 in 1920x1080", "stretched");
    check(size(place(1080, 1920, 1280, 720, Shape::Fit, true, 2)) == "720x1280 in 720x1280", "a clip standing up stays standing up");
    check(size(place(640, 360, 1920, 1080, Shape::Fit, true, 2)) == "640x360 in 640x360", "a small one is not blown up");
    check(size(place(853, 481, 0, 0, Shape::Fit, false, 2)) == "854x482 in 854x482" ||
          size(place(853, 481, 0, 0, Shape::Fit, false, 2)) == "854x480 in 854x480", "odd sizes become even", size(place(853, 481, 0, 0, Shape::Fit, false, 2)));
    const Plan hap = plan(clip(1918, 1078), format("hap"));
    check(hap.width % 4 == 0 && hap.height % 4 == 0, "HAP's are multiples of four");
  }

  std::puts("sound and rate:");
  {
    Facts many = clip();
    many.sound = {{"pcm_s24le", 1, 48000, 10.0}, {"pcm_s24le", 1, 48000, 10.0}, {"pcm_s24le", 1, 48000, 10.0}};
    const Plan p = plan(many, goal("play"));
    check(p.soundTracks == 3 && has(joined(p), "-map 0:a ") && has(joined(p), "-c:a:2 aac"), "every sound track comes along", joined(p));
    Facts wide = clip();
    wide.sound = {{"pcm_s24le", 16, 48000, 10.0}};
    const Plan w = plan(wide, goal("play"));
    check(w.extension == "mov" && has(joined(w), "pcm_s24le") && w.channels == std::vector<int> {16}, "16 channels stay 16, uncompressed", joined(w));
    Facts phone = clip(1920, 1080, "yuv420p", 30.0);
    phone.unevenRate = true;
    check(has(joined(plan(phone, goal("play"))), "fps=30"), "a phone's uneven rate is made steady");
    Settings s = goal("play");
    s.fps = 29.97;
    const Plan r = plan(clip(), s);
    check(has(joined(r), "fps=30000/1001") && r.frames == 300, "29.97 is 30000/1001", joined(r));
    check(rateToken(23.976) == "24000/1001" && rateToken(25) == "25" && rateToken(59.94) == "60000/1001", "the broadcast rates are exact");
    Facts odd = clip();
    odd.interlaced = true;
    check(has(joined(plan(odd, goal("play"))), "bwdif") && !has(joined(plan(odd, goal("editor"))), "bwdif"), "interlaced: joined to play, kept for an editor");
  }

  std::puts("a result is refused for:");
  {
    const Plan p = plan(clip(), goal("play"));
    check(checkResult(p, perfect(p)).ok, "nothing, when it is right", checkResult(p, perfect(p)).problem.english());
    auto refused = [&](const char* what, auto change, const Plan& of) {
      Facts f = perfect(of);
      change(f);
      const Check c = checkResult(of, f);
      check(!c.ok && !c.problem.empty(), what);
    };
    refused("being short (a run that died, a damaged clip)", [](Facts& f) { f.seconds = 6.0; f.frames = 150; }, p);
    refused("lost frames", [](Facts& f) { f.frames -= 12; }, p);
    refused("the wrong size", [](Facts& f) { f.width = 1280; }, p);
    refused("the wrong rate", [](Facts& f) { f.fps = 30.0; }, p);
    refused("missing sound", [](Facts& f) { f.sound.clear(); }, p);
    refused("sound that stops early", [](Facts& f) { f.sound[0].seconds = 4.0; }, p);
    refused("a lost channel", [](Facts& f) { f.sound[0].channels = 1; }, p);
    refused("no picture", [](Facts& f) { f.video = false; }, p);
    refused("being unreadable", [](Facts& f) { f.known = false; }, p);
    refused("lost transparency", [](Facts& f) { f.alpha = false; }, plan(clip(1920, 1080, "yuva444p10le"), goal("alpha")));
    refused("lost HDR", [](Facts& f) { f.transfer = "bt709"; }, plan(hdrClip(), goal("play")));
    refused("lost ten bits", [](Facts& f) { f.bits = 8; }, plan(clip(1920, 1080, "yuv422p10le"), goal("editor")));
    check(checkPictures({2, 3, 90, 2, 4}).ok && !checkPictures({2, 60, 70, 60, 3}).ok, "one odd moment is a cut, three are a fault");
  }

  std::puts("why it failed:");
  check(failureReason("av_interleaved_write_frame(): No space left on device\nConversion failed!").english() == "the drive is full", "a full drive");
  check(has(failureReason("[mov,mp4 @ 0x1] moov atom not found\nx: Invalid data found when processing input").english(), "incomplete"), "a clip still copying");
  check(failureReason("[libx264 @ 0x55aa] width not divisible by 2 (853x481)\nConversion failed!").english() == "ffmpeg said: width not divisible by 2 (853x481)", "else ffmpeg's own words",
        failureReason("[libx264 @ 0x55aa] width not divisible by 2 (853x481)\nConversion failed!").english());

  std::puts("names and settings:");
  {
    const std::set<std::string> there {"a.mp4", "a (2).mp4"};
    check(freeName("a", "mp4", [&](const std::string& n) { return there.count(n) > 0; }) == "a (3).mp4", "a name nobody has");
    Settings s = goal("small");
    s.fps = 23.976;
    s.shape = Shape::Fill;
    s.outputDir = "/x;y=z/shows";
    s.maker = Maker::Card;
    s.rate = Rate::Bitrate;
    check(fromText(toText(s)) == s, "settings survive the trip through text", toText(fromText(toText(s))));
    check(fromText("goal=play;future=9;quality=80;shape=round").quality == 80, "a newer Deckboy's line still reads");
    Settings t;
    check(!setByName(t, "size", "12") && !setByName(t, "quality", "101") && !setByName(t, "fps", "abc") && t == Settings {}, "nonsense is refused, not clamped");
    check(filterPath("C:\\it's\\a,b.cube") == "C\\\\:/it\\\\\\'s/a\\,b.cube", "a Windows path in a filter", filterPath("C:\\it's\\a,b.cube"));
  }

  std::puts("the HDR to SDR table:");
  {
    // Against the desk's own converter, through a table read the way lut3d
    // reads it (trilinear here; ffmpeg's tetrahedral is closer).
    for (const auto transfer : {deckboy::core::hdr::Transfer::Pq, deckboy::core::hdr::Transfer::Hlg}) {
      constexpr int kSide = 65;
      deckboy::core::hdr::Source src;
      src.transfer = transfer;
      const deckboy::core::hdr::Converter desk(src);
      double worst = 0.0, sum = 0.0;
      int count = 0;
      for (int y = 64; y <= 940; y += 23) {
        for (const int cb : {380, 512, 600}) {
          for (const int cr : {400, 512, 640}) {
            const double yy = (y - 64) / 876.0, pb = (cb - 512) / 896.0, pr = (cr - 512) / 896.0;
            const double r = yy + 1.4746 * pr, b = yy + 1.8814 * pb, g = (yy - 0.2627 * r - 0.0593 * b) / 0.6780;
            if (std::min({r, g, b}) < 0.0 || std::max({r, g, b}) > 1.0) continue;
            const double at[3] = {r * (kSide - 1), g * (kSide - 1), b * (kSide - 1)};
            double mix[3] = {};
            for (int corner = 0; corner < 8; ++corner) {
              double weight = 1.0, p[3];
              for (int axis = 0; axis < 3; ++axis) {
                const double low = std::min(std::floor(at[axis]), kSide - 2.0), part = at[axis] - low;
                const bool high = ((corner >> axis) & 1) != 0;
                weight *= high ? part : 1.0 - part;
                p[axis] = (low + (high ? 1.0 : 0.0)) / (kSide - 1);
              }
              const auto v = hdrSignalToSdr(p[0], p[1], p[2], transfer);
              for (std::size_t i = 0; i < 3; ++i) mix[i] += weight * v[i];
            }
            std::uint8_t rgba[4];
            const auto up = [](int v) { return static_cast<std::uint16_t>(std::lround(v * 65535.0 / 1023.0)); };
            desk.pixel(up(y), up(cb), up(cr), rgba);
            for (int i = 0; i < 3; ++i) {
              const double off = std::abs(mix[i] * 255.0 - rgba[i]);
              worst = std::max(worst, off);
              sum += off;
              ++count;
            }
          }
        }
      }
      std::printf("    %s: %d values, mean %.2f, worst %.2f of 255\n", transfer == deckboy::core::hdr::Transfer::Pq ? "PQ " : "HLG", count, sum / count, worst);
      // The strays are one dark channel beside two bright ones, at the edge of
      // what BT.709 can show: 9 of 255 there is not visible. The mean is.
      check(count > 300 && sum / count < 0.6 && worst < 12.0, "it is the picture Deckboy already shows");
    }
  }
  std::printf("%s\n", fails ? "media encode: FAILED" : "media encode: all pass");
  return fails ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) {
  const std::string mode = argc > 1 ? argv[1] : "";
  if (mode == "--cube" && argc == 4) {
    std::ofstream out(argv[3], std::ios::binary);
    out << hdrCube(std::string(argv[2]) == "hlg" ? deckboy::core::hdr::Transfer::Hlg : deckboy::core::hdr::Transfer::Pq);
    return out ? 0 : 1;
  }
  if (mode == "--plan" && argc == 7) {
    Machine m;
    m.logicalCpus = std::thread::hardware_concurrency();
    m.lutFile = argv[6];
    const Plan p = planEncode(factsFromProbe(read(argv[2])), fromText(argv[3]), m, argv[4], argv[5]);
    if (!p.problem.empty()) {
      std::fprintf(stderr, "%s\n", p.problem.english().c_str());
      return 2;
    }
    std::printf("ext=%s\nfilter=%s\ndecoder=%s\nseconds=%.3f\n\n", p.extension.c_str(), p.filter.c_str(),
                decoderFor(factsFromProbe(read(argv[2]))).c_str(), p.seconds);
    for (const auto& a : p.attempts) {
      for (const auto& arg : a.args) std::printf("%s\n", arg.c_str());
      std::printf("\n");
    }
    return 0;
  }
  if (mode == "--verify" && argc == 6) {
    Machine m;
    m.lutFile = argv[4];
    const Plan p = planEncode(factsFromProbe(read(argv[2])), fromText(argv[3]), m, "in", "out");
    const Facts made = factsFromProbe(read(argv[5]));
    const Check c = checkResult(p, made);
    std::printf("%s\n", c.ok ? made.rgb() ? "ok" : ("ok " + readMatrix(made)).c_str() : c.problem.english().c_str());
    return c.ok ? 0 : 1;
  }
  return checks();
}
