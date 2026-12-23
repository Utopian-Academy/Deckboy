  // ── HTTPS FOR THE WEB MONITOR AND THE PHONE REMOTE ──────────────────────
  //
  // With Encryption on (Settings > Network > Web Monitor), the same pages and
  // phone control are served on a second port over HTTPS, and a phone or
  // browser on the network that asks for them over plain HTTP is sent there.
  // This computer itself can still use plain HTTP (a browser source in OBS on
  // the same machine, say): nothing it sends crosses the network.
  //
  // core/web_tls.hpp does the encryption. Each HTTPS connection is decrypted
  // on a thread of its own and handed to handleWebMonitorClient over a
  // connected pair of local sockets, so every page, stream and command is the
  // same code over HTTP and HTTPS. What that code asks of a socket -- who is
  // on the other end, which address and port they reached, whether it was
  // encrypted -- is answered by webPeerAddress, webLocalAddress and
  // webConnectionIsHttps, which know the real answers for a handed-over
  // connection. A phone on the network is never taken for this computer.
  //
  // The certificate is the desk's own, made on first use and kept in the
  // desk's state folder (never in the show file), and made again when this
  // computer's address is one it does not name. Or the operator gives one
  // (WEBMONITOR HTTPS CERT <cert.pem> <key.pem>), such as `tailscale cert`
  // makes for the tailnet name, which phones then trust with no warning.

  struct WebConnectionInfo {
    sockaddr_in peer {};
    sockaddr_in local {};
  };
  std::mutex webHttpsMutex_;
  std::map<SocketHandle, WebConnectionInfo> webHttpsConnections_;   // inner socket -> the real ends
  deckboy::webtls::Server webHttpsServer_;
  SocketHandle webHttpsListen_ = kInvalidSocket;
  SocketHandle webHttpsTailnetListen_ = kInvalidSocket;
  std::atomic<bool> webHttpsLive_ {false};  // the HTTPS port is open (read by the page threads)
  std::atomic<int> webHttpsLivePort_ {0};
  std::string webHttpsState_ = "off";       // for Settings and WEBMONITOR HTTPS
  std::string webHttpsFingerprint_;
  bool webHttpsOwnCertificate_ = true;      // made by this desk (false: given by the operator)

  dbfs::path webHttpsCertPath() const { return Paths::stateDir() / "web-https-cert.pem"; }
  dbfs::path webHttpsKeyPath() const { return Paths::stateDir() / "web-https-key.pem"; }
  dbfs::path webHttpsGivenMarker() const { return Paths::stateDir() / "web-https-given.txt"; }

  // Serving HTTPS now (on, built with it, and the listener up).
  bool webHttpsServing() const { return webHttpsLive_.load(); }

  bool webPeerAddress(SocketHandle s, sockaddr_in& out) {
    {
      std::lock_guard<std::mutex> lock(webHttpsMutex_);
      if (const auto it = webHttpsConnections_.find(s); it != webHttpsConnections_.end()) {
        out = it->second.peer;
        return true;
      }
    }
    socklen_t size = sizeof(out);
    return getpeername(s, reinterpret_cast<sockaddr*>(&out), &size) == 0;
  }

  bool webLocalAddress(SocketHandle s, sockaddr_in& out) {
    {
      std::lock_guard<std::mutex> lock(webHttpsMutex_);
      if (const auto it = webHttpsConnections_.find(s); it != webHttpsConnections_.end()) {
        out = it->second.local;
        return true;
      }
    }
    socklen_t size = sizeof(out);
    return getsockname(s, reinterpret_cast<sockaddr*>(&out), &size) == 0;
  }

  bool webConnectionIsHttps(SocketHandle s) {
    std::lock_guard<std::mutex> lock(webHttpsMutex_);
    return webHttpsConnections_.count(s) != 0;
  }

  std::string webScheme() const { return webHttpsServing() ? "https://" : "http://"; }
  int webPublicPort() const { return webHttpsServing() ? webHttpsLivePort_.load() : project_.webMonitorPort; }

  // Loads the certificate, making the desk's own when there is none or this
  // computer's address is one it does not name. Called before the listener
  // opens, on the main thread.
  bool prepareWebHttpsCertificate(const std::vector<std::string>& addresses) {
    std::error_code ec;
    webHttpsOwnCertificate_ = !dbfs::exists(webHttpsGivenMarker(), ec);
    auto readAll = [](const dbfs::path& p) {
      std::ifstream in(p, std::ios::binary);
      return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    };
    deckboy::webtls::Credentials credentials {readAll(webHttpsCertPath()), readAll(webHttpsKeyPath())};
    bool fresh = credentials.certPem.empty() || credentials.keyPem.empty();
    if (!fresh && webHttpsOwnCertificate_) {
      for (const auto& address : addresses) {
        if (!address.empty() && !deckboy::webtls::covers(credentials.certPem, address)) fresh = true;
      }
    }
    std::string error;
    if (fresh) {
      if (!webHttpsOwnCertificate_) {
        webHttpsState_ = "the certificate you gave is missing: WEBMONITOR HTTPS CERT again, or OWN";
        return false;
      }
      char host[256] {};
      std::string name = gethostname(host, sizeof(host) - 1) == 0 ? toLower(host) : std::string();
      if (name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") != std::string::npos) name.clear();
      std::vector<std::string> names {"localhost"};
      if (!name.empty()) names.insert(names.begin(), name + ".local");
      std::vector<std::string> ips {"127.0.0.1"};
      for (const auto& address : addresses) {
        if (!address.empty() && address != "127.0.0.1") ips.push_back(address);
      }
      if (!deckboy::webtls::makeSelfSigned(names, ips, credentials, error)) {
        webHttpsState_ = error;
        return false;
      }
      // The key is this desk's alone, as the paired phones' keys are.
      deckboy::core::replaceFileAtomically(webHttpsKeyPath(), credentials.keyPem, 1, true);
      deckboy::core::replaceFileAtomically(webHttpsCertPath(), credentials.certPem, 1, false);
    }
    if (!webHttpsServer_.load(credentials, error)) {
      webHttpsState_ = error;
      return false;
    }
    webHttpsFingerprint_ = deckboy::webtls::fingerprint(credentials.certPem);
    return true;
  }

  // Opens the HTTPS port beside the HTTP one, on the same addresses.
  void openWebHttps(bool lan, const std::string& lanAddress) {
    closeWebHttps();
    if (!project_.webHttpsEnabled) {
      webHttpsState_ = "off";
      return;
    }
    if (!deckboy::webtls::available()) {
      webHttpsState_ = "this build has no HTTPS";
      return;
    }
    if (!prepareWebHttpsCertificate({lanAddress, webRemoteTailnetAddress_})) return;
    webHttpsListen_ = createBoundSocket(SOCK_STREAM, project_.webHttpsPort, true, !lan, lanAddress);
    if (webHttpsListen_ == kInvalidSocket) {
      webHttpsState_ = "port " + std::to_string(project_.webHttpsPort) + " is busy";
      return;
    }
    if (!webRemoteTailnetAddress_.empty()) {
      webHttpsTailnetListen_ = createBoundSocket(SOCK_STREAM, project_.webHttpsPort, true, false,
                                                 webRemoteTailnetAddress_);
    }
    webHttpsLivePort_.store(project_.webHttpsPort);
    webHttpsLive_.store(true);
    webHttpsState_ = "on";
  }

  // After the threads that use it have stopped (stopWebMonitor).
  void closeWebHttps() {
    webHttpsLive_.store(false);
    if (webHttpsListen_ != kInvalidSocket) closeSocket(webHttpsListen_);
    if (webHttpsTailnetListen_ != kInvalidSocket) closeSocket(webHttpsTailnetListen_);
    webHttpsListen_ = kInvalidSocket;
    webHttpsTailnetListen_ = kInvalidSocket;
  }

  // Two connected sockets on this computer: the HTTP server reads one, the
  // HTTPS relay the other.
  static bool makeWebSocketPair(SocketHandle& a, SocketHandle& b) {
#ifdef _WIN32
    SocketHandle listener = createBoundSocket(SOCK_STREAM, 0, true, true, {});
    if (listener == kInvalidSocket) return false;
    sockaddr_in at {};
    socklen_t size = sizeof(at);
    getsockname(listener, reinterpret_cast<sockaddr*>(&at), &size);
    a = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    bool ok = a != kInvalidSocket && connect(a, reinterpret_cast<sockaddr*>(&at), sizeof(at)) == 0;
    b = ok ? accept(listener, nullptr, nullptr) : kInvalidSocket;
    closeSocket(listener);
    if (b == kInvalidSocket) {
      if (a != kInvalidSocket) closeSocket(a);
      return false;
    }
    // Make sure b is the other end of a, not another program that found the port.
    sockaddr_in aLocal {}, bPeer {};
    socklen_t aSize = sizeof(aLocal), bSize = sizeof(bPeer);
    getsockname(a, reinterpret_cast<sockaddr*>(&aLocal), &aSize);
    getpeername(b, reinterpret_cast<sockaddr*>(&bPeer), &bSize);
    if (aLocal.sin_port != bPeer.sin_port) {
      closeSocket(a);
      closeSocket(b);
      return false;
    }
    return true;
#else
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, pair) != 0) return false;
    a = pair[0];
    b = pair[1];
    setCloseOnExec(a);
    setCloseOnExec(b);
#ifdef SO_NOSIGPIPE
    int on = 1;
    setsockopt(a, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
    setsockopt(b, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
#endif
    return true;
#endif
  }

  // An accepted HTTPS connection: decrypt it on this thread, and serve what
  // it carries with the HTTP server on another.
  void serveWebHttpsClient(SocketHandle client) {
    sockaddr_in peer {}, local {};
    socklen_t peerSize = sizeof(peer), localSize = sizeof(local);
    getpeername(client, reinterpret_cast<sockaddr*>(&peer), &peerSize);
    getsockname(client, reinterpret_cast<sockaddr*>(&local), &localSize);
    // Plain HTTP sent to the HTTPS port (an address typed without https://):
    // answer in plain HTTP, with where to go.
    {
      fd_set readFds;
      FD_ZERO(&readFds);
      watchFd(client, &readFds);
      timeval tv {5, 0};
      if (select(selectNfds(client), &readFds, nullptr, nullptr, &tv) <= 0) return;
      char first = 0;
      if (recv(client, &first, 1, MSG_PEEK) != 1) return;
      if (first != 0x16) {   // not a TLS handshake
        const std::string where = "https://" + socketAddressToString(local) + ":" + std::to_string(ntohs(local.sin_port)) + "/";
        const std::string reply = "HTTP/1.1 301 Moved Permanently\r\nLocation: " + where +
                                  "\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
        webMonitorSendAll(client, reply.data(), reply.size());
        // Read what it sent before closing, or the close resets the
        // connection and the browser never sees where to go.
#ifdef _WIN32
        ::shutdown(client, SD_SEND);
#else
        ::shutdown(client, SHUT_WR);
#endif
        char drain[2048];
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(250);
        while (std::chrono::steady_clock::now() < until) {
          fd_set waitFds;
          FD_ZERO(&waitFds);
          watchFd(client, &waitFds);
          timeval wait {0, 25000};
          if (select(selectNfds(client), &waitFds, nullptr, nullptr, &wait) <= 0) continue;
          if (recv(client, drain, sizeof(drain), 0) <= 0) break;
        }
        return;
      }
    }
    SocketHandle inner = kInvalidSocket, outer = kInvalidSocket;
    if (!makeWebSocketPair(inner, outer)) return;
#ifdef _WIN32
    DWORD sendTimeoutMs = 5000;
    setsockopt(inner, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&sendTimeoutMs), sizeof(sendTimeoutMs));
#else
    timeval sendTimeout {5, 0};
    setsockopt(inner, SOL_SOCKET, SO_SNDTIMEO, &sendTimeout, sizeof(sendTimeout));
#endif
    {
      std::lock_guard<std::mutex> lock(webHttpsMutex_);
      webHttpsConnections_[inner] = WebConnectionInfo {peer, local};
    }
    std::thread pages([this, inner]() {
      handleWebMonitorClient(inner);
      {
        std::lock_guard<std::mutex> lock(webHttpsMutex_);
        webHttpsConnections_.erase(inner);
      }
      closeSocket(inner);
    });
    std::string error;
    // A live picture can go quiet for a while between frames; a page cannot.
    webHttpsServer_.relay(static_cast<std::intptr_t>(client), static_cast<std::intptr_t>(outer), webMonitorStop_,
                          120000, error);
#ifdef _WIN32
    ::shutdown(outer, SD_BOTH);
#else
    ::shutdown(outer, SHUT_RDWR);
#endif
    pages.join();
    closeSocket(outer);
  }

  // A browser on the network asking over plain HTTP while HTTPS is on: sent
  // to the same page over HTTPS. True when it was (the request is answered).
  bool webRedirectToHttps(SocketHandle client, const std::string& method, const std::string& path) {
    if (!webHttpsServing() || webConnectionIsHttps(client)) return false;
    sockaddr_in peer {}, local {};
    if (!webPeerAddress(client, peer) || !webLocalAddress(client, local)) return false;
    // This computer may stay on plain HTTP: nothing it sends crosses the network.
    if ((ntohl(peer.sin_addr.s_addr) >> 24) == 127 || peer.sin_addr.s_addr == local.sin_addr.s_addr) return false;
    if (method == "GET" || method == "HEAD") {
      std::string target = path.empty() || path[0] != '/' ? std::string("/") : path;
      if (target.find_first_of("\r\n") != std::string::npos) target = "/";
      const std::string where =
        "https://" + socketAddressToString(local) + ":" + std::to_string(webHttpsLivePort_.load()) + target;
      webMonitorSendPage(client, "301 Moved Permanently", "text/plain; charset=utf-8", "Use " + where + "\n",
                         "Location: " + where + "\r\n");
    } else {
      // A command over plain HTTP is refused, not forwarded: forwarding would
      // have sent it, and its passphrase, in the clear already.
      webMonitorSendPage(client, "403 Forbidden", "text/plain; charset=utf-8",
                         "ERR remote: this desk takes commands over HTTPS only\n");
    }
    return true;
  }

  void setWebHttpsEnabled(bool on) {
    project_.webHttpsEnabled = on;
    markProjectDirty();
    restartWebMonitorIfRunning();
    if (!webMonitorReady_ && !on) webHttpsState_ = "off";
    triggerToast(on ? (webHttpsServing() ? "encryption on: " + webMonitorUrl() : "encryption: " + webHttpsState_)
                    : std::string("encryption off"));
  }

  void setWebHttpsPort(int port) {
    project_.webHttpsPort = std::clamp(port, 1, 65535);
    markProjectDirty();
    restartWebMonitorIfRunning();
  }

  // The fingerprint's first groups, enough to compare by eye.
  std::string webHttpsShortFingerprint() const {
    return webHttpsFingerprint_.size() > 11 ? webHttpsFingerprint_.substr(0, 11) + "..." : webHttpsFingerprint_;
  }

  void handleWebHttpsCommand(const std::vector<std::string>& parts) {
    // WEBMONITOR HTTPS [STATUS|ON|OFF|PORT <n>|CERT <cert.pem> <key.pem>|OWN]
    const std::string sub = parts.size() > 2 ? toUpper(parts[2]) : std::string("STATUS");
    auto report = [&]() {
      remoteCommandDetail_ = "https=" + std::string(project_.webHttpsEnabled ? "on" : "off") + " state=" + webHttpsState_ +
                             " port=" + std::to_string(project_.webHttpsPort) +
                             " certificate=" + (webHttpsOwnCertificate_ ? "own" : "given") +
                             (webHttpsFingerprint_.empty() ? std::string() : " sha256=" + webHttpsFingerprint_);
    };
    if (sub == "STATUS") {
      report();
    } else if (sub == "ON" || sub == "OFF") {
      setWebHttpsEnabled(sub == "ON");
      report();
    } else if (sub == "PORT" && parts.size() > 3) {
      const bool digits = !parts[3].empty() && parts[3].size() <= 5 &&
        parts[3].find_first_not_of("0123456789") == std::string::npos;
      const int port = digits ? std::atoi(parts[3].c_str()) : 0;
      if (port < 1 || port > 65535) {
        failRemoteCommand("PORT: 1-65535");
        return;
      }
      setWebHttpsPort(port);
      report();
    } else if (sub == "CERT" && parts.size() > 4) {
      // The operator's own certificate and key (PEM), copied into the desk's
      // state folder so the show file never carries a key.
      auto readAll = [](const std::string& p) {
        std::ifstream in(dbfs::path(p), std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
      };
      deckboy::webtls::Credentials given {readAll(parts[3]), readAll(parts[4])};
      deckboy::webtls::Server probe;
      std::string error;
      if (!probe.load(given, error)) {
        failRemoteCommand("CERT: " + error);
        return;
      }
      deckboy::core::replaceFileAtomically(webHttpsKeyPath(), given.keyPem, 1, true);
      deckboy::core::replaceFileAtomically(webHttpsCertPath(), given.certPem, 1, false);
      deckboy::core::replaceFileAtomically(webHttpsGivenMarker(), "given\n", 1, false);
      restartWebMonitorIfRunning();
      report();
    } else if (sub == "OWN") {
      // Back to the desk's own certificate, made fresh.
      std::error_code ec;
      dbfs::remove(webHttpsGivenMarker(), ec);
      dbfs::remove(webHttpsCertPath(), ec);
      dbfs::remove(webHttpsKeyPath(), ec);
      restartWebMonitorIfRunning();
      report();
    } else {
      failRemoteCommand("HTTPS: STATUS | ON | OFF | PORT <n> | CERT <cert.pem> <key.pem> | OWN");
    }
  }

  // The Settings rows: Encryption and HTTPS port. Their own function, called
  // ahead of the click chain, which is at MSVC's nesting limit (C1061).
  bool handleWebHttpsSettingsClick(const SettingsButton& sb) {
    if (sb.action == kSettingsActionWebHttpsToggle) {
      setWebHttpsEnabled(!project_.webHttpsEnabled);
      return true;
    }
    if (sb.action == kSettingsActionWebHttpsPortPrompt) {
      settingsOpen_ = false;
      openInlineTextEditor("settings.web_https_port", "HTTPS port",
                           "port number (default 8443)", std::to_string(project_.webHttpsPort),
                           [this](const std::string& value) {
                             try {
                               const int p = std::stoi(trim(value));
                               if (p > 0 && p < 65536) { setWebHttpsPort(p); return; }
                             } catch (...) {
                             }
                             triggerToast("HTTPS port: invalid");
                           });
      return true;
    }
    return false;
  }
