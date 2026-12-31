// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// Reading a picture that two Direct3D 11 devices share (libav_decoder.cpp,
// SharedPictures): held for as long as the commands that read it are given.
// The decoder never holds a picture it has handed out, so this does not wait.
// A texture that is not shared needs no key and is always readable.
#pragma once
#ifdef _WIN32
#include <d3d11.h>
#include <dxgi.h>
// Windows' own headers call a char "small", and pictures here have small ones.
#ifdef small
#undef small
#endif

namespace deckboy {

class SharedPictureRead {
 public:
  explicit SharedPictureRead(ID3D11Texture2D* texture) {
    if (!texture || FAILED(texture->QueryInterface(__uuidof(IDXGIKeyedMutex), reinterpret_cast<void**>(&key_))) || !key_) {
      key_ = nullptr;
      ok_ = texture != nullptr;
      return;
    }
    ok_ = key_->AcquireSync(0, 8) == S_OK;   // a timeout is a success code of its own
  }
  ~SharedPictureRead() {
    if (key_) {
      if (ok_) key_->ReleaseSync(0);
      key_->Release();
    }
  }
  SharedPictureRead(const SharedPictureRead&) = delete;
  SharedPictureRead& operator=(const SharedPictureRead&) = delete;
  explicit operator bool() const { return ok_; }

 private:
  IDXGIKeyedMutex* key_ = nullptr;
  bool ok_ = false;
};

} // namespace deckboy
#endif
