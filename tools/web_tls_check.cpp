// Checks core/web_tls: the desk's own certificate is made for the names and
// addresses asked, its fingerprint reads as a browser shows one, a key that is
// not the certificate's is refused, and a relay carries a real HTTPS request
// (with --serve <port>, tools/check_https.py drives that half with Python's
// TLS client). Run by CTest (web-tls).
#include "core/web_tls.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <atomic>
#include <thread>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

using namespace deckboy::webtls;

static int failures = 0;

static void check(bool ok, const char* what, const std::string& got = {}) {
  std::printf("  %-60s %s%s\n", what, ok ? "ok" : "FAIL  ", ok ? "" : got.c_str());
  if (!ok) ++failures;
}

int main(int argc, char** argv) {
  if (!available()) {
    std::printf("this build has no HTTPS (DECKBOY_HTTPS=OFF): nothing to check\n");
    return 0;
  }
  Credentials desk;
  std::string error;
  const bool made = makeSelfSigned({"booth.local", "localhost"}, {"127.0.0.1", "192.168.1.20"}, desk, error);
  check(made, "a certificate is made", error);
  check(desk.certPem.find("BEGIN CERTIFICATE") != std::string::npos, "it is PEM");
  check(desk.keyPem.find("PRIVATE KEY") != std::string::npos, "with a PEM key");
  const std::string fp = fingerprint(desk.certPem);
  check(fp.size() == 95 && fp[2] == ':', "its SHA-256 fingerprint reads AA:BB:...", fp);
  check(covers(desk.certPem, "192.168.1.20") && covers(desk.certPem, "BOOTH.local") &&
            covers(desk.certPem, "127.0.0.1"),
        "it covers the names and addresses asked");
  check(!covers(desk.certPem, "10.0.0.9"), "and no others");
  Credentials other;
  makeSelfSigned({"other.local"}, {}, other, error);
  check(fingerprint(other.certPem) != fp, "each certificate is new");

  Server server;
  check(server.load(desk, error), "the server takes the certificate", error);
  Server wrong;
  Credentials mixed {desk.certPem, other.keyPem};
  check(!wrong.load(mixed, error) && error.find("not this certificate") != std::string::npos,
        "a key that is not the certificate's is refused", error);
  check(!wrong.load({"rubbish", "rubbish"}, error), "rubbish is refused", error);

#ifndef _WIN32
  // --serve <port>: answer one HTTPS request on 127.0.0.1:<port> with a fixed
  // page, through relay(), for tools/check_https.py.
  if (argc == 3 && std::strcmp(argv[1], "--serve") == 0) {
    std::fputs(desk.certPem.c_str(), stderr);
    const int port = std::atoi(argv[2]);
    int listener = static_cast<int>(socket(AF_INET, SOCK_STREAM, 0));
    int yes = 1;
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof yes);
    sockaddr_in at {};
    at.sin_family = AF_INET;
    at.sin_port = htons(static_cast<unsigned short>(port));
    at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(listener, reinterpret_cast<sockaddr*>(&at), sizeof at) != 0 || listen(listener, 4) != 0) return 2;
    std::printf("serving\n");
    std::fflush(stdout);
    for (int n = 0; n < 2; ++n) {
      const int client = static_cast<int>(accept(listener, nullptr, nullptr));
      int pair[2];
      if (socketpair(AF_UNIX, SOCK_STREAM, 0, pair) != 0) return 2;
      std::thread page([fd = pair[1]]() {
        char buffer[4096];
        std::string request;
        while (request.find("\r\n\r\n") == std::string::npos) {
          const auto got = recv(fd, buffer, sizeof buffer, 0);
          if (got <= 0) break;
          request.append(buffer, static_cast<std::size_t>(got));
        }
        const std::string body = request.rfind("GET /hello", 0) == 0 ? "hello over https\n" : "?\n";
        const std::string reply = "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body.size()) +
                                  "\r\nConnection: close\r\n\r\n" + body;
        send(fd, reply.data(), reply.size(), 0);
        shutdown(fd, SHUT_WR);
        while (recv(fd, buffer, sizeof buffer, 0) > 0) {}
        close(fd);
      });
      std::atomic<bool> stop {false};
      std::string why;
      const bool ok = server.relay(client, pair[0], stop, 5000, why);
      std::printf("relay %d: %s %s\n", n, ok ? "ok" : "refused", why.c_str());
      std::fflush(stdout);
      close(pair[0]);
      close(client);
      page.join();
    }
    close(listener);
  }
#endif
  std::printf("%s\n", failures == 0 ? "all web tls checks pass" : "WEB TLS CHECKS FAILED");
  return failures == 0 ? 0 : 1;
}
