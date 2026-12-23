/**
 * @file src/playnow_p2p.cpp
 * @brief PlayNow connection code (P2P) for Linux. See playnow_p2p.h.
 *
 * Same rules as PlayNow for Windows (P2pHost.cs, Tunnel.cs) and PlayNow for Android (com.namulabs.playnow.p2p).
 * A change here has to be made there too:
 *  - code: 15 random bytes, base32, 6 groups of 4. The room name and the keys come from it (HMAC-SHA256).
 *  - signalling: two public MQTT relays. Every message is sealed (AES-256-GCM) with a key from the code, so a relay
 *    cannot read it. "who" is answered with this computer's addresses, "offer" with an "answer" and a tunnel.
 *  - tunnel: one UDP socket per device, opened from both sides at once (addresses from the network cards and STUN).
 *    packet: 'P' 1 | counter 8 | AES-256-GCM(frame) + tag 16; nonce = direction 4 + counter 8; AAD = first 10 bytes
 *    frame:  1 PING [t8] · 2 PONG [t8] · 3 CLOSE · 0x10 UDP [port2][data] · 0x11 BURST [n4][size2][pps4]
 *            0x20 SEG [sid2][seq4][flags1][data] (1 SYN with port2, 2 FIN) · 0x21 ACK [sid2][next4][sack4] · 0x22 RST [sid2]
 *  - only the streaming ports are reachable through it (pairing, information, RTSP, video, sound, control). The settings
 *    page is not. Pairing with a PIN and the permissions of each device stay as they are.
 */
#include "playnow_p2p.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>

#include "config.h"
#include "httpcommon.h"
#include "logging.h"
#include "network.h"
#include "platform/common.h"
#include "playnow.h"
#include "playnow_linux.h"

using namespace std::literals;
namespace fs = std::filesystem;

namespace playnow::p2p {
  namespace {
    using bytes = std::vector<uint8_t>;

    long long now_ms() {
      return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    long long unix_now() {
      return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    bytes random_bytes(size_t n) {
      bytes b(n);
      if (n && RAND_bytes(b.data(), (int) n) != 1) {
        throw std::runtime_error("no random numbers");
      }
      return b;
    }

    // ───────────── code, keys, envelope ─────────────

    constexpr std::string_view ALPHA = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";

    std::string code_format(const bytes &b) {
      std::string s;
      int buf = 0, bits = 0;
      for (auto x : b) {
        buf = (buf << 8) | x;
        bits += 8;
        while (bits >= 5) {
          s += ALPHA[(buf >> (bits - 5)) & 31];
          bits -= 5;
        }
        buf &= 0xFF;
      }
      if (bits > 0) {
        s += ALPHA[(buf << (5 - bits)) & 31];
      }
      std::string out;
      for (size_t i = 0; i < s.size(); i++) {
        if (i > 0 && i % 4 == 0) {
          out += '-';
        }
        out += s[i];
      }
      return out;
    }

    /** What the user typed → 15 bytes (empty when wrong). Spaces and dashes are ignored, 0→O 1→I 8→B. */
    bytes code_parse(const std::string &code) {
      std::string s;
      for (unsigned char ch : code) {
        char c = (char) std::toupper(ch);
        c = c == '0' ? 'O' : c == '1' ? 'I' : c == '8' ? 'B' : c;
        if (ALPHA.find(c) != std::string_view::npos) {
          s += c;
        } else if (std::isalnum((unsigned char) c)) {
          return {};
        }
      }
      if (s.size() != 24) {
        return {};
      }
      bytes o;
      int buf = 0, bits = 0;
      for (char c : s) {
        buf = (buf << 5) | (int) ALPHA.find(c);
        bits += 5;
        if (bits >= 8) {
          o.push_back((uint8_t) (buf >> (bits - 8)));
          bits -= 8;
        }
        buf &= 0xFFF;
      }
      return o.size() == 15 ? o : bytes {};
    }

    bytes hmac(const bytes &key, std::initializer_list<bytes> parts) {
      bytes all;
      for (auto &p : parts) {
        all.insert(all.end(), p.begin(), p.end());
      }
      bytes out(32);
      unsigned int n = 32;
      HMAC(EVP_sha256(), key.data(), (int) key.size(), all.data(), all.size(), out.data(), &n);
      return out;
    }

    bytes utf(std::string_view s) {
      return {s.begin(), s.end()};
    }

    std::string b64(const bytes &b) {
      std::string s(4 * ((b.size() + 2) / 3) + 1, '\0');
      int n = EVP_EncodeBlock((unsigned char *) s.data(), b.data(), (int) b.size());
      s.resize(n);
      while (!s.empty() && s.back() == '=') {
        s.pop_back();
      }
      std::replace(s.begin(), s.end(), '+', '-');
      std::replace(s.begin(), s.end(), '/', '_');
      return s;
    }

    bytes unb64(std::string s) {
      std::replace(s.begin(), s.end(), '-', '+');
      std::replace(s.begin(), s.end(), '_', '/');
      size_t pad = (4 - s.size() % 4) % 4;
      s.append(pad, '=');
      bytes b(s.size() / 4 * 3 + 1);
      int n = EVP_DecodeBlock(b.data(), (const unsigned char *) s.data(), (int) s.size());
      if (n < 0) {
        return {};
      }
      b.resize(n - (int) pad);
      return b;
    }

    std::string topic_of(const bytes &secret) {
      auto r = hmac(secret, {utf("playnow-p2p room")});
      r.resize(16);
      return "namu/pn/" + b64(r);
    }

    bytes seal_key(const bytes &secret) {
      return hmac(secret, {utf("playnow-p2p seal")});
    }

    bytes session_key(const bytes &seal, const bytes &offer_nonce, const bytes &answer_nonce) {
      return hmac(seal, {utf("pn-tun"), offer_nonce, answer_nonce});
    }

    /** AES-256-GCM with one key. Not thread safe: guard it. */
    class gcm_t {
    public:
      gcm_t(const bytes &key, bool encrypt):
          ctx {EVP_CIPHER_CTX_new()},
          enc {encrypt} {
        if (encrypt) {
          EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, key.data(), nullptr);
        } else {
          EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, key.data(), nullptr);
        }
      }

      gcm_t(const gcm_t &) = delete;
      gcm_t &operator=(const gcm_t &) = delete;

      ~gcm_t() {
        EVP_CIPHER_CTX_free(ctx);
      }

      /** out: len bytes + 16 bytes tag */
      bool encrypt(const uint8_t *nonce, const uint8_t *in, int len, const uint8_t *aad, int aad_len, uint8_t *out) {
        int n = 0;
        return enc && EVP_EncryptInit_ex(ctx, nullptr, nullptr, nullptr, nonce) == 1 &&
               (aad_len == 0 || EVP_EncryptUpdate(ctx, nullptr, &n, aad, aad_len) == 1) &&
               (len == 0 || EVP_EncryptUpdate(ctx, out, &n, in, len) == 1) &&
               EVP_EncryptFinal_ex(ctx, out + len, &n) == 1 &&
               EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, 16, out + len) == 1;
      }

      /** in: ciphertext + 16 bytes tag, total len_with_tag. False when it was not made with this key. */
      bool decrypt(const uint8_t *nonce, const uint8_t *in, int len_with_tag, const uint8_t *aad, int aad_len, uint8_t *out) {
        int len = len_with_tag - 16, n = 0;
        if (enc || len < 0) {
          return false;
        }
        uint8_t last[16];
        return EVP_DecryptInit_ex(ctx, nullptr, nullptr, nullptr, nonce) == 1 &&
               (aad_len == 0 || EVP_DecryptUpdate(ctx, nullptr, &n, aad, aad_len) == 1) &&
               (len == 0 || EVP_DecryptUpdate(ctx, out, &n, in, len) == 1) &&
               EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, 16, (void *) (in + len)) == 1 &&
               EVP_DecryptFinal_ex(ctx, last, &n) == 1;
      }

    private:
      EVP_CIPHER_CTX *ctx;
      bool enc;
    };

    std::string seal(const bytes &key, const std::string &text) {
      auto out = random_bytes(12);
      out.resize(12 + text.size() + 16);
      gcm_t g {key, true};
      if (!g.encrypt(out.data(), (const uint8_t *) text.data(), (int) text.size(), nullptr, 0, out.data() + 12)) {
        throw std::runtime_error("seal");
      }
      return b64(out);
    }

    /** False when the key is another one or the text is damaged. */
    bool unseal(const bytes &key, const std::string &sealed, std::string &text) {
      auto b = unb64(sealed);
      if (b.size() < 28) {
        return false;
      }
      text.assign(b.size() - 28, '\0');
      gcm_t g {key, false};
      return g.decrypt(b.data(), b.data() + 12, (int) b.size() - 12, nullptr, 0, (uint8_t *) text.data());
    }

    /** Drops repeated and very old packets (window of 2048). */
    class replay_t {
    public:
      bool check(int64_t c) {
        if (c <= 0) {
          return false;
        }
        if (c > top) {
          if (top < 0 || c - top >= 2048) {
            bits.fill(0);
          } else {
            for (int64_t i = top + 1; i <= c; i++) {
              bits[(i % 2048) / 64] &= ~(1ULL << (i % 64));
            }
          }
          top = c;
        } else if (top - c >= 2048) {
          return false;
        }
        auto &w = bits[(c % 2048) / 64];
        uint64_t b = 1ULL << (c % 64);
        if (w & b) {
          return false;
        }
        w |= b;
        return true;
      }

    private:
      int64_t top = -1;
      std::array<uint64_t, 32> bits {};
    };

    // ───────────── addresses ─────────────

    sockaddr_in6 mapped(const in_addr &a, int port) {
      sockaddr_in6 s {};
      s.sin6_family = AF_INET6;
      s.sin6_port = htons((uint16_t) port);
      s.sin6_addr.s6_addr[10] = s.sin6_addr.s6_addr[11] = 0xFF;
      std::memcpy(&s.sin6_addr.s6_addr[12], &a, 4);
      return s;
    }

    bool is_v4(const sockaddr_in6 &s) {
      return IN6_IS_ADDR_V4MAPPED(&s.sin6_addr);
    }

    std::string ip_text(const sockaddr_in6 &s) {
      char buf[INET6_ADDRSTRLEN] {};
      if (is_v4(s)) {
        inet_ntop(AF_INET, &s.sin6_addr.s6_addr[12], buf, sizeof(buf));
      } else {
        inet_ntop(AF_INET6, &s.sin6_addr, buf, sizeof(buf));
      }
      return buf;
    }

    std::string ep_text(const sockaddr_in6 &s) {
      auto ip = ip_text(s);
      auto port = std::to_string(ntohs(s.sin6_port));
      return is_v4(s) ? ip + ":" + port : "[" + ip + "]:" + port;
    }

    bool parse_ep(const std::string &text, sockaddr_in6 &out) {
      auto c = text.rfind(':');
      if (c == std::string::npos || text.size() > 80) {
        return false;
      }
      auto host = text.substr(0, c);
      if (host.size() > 2 && host.front() == '[' && host.back() == ']') {
        host = host.substr(1, host.size() - 2);
      }
      int port = std::atoi(text.c_str() + c + 1);
      if (port <= 0 || port > 65535) {
        return false;
      }
      in_addr a4;
      if (inet_pton(AF_INET, host.c_str(), &a4) == 1) {
        out = mapped(a4, port);
        return true;
      }
      out = {};
      out.sin6_family = AF_INET6;
      out.sin6_port = htons((uint16_t) port);
      return inet_pton(AF_INET6, host.c_str(), &out.sin6_addr) == 1;
    }

    bool same(const sockaddr_in6 &a, const sockaddr_in6 &b) {
      return a.sin6_port == b.sin6_port && std::memcmp(&a.sin6_addr, &b.sin6_addr, 16) == 0;
    }

    bool is_public_v4(const std::string &ip) {
      in_addr a;
      if (inet_pton(AF_INET, ip.c_str(), &a) != 1) {
        return false;
      }
      auto b = (const uint8_t *) &a;
      return !(b[0] == 10 || b[0] == 127 || b[0] == 0 || (b[0] == 172 && (b[1] & 0xF0) == 16) || (b[0] == 192 && b[1] == 168) ||
               (b[0] == 100 && (b[1] & 0xC0) == 64) || (b[0] == 169 && b[1] == 254) || b[0] >= 224);
    }

    /** Names of the cards that lead to the router: their addresses go first, virtual networks last. */
    std::set<std::string> gateway_cards() {
      std::set<std::string> cards;
      std::ifstream in("/proc/net/route");
      std::string line;
      std::getline(in, line);
      while (std::getline(in, line)) {
        std::istringstream ss(line);
        std::string card, dest, gw;
        if (ss >> card >> dest >> gw && dest == "00000000" && gw != "00000000") {
          cards.insert(card);
        }
      }
      return cards;
    }

    /** Addresses of this computer another device could use (IPv4 and global IPv6), as ip_text() writes them. */
    std::vector<sockaddr_in6> local_addresses() {
      std::vector<sockaddr_in6> first, rest;
      ifaddrs *list = nullptr;
      if (getifaddrs(&list) != 0) {
        return {};
      }
      auto cards = gateway_cards();
      for (auto p = list; p; p = p->ifa_next) {
        if (!p->ifa_addr || !(p->ifa_flags & IFF_UP) || (p->ifa_flags & IFF_LOOPBACK)) {
          continue;
        }
        sockaddr_in6 a {};
        if (p->ifa_addr->sa_family == AF_INET) {
          auto &v4 = ((sockaddr_in *) p->ifa_addr)->sin_addr;
          auto b = (const uint8_t *) &v4;
          if (b[0] == 169 && b[1] == 254) {
            continue;
          }
          a = mapped(v4, 0);
        } else if (p->ifa_addr->sa_family == AF_INET6) {
          auto &v6 = ((sockaddr_in6 *) p->ifa_addr)->sin6_addr;
          if ((v6.s6_addr[0] & 0xE0) != 0x20 || (v6.s6_addr[0] == 0x20 && v6.s6_addr[1] == 0x01 && v6.s6_addr[2] == 0 && v6.s6_addr[3] == 0)) {
            continue;  // global addresses only, no Teredo
          }
          a.sin6_family = AF_INET6;
          a.sin6_addr = v6;
        } else {
          continue;
        }
        auto &into = cards.contains(p->ifa_name) ? first : rest;
        if (std::none_of(into.begin(), into.end(), [&](auto &x) { return same(x, a); })) {
          into.push_back(a);
        }
      }
      freeifaddrs(list);
      first.insert(first.end(), rest.begin(), rest.end());
      if (first.size() > 10) {
        first.resize(10);
      }
      return first;
    }

    std::string tailscale_ip() {
      for (auto &a : local_addresses()) {
        if (is_v4(a) && a.sin6_addr.s6_addr[12] == 100 && (a.sin6_addr.s6_addr[13] & 0xC0) == 64) {
          return ip_text(a);
        }
      }
      return {};
    }

    // ───────────── STUN (RFC 5389): the outside address of the tunnel's own socket ─────────────

    constexpr std::array<std::pair<const char *, const char *>, 2> STUN {{{"stun.l.google.com", "19302"}, {"stun.cloudflare.com", "3478"}}};

    bool resolve_v4(const char *host, const char *port, sockaddr_in6 &out) {
      addrinfo hints {}, *res = nullptr;
      hints.ai_family = AF_INET;
      hints.ai_socktype = SOCK_DGRAM;
      if (getaddrinfo(host, port, &hints, &res) != 0 || !res) {
        return false;
      }
      auto a = (sockaddr_in *) res->ai_addr;
      out = mapped(a->sin_addr, ntohs(a->sin_port));
      freeaddrinfo(res);
      return true;
    }

    /** Binding response → transaction id + outside address. */
    bool stun_parse(const uint8_t *b, int n, std::string &txid, sockaddr_in6 &addr) {
      static const uint8_t cookie[4] {0x21, 0x12, 0xA4, 0x42};
      if (n < 20 || b[0] != 1 || b[1] != 1 || std::memcmp(b + 4, cookie, 4) != 0) {
        return false;
      }
      txid.assign((const char *) b + 8, 12);
      bool found = false;
      int end = std::min(n, 20 + ((b[2] << 8) | b[3]));
      for (int i = 20; i + 4 <= end;) {
        int type = (b[i] << 8) | b[i + 1], len = (b[i + 2] << 8) | b[i + 3], v = i + 4;
        if ((type == 0x20 || type == 0x01) && len >= 8 && v + len <= n) {
          bool x = type == 0x20;
          int port = ((b[v + 2] << 8) | b[v + 3]) ^ (x ? 0x2112 : 0);
          int size = b[v + 1] == 1 ? 4 : b[v + 1] == 2 && len >= 20 ? 16 : 0;
          uint8_t a[16];
          for (int k = 0; k < size; k++) {
            a[k] = b[v + 4 + k] ^ (x ? b[4 + k] : 0);
          }
          if (size == 4) {
            in_addr a4;
            std::memcpy(&a4, a, 4);
            addr = mapped(a4, port);
            found = true;
          } else if (size == 16) {
            addr = {};
            addr.sin6_family = AF_INET6;
            addr.sin6_port = htons((uint16_t) port);
            std::memcpy(&addr.sin6_addr, a, 16);
            found = true;
          }
          if (found && x) {
            return true;
          }
        }
        i = v + ((len + 3) & ~3);
      }
      return found;
    }

    // ───────────── tunnel to one device ─────────────

    enum : uint8_t {
      F_PING = 1,
      F_PONG = 2,
      F_CLOSE = 3,
      F_UDP = 0x10,
      F_BURST = 0x11,
      F_SEG = 0x20,
      F_ACK = 0x21,
      F_RST = 0x22,
    };

    constexpr int MSS = 1150;
    constexpr double MAX_WND = 256;
    constexpr uint32_t MAX_RECV_BUF = 1024;

    int u16(const uint8_t *b) {
      return (b[0] << 8) | b[1];
    }

    uint32_t u32(const uint8_t *b) {
      return ((uint32_t) b[0] << 24) | ((uint32_t) b[1] << 16) | ((uint32_t) b[2] << 8) | b[3];
    }

    void p16(uint8_t *b, int v) {
      b[0] = (uint8_t) (v >> 8);
      b[1] = (uint8_t) v;
    }

    void p32(uint8_t *b, uint32_t v) {
      for (int i = 0; i < 4; i++) {
        b[i] = (uint8_t) (v >> (24 - 8 * i));
      }
    }

    void p64(uint8_t *b, int64_t v) {
      for (int i = 0; i < 8; i++) {
        b[i] = (uint8_t) (v >> (56 - 8 * i));
      }
    }

    int64_t g64(const uint8_t *b) {
      int64_t v = 0;
      for (int i = 0; i < 8; i++) {
        v = (v << 8) | b[i];
      }
      return v;
    }

    void receive_timeout(int fd, int ms) {
      timeval tv {ms / 1000, (ms % 1000) * 1000};
      setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    }

    void buffers(int fd, int recv, int send) {
      setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &recv, sizeof(recv));
      setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &send, sizeof(send));
    }

    int connect_local(int type, int port) {
      int fd = socket(AF_INET, type | SOCK_CLOEXEC, 0);
      if (fd < 0) {
        return -1;
      }
      sockaddr_in a {};
      a.sin_family = AF_INET;
      a.sin_port = htons((uint16_t) port);
      a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
      if (connect(fd, (sockaddr *) &a, sizeof(a)) != 0) {
        close(fd);
        return -1;
      }
      return fd;
    }

    class tunnel_t: public std::enable_shared_from_this<tunnel_t> {
      /** One TCP connection of the device, made reliable over the tunnel. */
      class stream_t: public std::enable_shared_from_this<stream_t> {
      public:
        stream_t(tunnel_t &t, int sid, int port):
            t {t},
            sid {sid},
            port {port} {
        }

        ~stream_t() {
          if (fd >= 0) {
            close(fd);
          }
        }

        void start() {
          std::thread([self = shared_from_this(), tun = t.shared_from_this()] { self->open(); }).detach();
        }

        void on_ack(uint32_t next, uint32_t sack) {
          {
            std::lock_guard lg {send_mutex};
            auto now = now_ms();
            for (auto it = unacked.begin(); it != unacked.end();) {
              auto k = it->first;
              if (k < next || (k > next && k - next - 1 < 32 && (sack & (1u << (k - next - 1))))) {
                if (it->second.tries == 1) {
                  t.rtt(now - it->second.at);
                }
                if (cwnd < MAX_WND) {
                  cwnd += cwnd < 64 ? 1 : 4.0 / cwnd;  // quick at first, slower when large
                }
                if (fin_sent && k == fin_seq) {
                  fin_acked = true;
                }
                it = unacked.erase(it);
              } else {
                ++it;
              }
            }
            // a gap: later ones arrived, earlier ones did not. Send those again once a round trip has passed.
            if (sack) {
              int hi = 31;
              while (hi >= 0 && !(sack & (1u << hi))) {
                hi--;
              }
              uint32_t top = next + 1 + (uint32_t) hi;
              auto srtt = t.srtt.load();
              auto wait = (long long) std::max(10.0, (srtt < 0 ? 50 : srtt) * 1.25);
              bool any = false;
              for (auto &[k, s] : unacked) {
                if (k >= top) {
                  break;
                }
                if (now - s.at < wait) {
                  continue;
                }
                s.at = now;
                s.tries++;
                t.send(s.frame.data(), s.frame.size());
                any = true;
              }
              if (any) {
                cut(now, 8);
              }
            }
          }
          send_cv.notify_all();
          maybe_end();
        }

        void on_seg(uint32_t seq, uint8_t flags, bytes data) {
          {
            std::lock_guard lg {recv_mutex};
            if (seq >= recv_next && seq < recv_next + MAX_RECV_BUF) {
              if (seq == recv_next && out_bytes > (4 << 20)) {
                return;  // the host is slower than the network: not confirmed, so it comes again later
              }
              early.try_emplace(seq, flags, std::move(data));
              for (auto it = early.find(recv_next); it != early.end(); it = early.find(recv_next)) {
                auto [f, d] = std::move(it->second);
                early.erase(it);
                recv_next++;
                if (f & 1) {
                  continue;  // SYN
                }
                std::lock_guard ol {out_mutex};
                if (!d.empty()) {
                  out_bytes += (long long) d.size();
                  out.push_back(std::move(d));
                }
                if (f & 2) {
                  fin_recv = true;
                  out_end = true;
                }
              }
              out_cv.notify_all();
            }
            // confirm at once for gaps, the end and every fourth one; otherwise within 10 ms (fewer packets upwards)
            if (!early.empty() || (flags & 2) || ++since_ack >= 4 || seq + 1 < recv_next) {
              send_ack_locked();
            } else {
              ack_pending = true;
            }
          }
          maybe_end();
        }

        void tick(long long now, int rto) {
          if (ack_pending) {
            std::lock_guard lg {recv_mutex};
            send_ack_locked();
          }
          if (dead) {
            return;
          }
          bool lost = false;
          {
            std::lock_guard lg {send_mutex};
            for (auto &[k, s] : unacked) {
              if (now - s.at < (long long) rto * std::min(8, 1 << std::min(3, s.tries - 1))) {
                continue;
              }
              if (s.tries > 40) {
                lost = true;
                break;
              }
              s.at = now;
              s.tries++;
              t.send(s.frame.data(), s.frame.size());
              cut(now, 4);
            }
          }
          if (lost) {
            BOOST_LOG(info) << "PlayNow P2P: no answer on connection "sv << sid;
            abort(true);
          }
        }

        void abort(bool tell) {
          if (dead.exchange(true)) {
            return;
          }
          if (tell) {
            t.send_rst(sid);
          }
          finish();
        }

      private:
        struct seg_t {
          bytes frame;
          long long at;
          int tries;
        };

        void finish() {
          t.forget(sid);
          send_cv.notify_all();
          out_cv.notify_all();
          int f = fd;
          if (f >= 0) {
            shutdown(f, SHUT_RDWR);
          }
        }

        /** Halve the window, once per round trip. */
        void cut(long long now, double low) {
          if ((double) (now - last_cut) > std::max(20.0, t.srtt.load())) {
            cwnd = std::max(low, cwnd / 2);
            last_cut = now;
          }
        }

        void open() {
          if (port == 0) {
            bench();
            return;
          }
          int f = connect_local(SOCK_STREAM, port);
          if (f < 0) {
            BOOST_LOG(warning) << "PlayNow P2P: the host does not answer on port "sv << port;
            abort(true);
            return;
          }
          int one = 1;
          setsockopt(f, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
          fd = f;
          if (dead) {
            shutdown(f, SHUT_RDWR);
            return;
          }
          std::thread([self = shared_from_this(), tun = t.shared_from_this()] { self->writer(); }).detach();
          bytes buf(MSS);
          while (!dead) {
            auto n = recv(f, buf.data(), buf.size(), 0);
            if (n < 0 && errno == EINTR) {
              continue;
            }
            if (n < 0) {
              abort(true);
              return;
            }
            if (n == 0) {
              break;
            }
            if (!push(0, buf.data(), (size_t) n)) {
              return;
            }
          }
          push(2, nullptr, 0);
        }

        /** Speed test: the first 8 bytes say how many bytes to send. */
        void bench() {
          bytes head;
          while (!dead && head.size() < 8) {
            bytes d;
            if (!take(d, 15000)) {
              abort(true);
              return;
            }
            head.insert(head.end(), d.begin(), d.end());
          }
          if (head.size() < 8) {
            return;
          }
          auto want = std::clamp<int64_t>(g64(head.data()), 0, 512LL << 20);
          auto chunk = random_bytes(MSS);
          for (int64_t sent = 0; sent < want && !dead; sent += MSS) {
            if (!push(0, chunk.data(), (size_t) std::min<int64_t>(MSS, want - sent))) {
              return;
            }
          }
          push(2, nullptr, 0);
        }

        /** Next received block. False at the end, on a timeout or when closed. */
        bool take(bytes &d, int ms) {
          std::unique_lock ul {out_mutex};
          if (!out_cv.wait_for(ul, std::chrono::milliseconds(ms), [&] { return dead || !out.empty() || out_end; }) || out.empty()) {
            return false;
          }
          d = std::move(out.front());
          out.pop_front();
          out_bytes -= (long long) d.size();
          return true;
        }

        void writer() {
          while (!dead) {
            bytes d;
            if (!take(d, 1000)) {
              std::unique_lock ul {out_mutex};
              if (out_end && out.empty()) {
                shutdown(fd, SHUT_WR);
                return;
              }
              continue;
            }
            for (size_t off = 0; off < d.size();) {
              auto n = ::send(fd, d.data() + off, d.size() - off, MSG_NOSIGNAL);
              if (n < 0 && errno == EINTR) {
                continue;
              }
              if (n <= 0) {
                abort(true);
                return;
              }
              off += (size_t) n;
            }
          }
        }

        /** Number a block and send it. Waits while the window is full. */
        bool push(uint8_t flags, const uint8_t *data, size_t len) {
          std::unique_lock ul {send_mutex};
          while (!dead && unacked.size() >= (size_t) cwnd) {
            send_cv.wait_for(ul, 200ms);
          }
          if (dead) {
            return false;
          }
          uint32_t seq = next_seq++;
          bytes f(8 + len);
          f[0] = F_SEG;
          p16(&f[1], sid);
          p32(&f[3], seq);
          f[7] = flags;
          if (len) {
            std::memcpy(&f[8], data, len);
          }
          if (flags & 2) {
            fin_sent = true;
            fin_seq = seq;
          }
          t.send(f.data(), f.size());
          unacked.emplace(seq, seg_t {std::move(f), now_ms(), 1});
          return true;
        }

        void send_ack_locked() {
          uint32_t sack = 0;
          for (uint32_t i = 0; i < 32; i++) {
            if (early.contains(recv_next + 1 + i)) {
              sack |= 1u << i;
            }
          }
          uint8_t a[11];
          a[0] = F_ACK;
          p16(a + 1, sid);
          p32(a + 3, recv_next);
          p32(a + 7, sack);
          since_ack = 0;
          ack_pending = false;
          t.send(a, sizeof(a));
        }

        void maybe_end() {
          bool end;
          {
            std::lock_guard lg {send_mutex};
            end = fin_sent && fin_acked && fin_recv;
          }
          if (!end || dead || ending.exchange(true)) {
            return;
          }
          // both sides are done: free the place at once (at most 64 connections), let the writer hand over what is left
          t.forget(sid);
          std::thread([self = shared_from_this(), tun = t.shared_from_this()] {
            for (int i = 0; i < 50 && self->out_bytes > 0; i++) {
              std::this_thread::sleep_for(20ms);
            }
            std::this_thread::sleep_for(200ms);
            self->abort(false);
          }).detach();
        }

        tunnel_t &t;
        const int sid, port;
        std::atomic<int> fd {-1};
        std::atomic<bool> dead {false}, ending {false};

        std::mutex send_mutex;
        std::condition_variable send_cv;
        std::map<uint32_t, seg_t> unacked;
        uint32_t next_seq = 1;  // 0 is the device's SYN
        double cwnd = 32;
        long long last_cut = 0;
        bool fin_sent = false, fin_acked = false;
        uint32_t fin_seq = 0;

        std::mutex recv_mutex;
        uint32_t recv_next = 0;
        std::map<uint32_t, std::pair<uint8_t, bytes>> early;
        int since_ack = 0;
        std::atomic<bool> ack_pending {false};
        std::atomic<bool> fin_recv {false};

        std::mutex out_mutex;
        std::condition_variable out_cv;
        std::deque<bytes> out;
        std::atomic<long long> out_bytes {0};
        bool out_end = false;
      };

      /** One streaming UDP port of the host. Never repeated, so there is no extra delay. */
      struct forward_t {
        int port, fd;
        std::atomic<long long> last_use {now_ms()};
        std::atomic<bool> dead {false};

        forward_t(int port, int fd):
            port {port},
            fd {fd} {
        }

        ~forward_t() {
          close(fd);
        }
      };

    public:
      explicit tunnel_t(std::string id):
          id {std::move(id)} {
        sock = socket(AF_INET6, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        if (sock < 0) {
          throw std::runtime_error("no UDP socket (IPv6 switched off?)");
        }
        int off = 0;
        setsockopt(sock, IPPROTO_IPV6, IPV6_V6ONLY, &off, sizeof(off));
        buffers(sock, 4 << 20, 4 << 20);
        sockaddr_in6 any {};
        any.sin6_family = AF_INET6;
        any.sin6_addr = in6addr_any;
        socklen_t len = sizeof(any);
        if (bind(sock, (sockaddr *) &any, sizeof(any)) != 0 || getsockname(sock, (sockaddr *) &any, &len) != 0) {
          close(sock);
          throw std::runtime_error("no UDP port");
        }
        local_port = ntohs(any.sin6_port);
      }

      ~tunnel_t() {
        close(sock);
      }

      /** Addresses to offer. Call it before start(). */
      std::vector<std::string> gather(int ms) {
        auto mine = local_addresses();
        std::vector<std::string> list;
        for (auto a : mine) {
          a.sin6_port = htons((uint16_t) local_port);
          list.push_back(ep_text(a));
        }
        std::set<std::string> asked;
        for (auto &[host, port] : STUN) {
          sockaddr_in6 to;
          if (!resolve_v4(host, port, to)) {
            continue;
          }
          auto id = random_bytes(12);
          uint8_t req[20] {0, 1, 0, 0, 0x21, 0x12, 0xA4, 0x42};
          std::memcpy(req + 8, id.data(), 12);
          asked.emplace((const char *) id.data(), 12);
          for (int i = 0; i < 2; i++) {
            sendto(sock, req, sizeof(req), 0, (sockaddr *) &to, sizeof(to));
          }
        }
        receive_timeout(sock, 50);
        auto want = asked.size();
        std::vector<sockaddr_in6> outside;
        for (auto end = now_ms() + ms; now_ms() < end && outside.size() < want;) {
          uint8_t buf[2048];
          auto n = recv(sock, buf, sizeof(buf), 0);
          std::string tid;
          sockaddr_in6 a;
          if (n > 0 && stun_parse(buf, (int) n, tid, a) && asked.erase(tid)) {
            outside.push_back(a);
          }
        }
        std::set<int> ports;
        for (auto &a : outside) {
          ports.insert(a.sin6_port);
          auto text = ep_text(a);
          if (std::find(list.begin(), list.end(), text) == list.end()) {
            list.push_back(text);
          }
          if (public_ip.empty() && is_v4(a)) {
            public_ip = ip_text(a);
          }
        }
        bool direct = std::any_of(mine.begin(), mine.end(), [&](auto &a) { return ip_text(a) == public_ip; });
        nat = outside.empty() ? "unknown" : ports.size() > 1 ? "symmetric" : direct ? "open" : "cone";
        return list;
      }

      void start(const bytes &key, const std::vector<std::string> &candidates, std::set<int> tcp, std::set<int> udp) {
        enc = std::make_unique<gcm_t>(key, true);
        dec = std::make_unique<gcm_t>(key, false);
        tcp_ports = std::move(tcp);
        udp_ports = std::move(udp);
        for (auto &c : candidates) {
          sockaddr_in6 a;
          if (remote.size() < 16 && parse_ep(c, a)) {
            remote.push_back(a);
          }
        }
        last_recv = now_ms();
        probe_until = now_ms() + 20000;
        receive_timeout(sock, 250);
        std::thread([self = shared_from_this()] { self->receive(); }).detach();
        std::thread([self = shared_from_this()] { self->tick(); }).detach();
      }

      void close_tunnel() {
        if (dead) {
          return;
        }
        uint8_t c = F_CLOSE;
        send(&c, 1);
        if (dead.exchange(true)) {
          return;
        }
        std::vector<std::shared_ptr<stream_t>> all;
        {
          std::lock_guard lg {map_mutex};
          for (auto &[k, s] : streams) {
            all.push_back(s);
          }
          for (auto &[k, f] : forwards) {
            f->dead = true;
          }
          forwards.clear();
        }
        for (auto &s : all) {
          s->abort(false);
        }
        BOOST_LOG(info) << "PlayNow P2P: "sv << peer_name << " disconnected"sv;
      }

      nlohmann::json describe() {
        std::string where, kind = "searching";
        {
          std::lock_guard lg {path_mutex};
          if (has_path) {
            where = ep_text(path);
            kind = !is_v4(path) ? "ipv6" : is_public_v4(ip_text(path)) ? "internet" : "lan";
          }
        }
        auto ms = srtt.load();
        return {{"name", peer_name}, {"path", where}, {"kind", kind}, {"ms", ms < 0 ? -1 : (int) std::lround(ms)}, {"in", bytes_in.load()}, {"out", bytes_out.load()}};
      }

      bool connected() {
        std::lock_guard lg {path_mutex};
        return has_path && !dead;
      }

      const std::string id;
      std::string peer_name, nat = "unknown", public_ip;
      std::atomic<bool> dead {false};

    private:
      friend class stream_t;

      void send(const uint8_t *frame, size_t len) {
        sockaddr_in6 to;
        {
          std::lock_guard lg {path_mutex};
          if (!has_path) {
            return;
          }
          to = path;
        }
        send_to(frame, len, to);
      }

      void send_to(const uint8_t *frame, size_t len, const sockaddr_in6 &to) {
        if (dead || !enc) {
          return;
        }
        bytes pkt(10 + len + 16);
        pkt[0] = 0x50;
        pkt[1] = 1;
        {
          std::lock_guard lg {enc_mutex};
          p64(&pkt[2], ++counter);
          uint8_t nonce[12] {0, 0, 0, 2};  // computer → device
          std::memcpy(nonce + 4, &pkt[2], 8);
          if (!enc->encrypt(nonce, frame, (int) len, pkt.data(), 10, &pkt[10])) {
            return;
          }
        }
        if (sendto(sock, pkt.data(), pkt.size(), MSG_NOSIGNAL, (const sockaddr *) &to, sizeof(to)) > 0) {
          bytes_out += (long long) pkt.size();
        }
      }

      void send_udp(int port, const uint8_t *data, size_t len) {
        bytes b(3 + len);
        b[0] = F_UDP;
        p16(&b[1], port);
        std::memcpy(&b[3], data, len);
        send(b.data(), b.size());
      }

      void send_rst(int sid) {
        uint8_t r[3] {F_RST};
        p16(r + 1, sid);
        send(r, 3);
      }

      void rtt(long long ms) {
        if (ms < 0 || ms > 10000) {
          return;
        }
        auto s = srtt.load();
        srtt = s < 0 ? (double) ms : s * 0.85 + (double) ms * 0.15;
      }

      void forget(int sid) {
        std::lock_guard lg {map_mutex};
        streams.erase(sid);
      }

      std::shared_ptr<stream_t> stream(int sid) {
        std::lock_guard lg {map_mutex};
        auto it = streams.find(sid);
        return it == streams.end() ? nullptr : it->second;
      }

      void receive() {
        bytes buf(65536), plain(65536);
        uint8_t nonce[12] {0, 0, 0, 1};  // device → computer
        while (!dead) {
          sockaddr_in6 from {};
          socklen_t fl = sizeof(from);
          auto n = recvfrom(sock, buf.data(), buf.size(), 0, (sockaddr *) &from, &fl);
          if (n < 26 || buf[0] != 0x50 || buf[1] != 1) {
            continue;
          }
          std::memcpy(nonce + 4, &buf[2], 8);
          auto ctr = g64(&buf[2]);
          if (!dec->decrypt(nonce, &buf[10], (int) n - 10, buf.data(), 10, plain.data()) || !replay.check(ctr)) {
            continue;
          }
          last_recv = now_ms();
          bytes_in += n;
          if (ctr > newest) {
            newest = ctr;
            bool found = false;
            {
              std::lock_guard lg {path_mutex};
              if (!has_path || !same(path, from)) {
                found = !has_path;
                path = from;
                has_path = true;
              }
            }
            if (found) {
              BOOST_LOG(info) << "PlayNow P2P: "sv << peer_name << " connected"sv;
            }
          }
          handle(plain.data(), (int) n - 26);
        }
      }

      void handle(const uint8_t *f, int len) {
        if (len < 1) {
          return;
        }
        switch (f[0]) {
          case F_PING:
            if (len >= 9) {
              uint8_t r[9] {F_PONG};
              std::memcpy(r + 1, f + 1, 8);
              send(r, 9);
            }
            break;
          case F_PONG:
            if (len >= 9) {
              rtt(now_ms() - g64(f + 1));
            }
            break;
          case F_CLOSE:
            close_tunnel();
            break;
          case F_UDP:
            {
              if (len < 3) {
                return;
              }
              int port = u16(f + 1);
              if (port == 0) {
                send(f, (size_t) len);  // speed test: sent back as it is
                return;
              }
              if (!udp_ports.contains(port)) {
                return;
              }
              if (auto fw = forward(port)) {
                fw->last_use = now_ms();
                ::send(fw->fd, f + 3, (size_t) len - 3, MSG_NOSIGNAL | MSG_DONTWAIT);
              }
              break;
            }
          case F_BURST:
            {
              if (len < 11 || bursting.exchange(true)) {
                return;
              }
              int count = (int) std::min(u32(f + 1), 200000u), size = std::clamp(u16(f + 5), 16, 1400), pps = (int) std::clamp(u32(f + 7), 1u, 50000u);
              std::thread([self = shared_from_this(), count, size, pps] {
                self->burst(count, size, pps);
                self->bursting = false;
              }).detach();
              break;
            }
          case F_SEG:
            {
              if (len < 8) {
                return;
              }
              int sid = u16(f + 1);
              uint32_t seq = u32(f + 3);
              uint8_t flags = f[7];
              auto st = stream(sid);
              if (!st) {
                int port = len >= 10 ? u16(f + 8) : -1;
                bool room;
                {
                  std::lock_guard lg {map_mutex};
                  room = streams.size() < 64;
                }
                if (!(flags & 1) || seq != 0 || !room || (port != 0 && !tcp_ports.contains(port))) {
                  send_rst(sid);
                  return;
                }
                st = std::make_shared<stream_t>(*this, sid, port);
                {
                  std::lock_guard lg {map_mutex};
                  streams[sid] = st;
                }
                st->start();
              }
              st->on_seg(seq, flags, bytes(f + 8, f + len));
              break;
            }
          case F_ACK:
            if (len >= 11) {
              if (auto st = stream(u16(f + 1))) {
                st->on_ack(u32(f + 3), u32(f + 7));
              }
            }
            break;
          case F_RST:
            if (len >= 3) {
              if (auto st = stream(u16(f + 1))) {
                st->abort(false);
              }
            }
            break;
          default:
            break;
        }
      }

      std::shared_ptr<forward_t> forward(int port) {
        std::lock_guard lg {map_mutex};
        auto it = forwards.find(port);
        if (it != forwards.end()) {
          return it->second;
        }
        int fd = connect_local(SOCK_DGRAM, port);
        if (fd < 0) {
          return nullptr;
        }
        buffers(fd, 4 << 20, 1 << 20);
        receive_timeout(fd, 250);
        auto fw = std::make_shared<forward_t>(port, fd);
        forwards[port] = fw;
        std::thread([self = shared_from_this(), fw] {
          bytes buf(65536);
          while (!self->dead && !fw->dead) {
            auto n = recv(fw->fd, buf.data(), buf.size(), 0);
            if (n > 0) {
              fw->last_use = now_ms();
              self->send_udp(fw->port, buf.data(), (size_t) n);
            } else if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
              std::this_thread::sleep_for(5ms);  // the port is not open yet (ECONNREFUSED)
            }
          }
        }).detach();
        return fw;
      }

      void burst(int count, int size, int pps) {
        bytes b(3 + (size_t) size);
        b[0] = F_UDP;
        auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < count && !dead; i++) {
          p32(&b[3], (uint32_t) i);
          p64(&b[7], now_ms());
          send(b.data(), b.size());
          std::this_thread::sleep_until(start + std::chrono::microseconds((long long) (i + 1) * 1000000 / pps));
        }
      }

      void tick() {
        long long last_ping = 0, last_probe = 0;
        uint8_t ping[9] {F_PING};
        while (!dead) {
          std::this_thread::sleep_for(10ms);
          auto now = now_ms();
          bool found = connected();
          if (!found && now < probe_until && now - last_probe >= 100) {
            last_probe = now;
            p64(ping + 1, now);
            for (auto &r : remote) {
              send_to(ping, 9, r);
            }
          } else if (found && now - last_ping >= 2000) {
            last_ping = now;
            p64(ping + 1, now);
            send(ping, 9);
          }
          if (!found && now >= probe_until) {
            BOOST_LOG(warning) << "PlayNow P2P: no way through to "sv << peer_name << " (both networks block direct connections?)"sv;
            close_tunnel();
            break;
          }
          if (now - last_recv > 30000) {
            BOOST_LOG(info) << "PlayNow P2P: nothing from "sv << peer_name << " for 30 seconds"sv;
            close_tunnel();
            break;
          }
          std::vector<std::shared_ptr<stream_t>> all;
          {
            std::lock_guard lg {map_mutex};
            for (auto &[k, s] : streams) {
              all.push_back(s);
            }
            std::erase_if(forwards, [&](auto &kv) {
              bool old = now - kv.second->last_use > 120000;
              if (old) {
                kv.second->dead = true;
              }
              return old;
            });
          }
          auto s = srtt.load();
          int rto = (int) std::clamp(s < 0 ? 300.0 : s * 2 + 40, 60.0, 1500.0);
          for (auto &st : all) {
            st->tick(now, rto);
          }
        }
      }

      int sock = -1, local_port = 0;
      std::unique_ptr<gcm_t> enc, dec;
      std::mutex enc_mutex;
      int64_t counter = 0, newest = -1;
      replay_t replay;
      std::mutex path_mutex;
      sockaddr_in6 path {};
      bool has_path = false;
      std::vector<sockaddr_in6> remote;
      std::set<int> tcp_ports, udp_ports;
      std::atomic<long long> last_recv {0};
      long long probe_until = 0;
      std::atomic<double> srtt {-1};
      std::atomic<long long> bytes_in {0}, bytes_out {0};
      std::atomic<bool> bursting {false};
      std::mutex map_mutex;
      std::map<int, std::shared_ptr<stream_t>> streams;
      std::map<int, std::shared_ptr<forward_t>> forwards;
    };

    // ───────────── relay: a very small MQTT 3.1.1 client over TLS (QoS 0) ─────────────

    constexpr std::array<std::pair<const char *, const char *>, 2> RELAYS {{{"broker.emqx.io", "8883"}, {"broker.hivemq.com", "8883"}}};

    class relay_t {
    public:
      relay_t(const char *host, const char *port):
          host {host} {
        wake = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
        try {
          connect_tls(port);
          hello();
        } catch (...) {
          release();
          throw;
        }
      }

      ~relay_t() {
        release();
      }

      void subscribe(const std::string &topic) {
        std::string b;
        b += (char) 0;
        b += (char) 1;
        str(b, topic);
        b += (char) 0;
        queue(0x82, b);
      }

      void publish(const std::string &topic, const std::string &payload, bool retain) {
        std::string b;
        str(b, topic);
        b += payload;
        queue(retain ? 0x31 : 0x30, b);
      }

      /** Reads and writes until stop() is true or the connection is lost. idle is called about once a second. */
      void run(const std::function<bool()> &stop, const std::function<void(const std::string &, const std::string &)> &message, const std::function<void()> &idle) {
        auto last_ping = now_ms(), last_in = now_ms(), last_idle = now_ms();
        while (!stop()) {
          flush();
          pollfd p[2] {{fd, POLLIN, 0}, {wake, POLLIN, 0}};
          if (SSL_pending(ssl) == 0) {
            poll(p, 2, 500);
          }
          if (p[1].revents) {
            uint64_t x;
            [[maybe_unused]] auto r = read(wake, &x, 8);
          }
          if (fill()) {
            last_in = now_ms();
          }
          std::string body;
          for (int head; (head = packet(body)) >= 0;) {
            if ((head & 0xF0) != 0x30 || body.size() < 2) {
              continue;
            }
            size_t tl = (size_t) (((uint8_t) body[0] << 8) | (uint8_t) body[1]);
            if (body.size() >= 2 + tl) {
              message(body.substr(2, tl), body.substr(2 + tl));
            }
          }
          auto now = now_ms();
          if (now - last_ping > 30000) {
            last_ping = now;
            queue(0xC0, "");
          }
          if (now - last_in > 75000) {
            throw std::runtime_error("no answer");
          }
          if (now - last_idle > 1000) {
            last_idle = now;
            idle();
          }
        }
        flush();
      }

      /** Send what is waiting (also used when stopping). */
      void flush() {
        std::string all;
        {
          std::lock_guard lg {out_mutex};
          all.swap(out);
        }
        for (size_t off = 0; off < all.size();) {
          int n = SSL_write(ssl, all.data() + off, (int) (all.size() - off));
          if (n > 0) {
            off += (size_t) n;
            continue;
          }
          wait_io(SSL_get_error(ssl, n), 5000);
        }
      }

      const std::string host;

    private:
      static void str(std::string &b, const std::string &s) {
        b += (char) (s.size() >> 8);
        b += (char) (s.size() & 0xFF);
        b += s;
      }

      void queue(int head, const std::string &body) {
        std::string p;
        p += (char) head;
        size_t n = body.size();
        do {
          auto d = (uint8_t) (n % 128);
          n /= 128;
          p += (char) (n > 0 ? d | 128 : d);
        } while (n > 0);
        {
          std::lock_guard lg {out_mutex};
          out += p + body;
        }
        uint64_t one = 1;
        [[maybe_unused]] auto r = write(wake, &one, 8);
      }

      void wait_io(int err, int ms) {
        if (err != SSL_ERROR_WANT_READ && err != SSL_ERROR_WANT_WRITE) {
          throw std::runtime_error("connection lost");
        }
        pollfd p {fd, (short) (err == SSL_ERROR_WANT_READ ? POLLIN : POLLOUT), 0};
        if (poll(&p, 1, ms) <= 0) {
          throw std::runtime_error("timed out");
        }
      }

      void connect_tls(const char *port) {
        addrinfo hints {}, *res = nullptr;
        hints.ai_socktype = SOCK_STREAM;
        if (getaddrinfo(host.c_str(), port, &hints, &res) != 0 || !res) {
          throw std::runtime_error("name not found");
        }
        for (auto a = res; a; a = a->ai_next) {
          fd = socket(a->ai_family, a->ai_socktype | SOCK_CLOEXEC | SOCK_NONBLOCK, a->ai_protocol);
          if (fd < 0) {
            continue;
          }
          int err = 0;
          socklen_t el = sizeof(err);
          pollfd p {fd, POLLOUT, 0};
          if (connect(fd, a->ai_addr, a->ai_addrlen) == 0 ||
              (errno == EINPROGRESS && poll(&p, 1, 6000) == 1 && getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) == 0 && err == 0)) {
            break;
          }
          close(fd);
          fd = -1;
        }
        freeaddrinfo(res);
        if (fd < 0) {
          throw std::runtime_error("no connection");
        }
        ctx = SSL_CTX_new(TLS_client_method());
        SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION);
        SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, nullptr);
        auto ca = linux_host::ca_bundle();
        if (ca.empty() || SSL_CTX_load_verify_locations(ctx, ca.c_str(), nullptr) != 1) {
          SSL_CTX_set_default_verify_paths(ctx);
        }
        SSL_CTX_set_mode(ctx, SSL_MODE_ENABLE_PARTIAL_WRITE | SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER);
        ssl = SSL_new(ctx);
        SSL_set_fd(ssl, fd);
        SSL_set_tlsext_host_name(ssl, host.c_str());
        SSL_set1_host(ssl, host.c_str());
        for (int n; (n = SSL_connect(ssl)) != 1;) {
          int e = SSL_get_error(ssl, n);
          if (e == SSL_ERROR_SSL && SSL_get_verify_result(ssl) != X509_V_OK) {
            throw std::runtime_error("its certificate could not be checked");
          }
          wait_io(e, 8000);
        }
      }

      void hello() {
        std::string b {"\0\4MQTT\4\2\0\x3C", 10};
        auto r = random_bytes(8);
        std::string name = "pn-";
        for (auto x : r) {
          static const char *hex = "0123456789abcdef";
          name += hex[x >> 4];
          name += hex[x & 15];
        }
        str(b, name);
        queue(0x10, b);
        flush();
        std::string body;
        for (auto end = now_ms() + 8000; now_ms() < end;) {
          int head = packet(body);
          if (head >= 0) {
            if ((head & 0xF0) == 0x20 && body.size() >= 2 && body[1] == 0) {
              return;
            }
            break;
          }
          if (!fill()) {
            pollfd p {fd, POLLIN, 0};
            poll(&p, 1, 500);
          }
        }
        throw std::runtime_error("refused");
      }

      bool fill() {
        char buf[8192];
        bool any = false;
        for (int n;; any = true) {
          n = SSL_read(ssl, buf, sizeof(buf));
          if (n <= 0) {
            int e = SSL_get_error(ssl, n);
            if (e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE) {
              return any;
            }
            throw std::runtime_error("connection lost");
          }
          in.append(buf, (size_t) n);
          if (in.size() > (1 << 20)) {
            throw std::runtime_error("too much data");
          }
        }
      }

      /** Next whole packet: its first byte, or -1. */
      int packet(std::string &body) {
        size_t len = 0, i = 1;
        int shift = 0;
        while (true) {
          if (i >= in.size() || shift > 21) {
            return -1;
          }
          auto d = (uint8_t) in[i++];
          len |= (size_t) (d & 127) << shift;
          shift += 7;
          if (!(d & 128)) {
            break;
          }
        }
        if (in.size() < i + len) {
          return -1;
        }
        int head = (uint8_t) in[0];
        body = in.substr(i, len);
        in.erase(0, i + len);
        return head;
      }

      void release() {
        if (ssl) {
          SSL_shutdown(ssl);
          SSL_free(ssl);
          ssl = nullptr;
        }
        if (ctx) {
          SSL_CTX_free(ctx);
          ctx = nullptr;
        }
        if (fd >= 0) {
          close(fd);
          fd = -1;
        }
        if (wake >= 0) {
          close(wake);
          wake = -1;
        }
      }

      int fd = -1, wake = -1;
      SSL_CTX *ctx = nullptr;
      SSL *ssl = nullptr;
      std::string in, out;
      std::mutex out_mutex;
    };

    // ───────────── the agent ─────────────

    struct agent_t {
      std::string code;
      bytes key;
      std::string topic;
      std::atomic<bool> stop {false};
      std::atomic<bool> erase_presence {false};
      std::vector<std::thread> threads;

      std::mutex m;
      std::map<std::string, std::shared_ptr<relay_t>> live;
      std::map<std::string, long long> seen;
      std::vector<std::shared_ptr<tunnel_t>> tunnels;
      std::string nat = "unknown", public_ip, last_error;
    };

    std::mutex agent_mutex;
    std::shared_ptr<agent_t> agent;
    std::atomic<bool> watching {false};
    std::thread watcher;

    fs::path file() {
      return platf::appdata() / "playnow-p2p.json";
    }

    bool save(bool on, const std::string &code) {
      auto tmp = file();
      tmp += ".tmp";
      auto old = umask(077);  // the code is a secret
      bool ok;
      {
        std::ofstream out(tmp, std::ios::trunc);
        out << nlohmann::json {{"on", on}, {"code", code}}.dump(2);
        ok = (bool) out;
      }
      umask(old);
      std::error_code ec;
      if (ok) {
        fs::rename(tmp, file(), ec);
      }
      return ok && !ec;
    }

    std::string presence(agent_t &a) {
      nlohmann::json lan = nlohmann::json::array();
      for (auto &x : local_addresses()) {
        auto ip = ip_text(x);
        if (is_v4(x) && !is_public_v4(ip) && !ip.starts_with("100.")) {
          lan.push_back(ip);
        }
      }
      nlohmann::json j {{"t", "pc"}, {"name", config::nvhttp.sunshine_name}, {"uuid", http::unique_id}, {"v", PROJECT_VERSION}, {"port", net::map_port(0)}, {"lan", lan}, {"ts", tailscale_ip()}, {"ext", ""}, {"upnp", false}, {"cgnat", false}, {"at", unix_now()}};
      std::lock_guard lg {a.m};
      j["nat"] = a.nat;
      j["pub"] = a.public_ip;
      return seal(a.key, j.dump());
    }

    void probe(agent_t &a) {
      try {
        tunnel_t t {"probe"};
        t.gather(1500);
        std::lock_guard lg {a.m};
        a.nat = t.nat;
        a.public_ip = t.public_ip;
      } catch (const std::exception &e) {
        BOOST_LOG(warning) << "PlayNow P2P: "sv << e.what();
      }
    }

    void on_message(const std::shared_ptr<agent_t> &a, const std::shared_ptr<relay_t> &from, const std::string &payload) {
      std::string text;
      if (payload.size() > 16384 || !unseal(a->key, payload, text)) {
        return;  // not made with this code
      }
      auto o = nlohmann::json::parse(text, nullptr, false);
      if (!o.is_object()) {
        return;
      }
      auto get = [&](const char *k) { return o.contains(k) && o[k].is_string() ? o[k].get<std::string>() : std::string {}; };
      auto kind = get("t"), id = get("id");
      if ((kind != "offer" && kind != "who") || id.empty() || id.size() > 40 ||
          !std::all_of(id.begin(), id.end(), [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '-'; })) {
        return;
      }
      auto at = o.contains("at") && o["at"].is_number() ? o["at"].get<double>() : 0;
      if (std::abs((double) unix_now() - at) > 120) {
        return;  // an old message sent again
      }
      {
        std::lock_guard lg {a->m};
        std::erase_if(a->seen, [](auto &kv) { return now_ms() - kv.second > 300000; });
        // "who" is answered on the relay that asked, an offer once
        if (!a->seen.emplace(kind == "who" ? id + "@" + from->host : id, now_ms()).second) {
          return;
        }
      }
      if (kind == "who") {
        from->publish(a->topic + "/" + id, presence(*a), false);
        return;
      }
      auto offer_nonce = unb64(get("n"));
      if (offer_nonce.size() != 16) {
        return;
      }
      std::vector<std::string> candidates;
      if (o.contains("c") && o["c"].is_array()) {
        for (auto &c : o["c"]) {
          if (c.is_string()) {
            candidates.push_back(c.get<std::string>());
          }
        }
      }
      auto t = std::make_shared<tunnel_t>(id);
      t->peer_name = get("name").substr(0, 60);
      if (t->peer_name.empty()) {
        t->peer_name = id;
      }
      BOOST_LOG(info) << "PlayNow P2P: "sv << t->peer_name << " asks to connect"sv;
      auto mine = t->gather(1200);
      auto answer_nonce = random_bytes(16);
      int bp = net::map_port(0);
      nlohmann::json reply {{"t", "answer"}, {"n", b64(answer_nonce)}, {"c", mine}, {"port", bp}, {"name", config::nvhttp.sunshine_name}, {"uuid", http::unique_id}, {"nat", t->nat}, {"v", PROJECT_VERSION}, {"at", unix_now()}};
      std::vector<std::shared_ptr<relay_t>> relays;
      std::shared_ptr<tunnel_t> oldest;
      {
        std::lock_guard lg {a->m};
        std::erase_if(a->tunnels, [](auto &x) { return x->dead.load(); });
        if (a->tunnels.size() >= 4) {
          oldest = a->tunnels.front();
          a->tunnels.erase(a->tunnels.begin());
        }
        a->tunnels.push_back(t);
        for (auto &[h, r] : a->live) {
          relays.push_back(r);
        }
      }
      if (oldest) {
        oldest->close_tunnel();
      }
      t->start(session_key(a->key, offer_nonce, answer_nonce), candidates, {bp - 5, bp, bp + 21}, {bp + 9, bp + 10, bp + 11});
      auto sealed = seal(a->key, reply.dump());
      for (auto &r : relays) {
        r->publish(a->topic + "/" + id, sealed, false);
      }
    }

    void listen(std::shared_ptr<agent_t> a, size_t index) {
      auto [host, port] = RELAYS[index];
      if (index == 0) {
        probe(*a);
      }
      while (!a->stop) {
        std::string error;
        try {
          auto r = std::make_shared<relay_t>(host, port);
          r->subscribe(a->topic);
          {
            std::lock_guard lg {a->m};
            a->live[host] = r;
            a->last_error.clear();
          }
          BOOST_LOG(info) << "PlayNow P2P: waiting at "sv << host;
          r->publish(a->topic + "/pc", presence(*a), true);
          auto last = now_ms();
          r->run([&] { return a->stop.load(); },
                 [&](const std::string &topic, const std::string &payload) {
                   if (topic == a->topic) {
                     std::thread([a, r, payload] {
                       try {
                         on_message(a, r, payload);
                       } catch (const std::exception &e) {
                         BOOST_LOG(warning) << "PlayNow P2P: "sv << e.what();
                       }
                     }).detach();
                   }
                 },
                 [&] {
                   if (now_ms() - last > 300000) {
                     last = now_ms();
                     if (index == 0) {
                       probe(*a);
                     }
                     r->publish(a->topic + "/pc", presence(*a), true);
                   }
                 });
          if (a->erase_presence) {
            r->publish(a->topic + "/pc", "", true);
            r->flush();
          }
        } catch (const std::exception &e) {
          error = std::string {host} + ": " + e.what();
          BOOST_LOG(info) << "PlayNow P2P relay "sv << error;
        }
        {
          std::lock_guard lg {a->m};
          a->live.erase(host);
          if (!error.empty()) {
            a->last_error = error;
          }
        }
        for (int i = 0; i < 50 && !a->stop; i++) {
          std::this_thread::sleep_for(100ms);
        }
      }
    }

    void stop_agent(bool erase) {
      std::shared_ptr<agent_t> a;
      {
        std::lock_guard lg {agent_mutex};
        a.swap(agent);
      }
      if (!a) {
        return;
      }
      a->erase_presence = erase;
      a->stop = true;
      for (auto &t : a->threads) {
        t.join();
      }
      std::vector<std::shared_ptr<tunnel_t>> tunnels;
      {
        std::lock_guard lg {a->m};
        tunnels.swap(a->tunnels);
      }
      for (auto &t : tunnels) {
        t->close_tunnel();
      }
      BOOST_LOG(info) << "PlayNow P2P: off"sv;
    }

    /** Make the agent match the settings file. */
    void apply() {
      auto s = saved();
      bool on = s["on"];
      std::string code = s["code"];
      std::string running;
      {
        std::lock_guard lg {agent_mutex};
        running = agent ? agent->code : "";
      }
      if ((on ? code : "") == running) {
        return;
      }
      stop_agent(true);
      auto secret = code_parse(code);
      if (!on || secret.empty()) {
        return;
      }
      auto a = std::make_shared<agent_t>();
      a->code = code;
      a->key = seal_key(secret);
      a->topic = topic_of(secret);
      for (size_t i = 0; i < RELAYS.size(); i++) {
        a->threads.emplace_back([a, i] { listen(a, i); });
      }
      std::lock_guard lg {agent_mutex};
      agent = a;
    }
  }  // namespace

  nlohmann::json saved() {
    nlohmann::json out {{"on", false}, {"code", ""}, {"link", ""}};
    std::ifstream in(file());
    if (in) {
      auto j = nlohmann::json::parse(in, nullptr, false);
      if (j.is_object()) {
        auto code = j.contains("code") && j["code"].is_string() ? code_parse(j["code"].get<std::string>()) : bytes {};
        if (!code.empty()) {
          auto text = code_format(code);
          out["code"] = text;
          std::erase(text, '-');
          out["link"] = "playnow://p2p?c=" + text;
          out["on"] = j.contains("on") && j["on"].is_boolean() && j["on"].get<bool>();
        }
      }
    }
    return out;
  }

  bool set(bool on) {
    std::string code = saved()["code"];
    if (code.empty()) {
      if (!on) {
        return true;
      }
      code = code_format(random_bytes(15));
    }
    return save(on, code);
  }

  bool renew() {
    bool on = saved()["on"];
    return save(on, code_format(random_bytes(15)));
  }

  nlohmann::json state() {
    auto j = saved();
    std::shared_ptr<agent_t> a;
    {
      std::lock_guard lg {agent_mutex};
      a = agent;
    }
    j["relays"] = nlohmann::json::array();
    j["devices"] = nlohmann::json::array();
    if (!a) {
      j["state"] = j["on"].get<bool>() ? "starting" : "off";
      return j;
    }
    std::lock_guard lg {a->m};
    int connected = 0;
    for (auto &t : a->tunnels) {
      if (!t->dead) {
        j["devices"].push_back(t->describe());
        connected += t->connected();
      }
    }
    for (auto &[h, r] : a->live) {
      j["relays"].push_back(h);
    }
    j["nat"] = a->nat;
    j["public_ip"] = a->public_ip;
    j["state"] = connected ? "connected" : !a->live.empty() ? "waiting" : a->last_error.empty() ? "starting" : "no-relay";
    if (a->live.empty() && !a->last_error.empty()) {
      j["error"] = a->last_error;
    }
    return j;
  }

  void start() {
    if (watching.exchange(true)) {
      return;
    }
    watcher = std::thread([] {
      std::string last;
      while (watching) {
        try {
          apply();
          // keep the status file up to date (without the numbers that change all the time)
          auto s = state();
          for (auto &d : s["devices"]) {
            d.erase("ms");
            d.erase("in");
            d.erase("out");
          }
          if (auto text = s.dump(); text != last) {
            last = text;
            refresh_status();
          }
        } catch (const std::exception &e) {
          BOOST_LOG(warning) << "PlayNow P2P: "sv << e.what();
        }
        for (int i = 0; i < 10 && watching; i++) {
          std::this_thread::sleep_for(100ms);
        }
      }
    });
  }

  void stop() {
    if (!watching.exchange(false)) {
      return;
    }
    watcher.join();
    stop_agent(false);
  }

  std::string self_test() {
    // fixed values, the same ones PlayNow for Windows and Android give for this code
    bytes secret(15);
    for (size_t i = 0; i < secret.size(); i++) {
      secret[i] = (uint8_t) (i * 17 + 3);
    }
    auto code = code_format(secret);
    if (code.size() != 29 || code_parse(code) != secret) {
      return "code format";
    }
    std::string typed = code;
    std::replace(typed.begin(), typed.end(), '-', ' ');
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return (char) std::tolower(c); });
    if (code_parse(typed) != secret || !code_parse("ABCD").empty() || !code_parse(code + "A").empty()) {
      return "typed code";
    }
    if (topic_of(secret).size() != 8 + 22) {
      return "room name";
    }
    auto key = seal_key(secret);
    std::string back, text = "{\"t\":\"who\",\"name\":\"\xED\x95\x9C\xEA\xB8\x80\"}";
    auto sealed = seal(key, text);
    if (!unseal(key, sealed, back) || back != text) {
      return "envelope";
    }
    sealed[20] = sealed[20] == 'A' ? 'B' : 'A';
    if (unseal(key, sealed, back) || unseal(hmac(key, {}), seal(key, text), back)) {
      return "envelope accepts a wrong key";
    }
    replay_t r;
    if (!r.check(5) || r.check(5) || !r.check(3) || !r.check(3000) || r.check(900) || !r.check(2999) || r.check(0)) {
      return "replay window";
    }
    sockaddr_in6 a;
    if (!parse_ep("192.168.0.5:1234", a) || ep_text(a) != "192.168.0.5:1234" || !parse_ep("[2001:db8::1]:9", a) || ep_text(a) != "[2001:db8::1]:9" || parse_ep("x:1", a) || parse_ep("1.2.3.4:99999", a)) {
      return "addresses";
    }
    return {};
  }
}  // namespace playnow::p2p
