"""Regression for the actual VST3 destructor's lifecycle ordering.

Compiles the production destructor with protocol-checking mock interfaces.
This isolates the teardown order without claiming vendor plugin compatibility.
Run with the path to native/platform/audio_plugin_vst3.inc, or from repo root.
"""
import pathlib
import subprocess
import sys
import tempfile

src = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else 'native/platform/audio_plugin_vst3.inc').read_text(encoding='utf-8')
a = src.index('~Vst3Instance() override {')
b = src.index('// The class id arrives', a)
body = src[a:b].strip()
cpp = r'''
#include <cstddef>
#include <iostream>
#include <string>
#include <vector>
std::vector<std::string> errors;
void need(bool yes, const char* what) { if (!yes) errors.emplace_back(what); }
struct Mock {
  int refs = 0, terms = 0;
  bool initialized = true, active = false, processing = false, connected = false, handler = false;
  void setProcessing(bool on) { need(initialized && active, "processing needs active component"); processing = on; }
  void setActive(bool on) { need(initialized && !processing, "deactivate before processing stopped"); active = on; }
  void disconnect(Mock* other) { need(initialized && other->initialized && connected && !active, "disconnect must precede termination"); connected = false; }
  void release() { need(refs > 0, "over-release"); --refs; }
  void setComponentHandler(std::nullptr_t) { need(initialized, "handler cleared after termination"); handler = false; }
  void terminate() { need(initialized && !connected && !handler && !active && !processing, "terminate while attached or already terminated"); initialized = false; ++terms; }
};
struct Base { virtual ~Base() = default; };
struct Vst3Instance : Base {
  Mock *processor_ = nullptr, *component_ = nullptr, *controller_ = nullptr;
  Mock *componentPoint_ = nullptr, *controllerPoint_ = nullptr;
  bool ownsController_ = false;
''' + body + r'''
};
int main() {
  Mock audio, editor;
  audio.refs = 3; audio.active = audio.processing = audio.connected = true;
  editor.refs = 2; editor.connected = editor.handler = true;
  { Vst3Instance v; v.processor_ = v.component_ = v.componentPoint_ = &audio;
    v.controller_ = v.controllerPoint_ = &editor; v.ownsController_ = true; }
  need(audio.refs == 0 && audio.terms == 1 && editor.refs == 0 && editor.terms == 1, "split ownership");
  Mock single; single.refs = 3; single.active = single.processing = single.handler = true;
  { Vst3Instance v; v.processor_ = v.component_ = v.controller_ = &single; }
  need(single.refs == 0 && single.terms == 1, "single ownership");
  Mock plain; plain.refs = 2; plain.active = plain.processing = true;
  { Vst3Instance v; v.processor_ = v.component_ = &plain; }
  need(plain.refs == 0 && plain.terms == 1, "headless ownership");
  for (const auto& e : errors) std::cerr << e << '\n';
  if (!errors.empty()) return 1;
  std::cout << "split, single, headless VST3 teardown passed\n";
}
'''
with tempfile.TemporaryDirectory() as temp:
    c = pathlib.Path(temp) / 'test.cpp'
    c.write_text(cpp, encoding='utf-8')
    exe = pathlib.Path(temp) / 'test'
    subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', str(c), '-o', str(exe)], check=True)
    sys.exit(subprocess.run([str(exe)]).returncode)
