// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#include "platform/system_voice.hpp"
#include "platform/system_voice_detail.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <sapi.h>
#include <sperror.h>
#include <wrl/client.h>
#elif !defined(__APPLE__)
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sstream>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace deckboy::platform {
namespace system_voice_detail {
bool resample(const std::vector<float>& input, double sourceRate, int rate,
              std::vector<float>& output, std::string& why) {
  if (input.empty() || !std::isfinite(sourceRate) || sourceRate <= 0) {
    why = "the voice returned no audio"; return false;
  }
  if (rate <= 0 || rate > 384000) { why = "invalid speech sample rate"; return false; }
  const double count = std::round(static_cast<double>(input.size()) * rate / sourceRate);
  if (count < 1 || count > 384000.0 * 60) {
    why = "speech audio is too long or too short"; return false;
  }
  for (float v : input) {
    if (!std::isfinite(v)) {
      why = "the voice returned invalid audio"; return false;
    }
  }
  // Float voices (macOS) may overshoot full scale a little: held, not refused.
  std::vector<float> result(static_cast<size_t>(count));
  for (size_t i = 0; i < result.size(); ++i) {
    const double position = static_cast<double>(i) * sourceRate / rate;
    const size_t a = std::min(static_cast<size_t>(position), input.size() - 1);
    const size_t b = std::min(a + 1, input.size() - 1);
    const float fraction = static_cast<float>(position - static_cast<double>(a));
    result[i] = std::clamp(input[a] + (input[b] - input[a]) * fraction, -1.0f, 1.0f);
  }
  output = std::move(result);
  why.clear();
  return true;
}
bool validRequest(const std::string& id, const std::string& text, int rate,
                  std::vector<float>& samples, std::string& why) {
  samples.clear(); why.clear();
  if (rate <= 0 || rate > 384000) why = "invalid speech sample rate";
  else if (id.empty() || id.find('\0') != std::string::npos) why = "that voice is not on this computer";
  else if (text.empty() || text.size() > 4096 || text.find('\0') != std::string::npos)
    why = "speech text is empty or too long";
  return why.empty();
}
} // namespace system_voice_detail

#ifdef _WIN32
namespace {
using Microsoft::WRL::ComPtr;
struct ComScope {
  HRESULT status = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  ~ComScope() { if (SUCCEEDED(status)) CoUninitialize(); }
  bool ready() const { return SUCCEEDED(status) || status == RPC_E_CHANGED_MODE; }
};
std::wstring wide(const std::string& s) {
  const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()), nullptr, 0);
  if (!count) return {};
  std::wstring result(static_cast<size_t>(count), L'\0');
  MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()), result.data(), count);
  return result;
}
std::string utf8(const wchar_t* s) {
  if (!s || !*s) return {};
  const int length = static_cast<int>(wcslen(s));
  const int count = WideCharToMultiByte(CP_UTF8, 0, s, length, nullptr, 0, nullptr, nullptr);
  std::string result(static_cast<size_t>(count), '\0');
  WideCharToMultiByte(CP_UTF8, 0, s, length, result.data(), count, nullptr, nullptr);
  return result;
}
// SAPI converts to any of the standard PCM rates itself, so the speech is
// asked for at the rate the desk wants: no second resampling here.
DWORD sapiRate(int rate) {
  for (DWORD standard : {8000u, 11025u, 12000u, 16000u, 22050u, 24000u, 32000u, 44100u, 48000u}) {
    if (static_cast<DWORD>(rate) == standard) return standard;
  }
  return 22050;
}
bool speakToMemory(ISpObjectToken* token, const std::wstring& text, DWORD sampleRate,
                   std::vector<float>& mono, std::string& why) {
  ComPtr<ISpVoice> voice;
  ComPtr<IStream> memory;
  ComPtr<ISpStream> stream;
  if (FAILED(CoCreateInstance(CLSID_SpVoice, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&voice))) ||
      FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &memory)) ||
      FAILED(CoCreateInstance(CLSID_SpStream, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&stream)))) {
    why = "could not create the speech renderer"; return false;
  }
  WAVEFORMATEX format{};
  format.wFormatTag = WAVE_FORMAT_PCM;
  format.nChannels = 1; format.nSamplesPerSec = sampleRate; format.wBitsPerSample = 16;
  format.nBlockAlign = 2; format.nAvgBytesPerSec = sampleRate * 2;
  // Never call Speak unless an explicit memory output has been installed.
  if (FAILED(stream->SetBaseStream(memory.Get(), SPDFID_WaveFormatEx, &format)) ||
      FAILED(voice->SetOutput(stream.Get(), FALSE))) {
    why = "could not capture speech audio"; return false;
  }
  if (FAILED(voice->SetVoice(token))) { why = "that voice is not on this computer"; return false; }
  const HRESULT spoken = voice->Speak(text.c_str(), SPF_ASYNC | SPF_IS_NOT_XML, nullptr);
  if (FAILED(spoken)) {
    why = spoken == SPERR_INVALID_REGISTRY_KEY
        ? "the speech engine could not open its registry settings"
        : "the voice could not render speech";
    return false;
  }
  const HRESULT waited = voice->WaitUntilDone(30000);
  if (waited != S_OK) {
    voice->Speak(nullptr, SPF_ASYNC | SPF_PURGEBEFORESPEAK, nullptr);
    why = "speech rendering timed out"; return false;
  }
  STATSTG stat{};
  if (FAILED(memory->Stat(&stat, STATFLAG_NONAME)) || stat.cbSize.QuadPart == 0 ||
      stat.cbSize.QuadPart > static_cast<ULONGLONG>(sampleRate) * 2 * 60 || stat.cbSize.QuadPart % 2 != 0) {
    why = "the voice returned invalid audio"; return false;
  }
  LARGE_INTEGER start{};
  if (FAILED(memory->Seek(start, STREAM_SEEK_SET, nullptr))) {
    why = "could not read speech audio"; return false;
  }
  std::vector<int16_t> pcm(static_cast<size_t>(stat.cbSize.QuadPart / 2));
  ULONG read = 0;
  const ULONG bytes = static_cast<ULONG>(stat.cbSize.QuadPart);
  if (FAILED(memory->Read(pcm.data(), bytes, &read)) || read != bytes) {
    why = "could not read speech audio"; return false;
  }
  mono.resize(pcm.size());
  std::transform(pcm.begin(), pcm.end(), mono.begin(), [](int16_t v) { return v / 32768.0f; });
  return true;
}
void enumerate(const wchar_t* categoryId, bool probe, std::vector<SystemVoice>& result) {
  ComPtr<ISpObjectTokenCategory> category;
  ComPtr<IEnumSpObjectTokens> tokens;
  if (FAILED(CoCreateInstance(CLSID_SpObjectTokenCategory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&category))) ||
      FAILED(category->SetId(categoryId, FALSE)) || FAILED(category->EnumTokens(nullptr, nullptr, &tokens))) return;
  ComPtr<ISpObjectToken> token;
  while (tokens->Next(1, token.ReleaseAndGetAddressOf(), nullptr) == S_OK) {
    wchar_t* value = nullptr;
    if (FAILED(token->GetId(&value))) continue;
    SystemVoice item; item.id = utf8(value); CoTaskMemFree(value);
    if (std::any_of(result.begin(), result.end(), [&](const SystemVoice& v) { return v.id == item.id; })) continue;
    if (probe) {
      std::vector<float> audio; std::string why;
      if (!speakToMemory(token.Get(), L"3", 22050, audio, why) ||
          std::none_of(audio.begin(), audio.end(), [](float v) { return std::abs(v) > 0.0001f; })) continue;
    }
    value = nullptr;
    if (SUCCEEDED(token->GetStringValue(nullptr, &value))) { item.name = utf8(value); CoTaskMemFree(value); }
    if (item.name.empty()) item.name = item.id;
    ComPtr<ISpDataKey> attributes;
    if (SUCCEEDED(token->OpenKey(L"Attributes", &attributes))) {
      value = nullptr;
      if (SUCCEEDED(attributes->GetStringValue(L"Language", &value))) {
        const auto language = static_cast<LCID>(wcstoul(value, nullptr, 16));
        wchar_t locale[LOCALE_NAME_MAX_LENGTH]{};
        if (LCIDToLocaleName(language, locale, LOCALE_NAME_MAX_LENGTH, 0)) item.language = utf8(locale);
        CoTaskMemFree(value);
      }
    }
    result.push_back(std::move(item));
  }
}
} // namespace
std::vector<SystemVoice> systemVoices() {
  ComScope com;
  std::vector<SystemVoice> result;
  if (!com.ready()) return result;
  enumerate(SPCAT_VOICES, false, result);
  enumerate(L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech_OneCore\\Voices", true, result);
  return result;
}
bool renderSystemVoice(const std::string& id, const std::string& text, int rate,
                       std::vector<float>& samples, std::string& why) {
  if (!system_voice_detail::validRequest(id, text, rate, samples, why)) return false;
  ComScope com;
  if (!com.ready()) { why = "could not initialise speech"; return false; }
  const auto tokenId = wide(id), speech = wide(text);
  if (tokenId.empty() || speech.empty()) { why = "speech text or voice id is not valid utf-8"; return false; }
  ComPtr<ISpObjectToken> token;
  if (FAILED(CoCreateInstance(CLSID_SpObjectToken, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&token))) ||
      FAILED(token->SetId(nullptr, tokenId.c_str(), FALSE))) {
    why = "that voice is not on this computer"; return false;
  }
  std::vector<float> mono;
  const DWORD captured = sapiRate(rate);
  return speakToMemory(token.Get(), speech, captured, mono, why) &&
         system_voice_detail::resample(mono, captured, rate, samples, why);
}
#elif !defined(__APPLE__)
namespace {
std::string speechProgram() {
  const char* path = std::getenv("PATH");
  if (!path) return {};
  for (const char* name : {"espeak-ng", "espeak"}) {
    std::istringstream entries(path); std::string entry;
    while (std::getline(entries, entry, ':')) {
      const std::string candidate = (entry.empty() ? "." : entry) + "/" + name;
      if (access(candidate.c_str(), X_OK) == 0) return candidate;
    }
  }
  return {};
}
// Only argv is passed to the child. Limit both runtime and captured bytes.
bool capture(const std::string& program, const std::vector<std::string>& args,
             std::vector<unsigned char>& output, std::string& why) {
  int pipefd[2];
  if (pipe2(pipefd, O_CLOEXEC) != 0) { why = "could not capture speech audio"; return false; }
  posix_spawn_file_actions_t actions;
  if (posix_spawn_file_actions_init(&actions) != 0) {
    close(pipefd[0]); close(pipefd[1]); why = "could not start speech"; return false;
  }
  int error = posix_spawn_file_actions_adddup2(&actions, pipefd[1], STDOUT_FILENO);
  error |= posix_spawn_file_actions_addclose(&actions, pipefd[0]);
  error |= posix_spawn_file_actions_addclose(&actions, pipefd[1]);
  error |= posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
  error |= posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
  std::vector<char*> argv{const_cast<char*>(program.c_str())};
  for (const auto& arg : args) argv.push_back(const_cast<char*>(arg.c_str()));
  argv.push_back(nullptr);
  pid_t pid = -1;
  if (!error) error = posix_spawn(&pid, program.c_str(), &actions, nullptr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&actions);
  close(pipefd[1]);
  if (error) { close(pipefd[0]); why = "could not start speech"; return false; }
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
  bool ok = true, eof = false, exited = false;
  int status = 0;
  while (!eof || !exited) {
    if (std::chrono::steady_clock::now() >= deadline) { why = "speech rendering timed out"; ok = false; break; }
    if (!eof) {
      pollfd fd{pipefd[0], POLLIN, 0};
      const int polled = poll(&fd, 1, 50);
      if (polled < 0 && errno != EINTR) { ok = false; break; }
      if (polled > 0) {
        unsigned char buffer[8192];
        const ssize_t count = read(pipefd[0], buffer, sizeof(buffer));
        if (count == 0) eof = true;
        else if (count > 0) {
          if (output.size() + static_cast<size_t>(count) > 32 * 1024 * 1024) { ok = false; break; }
          output.insert(output.end(), buffer, buffer + count);
        } else if (errno != EINTR) { ok = false; break; }
      }
    } else { poll(nullptr, 0, 10); }
    if (!exited) {
      const pid_t waited = waitpid(pid, &status, WNOHANG);
      if (waited == pid) exited = true;
      else if (waited < 0 && errno != EINTR) { ok = false; break; }
    }
  }
  close(pipefd[0]);
  if (!exited) { kill(pid, SIGKILL); while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {} }
  if (!ok || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
    if (why.empty()) why = "the voice could not render speech";
    return false;
  }
  return true;
}
std::vector<SystemVoice> listVoices(const std::string& program) {
  std::vector<unsigned char> bytes; std::string why;
  if (!capture(program, {"--voices"}, bytes, why)) return {};
  std::istringstream lines(std::string(bytes.begin(), bytes.end()));
  std::string line;
  std::vector<SystemVoice> result;
  while (std::getline(lines, line)) {
    std::istringstream fields(line);
    int priority; std::string language, gender, name, file;
    if (!(fields >> priority >> language >> gender >> name >> file)) continue;
    // The File column is the unambiguous -v selector (language files may
    // share a display name). espeak-ng prefixes it with its family folder.
    result.push_back({file, name, language});
  }
  return result;
}
uint16_t u16(const unsigned char* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t u32(const unsigned char* p) {
  return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
bool decodeWav(const std::vector<unsigned char>& wav, std::vector<float>& mono,
               double& rate, std::string& why) {
  auto fail = [&]() { why = "the voice returned an unsupported wav"; return false; };
  if (wav.size() < 12 || std::memcmp(wav.data(), "RIFF", 4) || std::memcmp(wav.data() + 8, "WAVE", 4)) return fail();
  uint16_t channels = 0, align = 0;
  const unsigned char* data = nullptr; size_t size = 0;
  for (size_t pos = 12; pos + 8 <= wav.size();) {
    const auto* chunk = wav.data() + pos;
    const size_t length = u32(chunk + 4);
    pos += 8;
    if (!std::memcmp(chunk, "data", 4)) {
      // espeak --stdout uses a placeholder data length because it cannot
      // seek back on a pipe. EOF supplies the actual size in that case.
      data = wav.data() + pos; size = std::min(length, wav.size() - pos); break;
    }
    if (length > wav.size() - pos) return fail();
    if (!std::memcmp(chunk, "fmt ", 4)) {
      if (length < 16 || u16(wav.data() + pos) != 1 || u16(wav.data() + pos + 14) != 16) return fail();
      channels = u16(wav.data() + pos + 2); rate = u32(wav.data() + pos + 4);
      align = u16(wav.data() + pos + 12);
    }
    pos += length + (length & 1);
  }
  if (!data || !channels || channels > 32 || align != channels * 2 || !size || size % align || rate <= 0) return fail();
  mono.resize(size / align);
  for (size_t frame = 0; frame < mono.size(); ++frame) {
    double sum = 0;
    for (unsigned channel = 0; channel < channels; ++channel) {
      const uint16_t bits = u16(data + frame * align + channel * 2);
      sum += (bits < 32768 ? static_cast<int>(bits) : static_cast<int>(bits) - 65536) / 32768.0;
    }
    mono[frame] = static_cast<float>(sum / channels);
  }
  return true;
}
} // namespace
std::vector<SystemVoice> systemVoices() {
  const auto program = speechProgram();
  return program.empty() ? std::vector<SystemVoice>{} : listVoices(program);
}
bool renderSystemVoice(const std::string& id, const std::string& text, int rate,
                       std::vector<float>& samples, std::string& why) {
  if (!system_voice_detail::validRequest(id, text, rate, samples, why)) return false;
  const auto program = speechProgram();
  if (program.empty()) { why = "no speech program is installed"; return false; }
  const auto voices = listVoices(program);
  if (std::none_of(voices.begin(), voices.end(), [&](const SystemVoice& v) { return v.id == id; })) {
    why = "that voice is not on this computer"; return false;
  }
  std::vector<unsigned char> bytes;
  // -- also prevents text beginning with '-' becoming an espeak option.
  if (!capture(program, {"-v", id, "--stdout", "--", text}, bytes, why)) return false;
  std::vector<float> mono; double sourceRate = 0;
  return decodeWav(bytes, mono, sourceRate, why) &&
         system_voice_detail::resample(mono, sourceRate, rate, samples, why);
}
#endif
} // namespace deckboy::platform
