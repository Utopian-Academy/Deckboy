#pragma once
// ── HTTPS FOR THE WEB MONITOR AND THE PHONE REMOTE ──────────────────────────
//
// Encryption for the pages Deckboy serves on the local network, so a phone's
// passphrase and its commands do not cross a venue's Wi-Fi in plain text.
//
// The pages themselves are served by the one HTTP server in app_network.ipp,
// which reads and writes plain sockets throughout. Rather than thread TLS
// through every one of those reads and writes, an HTTPS connection is
// decrypted here and handed to that same server over a connected pair of
// sockets on this computer: what the server reads is the plain request, and
// what it writes is encrypted on the way out. The server is told who is
// really on the other end (app_network.ipp keeps that per connection), so a
// phone on the network is never mistaken for this computer.
//
// The certificate is Deckboy's own, made on first use and kept with the desk's
// settings, unless the operator gives one (a PEM certificate and key, such as
// `tailscale cert` makes, which phones then trust with no warning). A browser
// warns once about a certificate it does not know; the fingerprint shown in
// Settings is how to tell it is this desk's.
//
// Mbed TLS (Apache-2.0) does the cryptography, built with TLS 1.2 only, so
// each connection's state is its own and connections can run on separate
// threads (see cmake/mbedtls_deckboy_config.h). This file is the whole
// interface: nothing outside web_tls.cpp sees an Mbed TLS type.

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace deckboy::webtls {

// Built with HTTPS at all (DECKBOY_HTTPS).
bool available();

struct Credentials {
  std::string certPem;
  std::string keyPem;
};

// A new certificate and key for this desk: ECDSA P-256, valid for 825 days
// (the longest Apple's devices accept), for these names and IPv4 addresses.
bool makeSelfSigned(const std::vector<std::string>& dnsNames, const std::vector<std::string>& ipv4Addresses,
                    Credentials& out, std::string& error);

// The certificate's SHA-256 fingerprint, AA:BB:..., and its names and
// addresses, as a browser shows them.
std::string fingerprint(const std::string& certPem);
std::vector<std::string> subjectAltNames(const std::string& certPem);
// True when the certificate covers this IPv4 address or name.
bool covers(const std::string& certPem, const std::string& nameOrAddress);

class Server {
 public:
  Server();
  ~Server();
  Server(const Server&) = delete;
  Server& operator=(const Server&) = delete;

  // Takes a certificate and its key. False, with the reason, if they do not
  // load or do not belong together.
  bool load(const Credentials& credentials, std::string& error);
  bool loaded() const;

  // On an accepted TCP socket: the TLS handshake, then bytes relayed both
  // ways between it and `plain` (one end of a connected pair whose other end
  // the HTTP server is reading) until either side closes, `stop` is set, or
  // nothing moves for `idleMs`. The sockets are left open for the caller.
  // False if the handshake failed (a browser that refused the certificate,
  // or plain HTTP sent to the HTTPS port); `error` says which.
  bool relay(std::intptr_t tlsSocket, std::intptr_t plain, const std::atomic<bool>& stop, int idleMs,
             std::string& error) const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace deckboy::webtls
