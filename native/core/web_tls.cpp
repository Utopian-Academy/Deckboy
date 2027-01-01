// HTTPS for the Web Monitor and the phone remote: see web_tls.hpp.

#include "core/web_tls.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <mutex>
#include <vector>

#ifndef DECKBOY_HTTPS

namespace deckboy::webtls {
bool available() { return false; }
bool makeSelfSigned(const std::vector<std::string>&, const std::vector<std::string>&, Credentials&,
                    std::string& error) {
  error = "this build has no HTTPS";
  return false;
}
std::string fingerprint(const std::string&) { return {}; }
std::vector<std::string> subjectAltNames(const std::string&) { return {}; }
bool covers(const std::string&, const std::string&) { return false; }
struct Server::Impl {};
Server::Server() = default;
Server::~Server() = default;
bool Server::load(const Credentials&, std::string& error) {
  error = "this build has no HTTPS";
  return false;
}
bool Server::loaded() const { return false; }
bool Server::relay(std::intptr_t, std::intptr_t, const std::atomic<bool>&, int, std::string& error) const {
  error = "this build has no HTTPS";
  return false;
}
}  // namespace deckboy::webtls

#else

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <errno.h>
#include <sys/select.h>
#include <sys/socket.h>
#endif

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/ecp.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/oid.h>
#include <mbedtls/pk.h>
#include <mbedtls/sha256.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>

namespace deckboy::webtls {

namespace {

#ifdef _WIN32
using Sock = SOCKET;
#else
using Sock = int;
#endif

#if defined(MSG_NOSIGNAL)
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

std::string describe(int code) {
  char text[160] {};
  mbedtls_strerror(code, text, sizeof text);
  return text;
}

// One random generator for the process. Mbed TLS is built without its own
// threading layer, so every caller takes this lock.
struct Random {
  std::mutex mutex;
  mbedtls_entropy_context entropy;
  mbedtls_ctr_drbg_context drbg;
  bool ready = false;
  Random() {
    mbedtls_entropy_init(&entropy);
    mbedtls_ctr_drbg_init(&drbg);
    static const char kPersonal[] = "deckboy web tls";
    ready = mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropy,
                                  reinterpret_cast<const unsigned char*>(kPersonal), sizeof kPersonal - 1) == 0;
  }
  ~Random() {
    mbedtls_ctr_drbg_free(&drbg);
    mbedtls_entropy_free(&entropy);
  }
};

Random& random() {
  static Random r;
  return r;
}

int randomBytes(void*, unsigned char* out, size_t size) {
  Random& r = random();
  std::lock_guard<std::mutex> lock(r.mutex);
  if (!r.ready) return MBEDTLS_ERR_CTR_DRBG_ENTROPY_SOURCE_FAILED;
  return mbedtls_ctr_drbg_random(&r.drbg, out, size);
}

// Waits up to `ms` for a socket to be readable (or writable).
bool waitFor(Sock s, bool write, int ms) {
  fd_set set;
  FD_ZERO(&set);
  FD_SET(s, &set);
  timeval tv {ms / 1000, (ms % 1000) * 1000};
#ifdef _WIN32
  return select(0, write ? nullptr : &set, write ? &set : nullptr, nullptr, &tv) > 0;
#else
  return select(s + 1, write ? nullptr : &set, write ? &set : nullptr, nullptr, &tv) > 0;
#endif
}

int sendCallback(void* context, const unsigned char* data, size_t size) {
  const Sock s = *static_cast<Sock*>(context);
  const int chunk = static_cast<int>(std::min<size_t>(size, 1 << 16));
  const int sent = ::send(s, reinterpret_cast<const char*>(data), chunk, kSendFlags);
  if (sent > 0) return sent;
  return MBEDTLS_ERR_SSL_INTERNAL_ERROR;   // a closed or stuck viewer ends the relay
}

// Never blocks for long, so the relay can notice `stop` and its idle limit.
int recvCallback(void* context, unsigned char* data, size_t size) {
  const Sock s = *static_cast<Sock*>(context);
  if (!waitFor(s, false, 200)) return MBEDTLS_ERR_SSL_WANT_READ;
  const int got = ::recv(s, reinterpret_cast<char*>(data), static_cast<int>(std::min<size_t>(size, 1 << 16)), 0);
  if (got > 0) return got;
  if (got == 0) return MBEDTLS_ERR_SSL_CONN_EOF;
  return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
}

bool sendAll(Sock s, const unsigned char* data, size_t size) {
  while (size > 0) {
    const int sent = ::send(s, reinterpret_cast<const char*>(data), static_cast<int>(std::min<size_t>(size, 1 << 20)),
                            kSendFlags);
    if (sent <= 0) return false;
    data += sent;
    size -= static_cast<size_t>(sent);
  }
  return true;
}

bool parseCert(const std::string& pem, mbedtls_x509_crt& crt) {
  mbedtls_x509_crt_init(&crt);
  return mbedtls_x509_crt_parse(&crt, reinterpret_cast<const unsigned char*>(pem.c_str()), pem.size() + 1) == 0;
}

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

}  // namespace

bool available() { return true; }

bool makeSelfSigned(const std::vector<std::string>& dnsNames, const std::vector<std::string>& ipv4Addresses,
                    Credentials& out, std::string& error) {
  mbedtls_pk_context key;
  mbedtls_pk_init(&key);
  mbedtls_x509write_cert crt;
  mbedtls_x509write_crt_init(&crt);
  auto finish = [&](bool ok, const std::string& why) {
    mbedtls_x509write_crt_free(&crt);
    mbedtls_pk_free(&key);
    if (!ok) error = why;
    return ok;
  };
  int rc = mbedtls_pk_setup(&key, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY));
  if (rc == 0) rc = mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(key), randomBytes, nullptr);
  if (rc != 0) return finish(false, "making a key: " + describe(rc));

  mbedtls_x509write_crt_set_version(&crt, MBEDTLS_X509_CRT_VERSION_3);
  mbedtls_x509write_crt_set_md_alg(&crt, MBEDTLS_MD_SHA256);
  mbedtls_x509write_crt_set_subject_key(&crt, &key);
  mbedtls_x509write_crt_set_issuer_key(&crt, &key);
  const std::string subject = "CN=Deckboy " + (dnsNames.empty() ? std::string("desk") : dnsNames.front()) +
                              ",O=Deckboy";
  rc = mbedtls_x509write_crt_set_subject_name(&crt, subject.c_str());
  if (rc == 0) rc = mbedtls_x509write_crt_set_issuer_name(&crt, subject.c_str());
  unsigned char serial[16];
  if (rc == 0) rc = randomBytes(nullptr, serial, sizeof serial);
  serial[0] &= 0x7F;   // a positive number
  serial[0] |= 0x01;
  if (rc == 0) rc = mbedtls_x509write_crt_set_serial_raw(&crt, serial, sizeof serial);
  // From yesterday (a clock a little behind), for 825 days.
  const std::time_t now = std::time(nullptr);
  auto stamp = [](std::time_t t) {
    std::tm parts {};
#ifdef _WIN32
    gmtime_s(&parts, &t);
#else
    gmtime_r(&t, &parts);
#endif
    char text[16];
    std::strftime(text, sizeof text, "%Y%m%d%H%M%S", &parts);
    return std::string(text);
  };
  if (rc == 0) rc = mbedtls_x509write_crt_set_validity(&crt, stamp(now - 86400).c_str(),
                                                       stamp(now + 824LL * 86400).c_str());
  if (rc == 0) rc = mbedtls_x509write_crt_set_basic_constraints(&crt, 0, -1);
  if (rc == 0) rc = mbedtls_x509write_crt_set_key_usage(&crt, MBEDTLS_X509_KU_DIGITAL_SIGNATURE);
  // Server authentication, which Apple's devices insist on.
  mbedtls_asn1_sequence serverAuth {};
  serverAuth.buf.tag = MBEDTLS_ASN1_OID;
  serverAuth.buf.p = const_cast<unsigned char*>(reinterpret_cast<const unsigned char*>(MBEDTLS_OID_SERVER_AUTH));
  serverAuth.buf.len = MBEDTLS_OID_SIZE(MBEDTLS_OID_SERVER_AUTH);
  if (rc == 0) rc = mbedtls_x509write_crt_set_ext_key_usage(&crt, &serverAuth);
  // The names and addresses a phone may use to reach this desk.
  std::vector<mbedtls_x509_san_list> sans;
  std::vector<std::array<unsigned char, 4>> ips;
  ips.reserve(ipv4Addresses.size());
  for (const auto& ip : ipv4Addresses) {
    in_addr parsed {};
    if (inet_pton(AF_INET, ip.c_str(), &parsed) != 1) continue;
    std::array<unsigned char, 4> bytes {};
    std::memcpy(bytes.data(), &parsed, 4);
    ips.push_back(bytes);
  }
  sans.reserve(dnsNames.size() + ips.size());
  for (const auto& name : dnsNames) {
    mbedtls_x509_san_list node {};
    node.node.type = MBEDTLS_X509_SAN_DNS_NAME;
    node.node.san.unstructured_name.p = const_cast<unsigned char*>(reinterpret_cast<const unsigned char*>(name.data()));
    node.node.san.unstructured_name.len = name.size();
    sans.push_back(node);
  }
  for (auto& bytes : ips) {
    mbedtls_x509_san_list node {};
    node.node.type = MBEDTLS_X509_SAN_IP_ADDRESS;
    node.node.san.unstructured_name.p = bytes.data();
    node.node.san.unstructured_name.len = 4;
    sans.push_back(node);
  }
  for (std::size_t i = 0; i + 1 < sans.size(); ++i) sans[i].next = &sans[i + 1];
  if (rc == 0 && !sans.empty()) rc = mbedtls_x509write_crt_set_subject_alternative_name(&crt, sans.data());
  if (rc != 0) return finish(false, "making the certificate: " + describe(rc));

  std::vector<unsigned char> pem(8192);
  rc = mbedtls_x509write_crt_pem(&crt, pem.data(), pem.size(), randomBytes, nullptr);
  if (rc != 0) return finish(false, "writing the certificate: " + describe(rc));
  out.certPem = reinterpret_cast<const char*>(pem.data());
  std::fill(pem.begin(), pem.end(), 0);
  rc = mbedtls_pk_write_key_pem(&key, pem.data(), pem.size());
  if (rc != 0) return finish(false, "writing the key: " + describe(rc));
  out.keyPem = reinterpret_cast<const char*>(pem.data());
  std::fill(pem.begin(), pem.end(), 0);
  return finish(true, {});
}

std::string fingerprint(const std::string& certPem) {
  mbedtls_x509_crt crt;
  if (!parseCert(certPem, crt)) {
    mbedtls_x509_crt_free(&crt);
    return {};
  }
  unsigned char digest[32];
  mbedtls_sha256(crt.raw.p, crt.raw.len, digest, 0);
  mbedtls_x509_crt_free(&crt);
  std::string out;
  char hex[4];
  for (int i = 0; i < 32; ++i) {
    std::snprintf(hex, sizeof hex, i ? ":%02X" : "%02X", digest[i]);
    out += hex;
  }
  return out;
}

std::vector<std::string> subjectAltNames(const std::string& certPem) {
  std::vector<std::string> out;
  mbedtls_x509_crt crt;
  if (!parseCert(certPem, crt)) {
    mbedtls_x509_crt_free(&crt);
    return out;
  }
  for (const mbedtls_x509_sequence* at = &crt.subject_alt_names; at != nullptr && at->buf.p != nullptr;
       at = at->next) {
    mbedtls_x509_subject_alternative_name san {};
    if (mbedtls_x509_parse_subject_alt_name(&at->buf, &san) != 0) continue;
    if (san.type == MBEDTLS_X509_SAN_DNS_NAME) {
      out.emplace_back(reinterpret_cast<const char*>(san.san.unstructured_name.p), san.san.unstructured_name.len);
    } else if (san.type == MBEDTLS_X509_SAN_IP_ADDRESS && san.san.unstructured_name.len == 4) {
      char text[INET_ADDRSTRLEN] {};
      inet_ntop(AF_INET, san.san.unstructured_name.p, text, sizeof text);
      out.emplace_back(text);
    }
    mbedtls_x509_free_subject_alt_name(&san);
  }
  mbedtls_x509_crt_free(&crt);
  return out;
}

bool covers(const std::string& certPem, const std::string& nameOrAddress) {
  const std::string want = lower(nameOrAddress);
  for (const auto& name : subjectAltNames(certPem)) {
    if (lower(name) == want) return true;
  }
  return false;
}

struct Server::Impl {
  mbedtls_x509_crt cert;
  mbedtls_pk_context key;
  mbedtls_ssl_config conf;
  bool ready = false;
  Impl() {
    mbedtls_x509_crt_init(&cert);
    mbedtls_pk_init(&key);
    mbedtls_ssl_config_init(&conf);
  }
  ~Impl() {
    mbedtls_ssl_config_free(&conf);
    mbedtls_pk_free(&key);
    mbedtls_x509_crt_free(&cert);
  }
};

Server::Server() : impl_(std::make_unique<Impl>()) {}
Server::~Server() = default;

bool Server::loaded() const { return impl_ && impl_->ready; }

bool Server::load(const Credentials& credentials, std::string& error) {
  impl_ = std::make_unique<Impl>();
  Impl& s = *impl_;
  int rc = mbedtls_x509_crt_parse(&s.cert, reinterpret_cast<const unsigned char*>(credentials.certPem.c_str()),
                                  credentials.certPem.size() + 1);
  if (rc != 0) {
    error = "the certificate does not load: " + describe(rc);
    return false;
  }
  rc = mbedtls_pk_parse_key(&s.key, reinterpret_cast<const unsigned char*>(credentials.keyPem.c_str()),
                            credentials.keyPem.size() + 1, nullptr, 0, randomBytes, nullptr);
  if (rc != 0) {
    error = "the key does not load: " + describe(rc);
    return false;
  }
  rc = mbedtls_pk_check_pair(&s.cert.pk, &s.key, randomBytes, nullptr);
  if (rc != 0) {
    error = "the key is not this certificate's";
    return false;
  }
  rc = mbedtls_ssl_config_defaults(&s.conf, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM,
                                   MBEDTLS_SSL_PRESET_DEFAULT);
  if (rc == 0) {
    mbedtls_ssl_conf_rng(&s.conf, randomBytes, nullptr);
    mbedtls_ssl_conf_min_tls_version(&s.conf, MBEDTLS_SSL_VERSION_TLS1_2);
    rc = mbedtls_ssl_conf_own_cert(&s.conf, &s.cert, &s.key);
  }
  if (rc != 0) {
    error = "TLS setup: " + describe(rc);
    return false;
  }
  s.ready = true;
  return true;
}

bool Server::relay(std::intptr_t tlsSocket, std::intptr_t plain, const std::atomic<bool>& stop, int idleMs,
                   std::string& error) const {
  if (!loaded()) {
    error = "no certificate";
    return false;
  }
  Sock tls = static_cast<Sock>(tlsSocket);
  const Sock inner = static_cast<Sock>(plain);
  mbedtls_ssl_context ssl;
  mbedtls_ssl_init(&ssl);
  struct Free {
    mbedtls_ssl_context* ssl;
    ~Free() { mbedtls_ssl_free(ssl); }
  } freeAtEnd {&ssl};
  int rc = mbedtls_ssl_setup(&ssl, &impl_->conf);
  if (rc != 0) {
    error = "TLS setup: " + describe(rc);
    return false;
  }
  mbedtls_ssl_set_bio(&ssl, &tls, sendCallback, recvCallback, nullptr);

  // The handshake, within ten seconds.
  const auto handshakeEnd = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while ((rc = mbedtls_ssl_handshake(&ssl)) != 0) {
    if (rc != MBEDTLS_ERR_SSL_WANT_READ && rc != MBEDTLS_ERR_SSL_WANT_WRITE) {
      error = rc == MBEDTLS_ERR_SSL_CONN_EOF ? "the browser closed the connection (it may not trust the certificate yet)"
                                             : "handshake: " + describe(rc);
      return false;
    }
    if (stop.load() || std::chrono::steady_clock::now() > handshakeEnd) {
      error = "handshake: no answer";
      return false;
    }
  }

  std::vector<unsigned char> buffer(16384);
  auto lastMoved = std::chrono::steady_clock::now();
  while (!stop.load()) {
    bool moved = false;
    // Decrypted bytes from the browser go to the server...
    const bool tlsWaiting = mbedtls_ssl_get_bytes_avail(&ssl) > 0;
    fd_set readable;
    FD_ZERO(&readable);
    FD_SET(tls, &readable);
    FD_SET(inner, &readable);
    timeval tv {0, tlsWaiting ? 0 : 200000};
#ifdef _WIN32
    const int ready = select(0, &readable, nullptr, nullptr, &tv);
#else
    const int ready = select(std::max(tls, inner) + 1, &readable, nullptr, nullptr, &tv);
#endif
    if (ready < 0) break;
    if (tlsWaiting || (ready > 0 && FD_ISSET(tls, &readable))) {
      rc = mbedtls_ssl_read(&ssl, buffer.data(), buffer.size());
      if (rc > 0) {
        if (!sendAll(inner, buffer.data(), static_cast<size_t>(rc))) break;
        moved = true;
      } else if (rc != MBEDTLS_ERR_SSL_WANT_READ && rc != MBEDTLS_ERR_SSL_WANT_WRITE) {
        break;   // closed, or an error: either way the browser is gone
      }
    }
    // ...and the server's answer goes back encrypted.
    if (ready > 0 && FD_ISSET(inner, &readable)) {
      const int got = ::recv(inner, reinterpret_cast<char*>(buffer.data()), static_cast<int>(buffer.size()), 0);
      if (got <= 0) {
        mbedtls_ssl_close_notify(&ssl);
        break;
      }
      const unsigned char* at = buffer.data();
      size_t left = static_cast<size_t>(got);
      bool failed = false;
      while (left > 0) {
        rc = mbedtls_ssl_write(&ssl, at, left);
        if (rc > 0) {
          at += rc;
          left -= static_cast<size_t>(rc);
        } else if (rc != MBEDTLS_ERR_SSL_WANT_WRITE && rc != MBEDTLS_ERR_SSL_WANT_READ) {
          failed = true;
          break;
        }
      }
      if (failed) break;
      moved = true;
    }
    const auto now = std::chrono::steady_clock::now();
    if (moved) {
      lastMoved = now;
    } else if (now - lastMoved > std::chrono::milliseconds(idleMs)) {
      break;
    }
  }
  return true;
}

}  // namespace deckboy::webtls

#endif  // DECKBOY_HTTPS
