// socks5.hpp - header-only SOCKS5 (RFC 1928) wire codec shared by client and proxy.
//
// The library owns the on-the-wire format only: constants, framed stream IO,
// and encode/decode of the greeting, request, and reply messages. It does not
// open sockets, resolve names, or relay data - callers keep that policy.
//
// All functions read/write exactly the bytes a message needs (no assumption
// that one recv() delivers a whole message) and return false on short read,
// peer close, or a malformed/unsupported frame.
#ifndef SOCKS5_HPP
#define SOCKS5_HPP

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include <sys/socket.h>
#include <arpa/inet.h>
#include <unistd.h>

namespace socks5 {

// ---- protocol constants (RFC 1928) ----
constexpr uint8_t VERSION = 0x05;

// Authentication methods.
constexpr uint8_t METHOD_NO_AUTH       = 0x00;
constexpr uint8_t METHOD_NO_ACCEPTABLE = 0xFF;

// Commands.
constexpr uint8_t CMD_CONNECT = 0x01;
constexpr uint8_t CMD_BIND    = 0x02;
constexpr uint8_t CMD_UDP     = 0x03;

// Address types.
constexpr uint8_t ATYP_IPV4   = 0x01;
constexpr uint8_t ATYP_DOMAIN = 0x03;
constexpr uint8_t ATYP_IPV6   = 0x04;

// Reply codes.
constexpr uint8_t REP_SUCCESS               = 0x00;
constexpr uint8_t REP_GENERAL_FAILURE       = 0x01;
constexpr uint8_t REP_NOT_ALLOWED           = 0x02;
constexpr uint8_t REP_NETWORK_UNREACHABLE   = 0x03;
constexpr uint8_t REP_HOST_UNREACHABLE      = 0x04;
constexpr uint8_t REP_CONNECTION_REFUSED    = 0x05;
constexpr uint8_t REP_TTL_EXPIRED           = 0x06;
constexpr uint8_t REP_COMMAND_NOT_SUPPORTED = 0x07;
constexpr uint8_t REP_ATYP_NOT_SUPPORTED    = 0x08;

// A decoded CONNECT/BIND/UDP request target.
struct Request {
    uint8_t     cmd  = 0;
    uint8_t     atyp = 0;
    std::string addr;   // dotted IPv4/IPv6 text, or a domain name
    uint16_t    port = 0;
};

// ---- framed stream IO ----

// Read exactly n bytes into buf. Returns false if the peer closes/errs first.
inline bool recv_all(int sock, void* buf, size_t n) {
    size_t total = 0;
    char* p = static_cast<char*>(buf);
    while (total < n) {
        ssize_t r = recv(sock, p + total, n - total, 0);
        if (r <= 0) return false;
        total += static_cast<size_t>(r);
    }
    return true;
}

// Write exactly n bytes from buf. Returns false on error/partial failure.
inline bool send_all(int sock, const void* buf, size_t n) {
    size_t total = 0;
    const char* p = static_cast<const char*>(buf);
    while (total < n) {
        ssize_t r = send(sock, p + total, n - total, 0);
        if (r <= 0) return false;
        total += static_cast<size_t>(r);
    }
    return true;
}

// ---- client side ----

// Send the greeting offering the given methods (default: NO_AUTH only).
inline bool send_greeting(int sock, const std::vector<uint8_t>& methods = {METHOD_NO_AUTH}) {
    if (methods.empty() || methods.size() > 255) return false;
    std::vector<uint8_t> msg;
    msg.reserve(2 + methods.size());
    msg.push_back(VERSION);
    msg.push_back(static_cast<uint8_t>(methods.size()));
    msg.insert(msg.end(), methods.begin(), methods.end());
    return send_all(sock, msg.data(), msg.size());
}

// Read the server's method selection. Returns the selected method, or -1 on error.
inline int recv_method_selection(int sock) {
    uint8_t resp[2];
    if (!recv_all(sock, resp, sizeof(resp)) || resp[0] != VERSION) return -1;
    return resp[1];
}

// Send a CONNECT request for a domain name and port.
inline bool send_connect_domain(int sock, const std::string& host, uint16_t port) {
    if (host.empty() || host.size() > 255) return false;
    std::vector<uint8_t> msg;
    msg.reserve(7 + host.size());
    msg.push_back(VERSION);
    msg.push_back(CMD_CONNECT);
    msg.push_back(0x00); // RSV
    msg.push_back(ATYP_DOMAIN);
    msg.push_back(static_cast<uint8_t>(host.size()));
    msg.insert(msg.end(), host.begin(), host.end());
    msg.push_back(static_cast<uint8_t>(port >> 8));
    msg.push_back(static_cast<uint8_t>(port & 0xFF));
    return send_all(sock, msg.data(), msg.size());
}

// Read a reply, consuming its BND.ADDR/BND.PORT so the stream stays framed.
// Fills rep with the REP code. Returns false on a malformed frame.
inline bool recv_reply(int sock, uint8_t& rep) {
    uint8_t hdr[4];
    if (!recv_all(sock, hdr, sizeof(hdr)) || hdr[0] != VERSION) return false;
    rep = hdr[1];
    size_t addr_len;
    switch (hdr[3]) {
        case ATYP_IPV4: addr_len = 4;  break;
        case ATYP_IPV6: addr_len = 16; break;
        case ATYP_DOMAIN: {
            uint8_t len;
            if (!recv_all(sock, &len, 1)) return false;
            addr_len = len;
            break;
        }
        default: return false;
    }
    std::vector<uint8_t> bnd(addr_len + 2); // address + 2-byte port
    return recv_all(sock, bnd.data(), bnd.size());
}

// ---- server side ----

// Read the greeting into methods. Returns false on version/framing error.
inline bool recv_greeting(int sock, std::vector<uint8_t>& methods) {
    uint8_t vn[2];
    if (!recv_all(sock, vn, sizeof(vn)) || vn[0] != VERSION) return false;
    methods.resize(vn[1]);
    if (vn[1] && !recv_all(sock, methods.data(), vn[1])) return false;
    return true;
}

// Send the method-selection reply.
inline bool send_method_selection(int sock, uint8_t method) {
    uint8_t resp[2] = {VERSION, method};
    return send_all(sock, resp, sizeof(resp));
}

// Read a request into req. Returns false on version/framing error or an ATYP
// whose length cannot be determined (an unknown type leaves the stream unframed).
inline bool recv_request(int sock, Request& req) {
    uint8_t hdr[4];
    if (!recv_all(sock, hdr, sizeof(hdr)) || hdr[0] != VERSION) return false;
    req.cmd  = hdr[1];
    req.atyp = hdr[3];
    uint8_t port[2];
    if (req.atyp == ATYP_IPV4) {
        uint8_t a[4];
        if (!recv_all(sock, a, sizeof(a)) || !recv_all(sock, port, sizeof(port))) return false;
        char ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, a, ip, sizeof(ip));
        req.addr = ip;
    } else if (req.atyp == ATYP_DOMAIN) {
        uint8_t len;
        if (!recv_all(sock, &len, 1)) return false;
        std::vector<char> d(len);
        if ((len && !recv_all(sock, d.data(), len)) || !recv_all(sock, port, sizeof(port))) return false;
        req.addr.assign(d.data(), len);
    } else if (req.atyp == ATYP_IPV6) {
        uint8_t a[16];
        if (!recv_all(sock, a, sizeof(a)) || !recv_all(sock, port, sizeof(port))) return false;
        char ip[INET6_ADDRSTRLEN];
        inet_ntop(AF_INET6, a, ip, sizeof(ip));
        req.addr = ip;
    } else {
        return false;
    }
    req.port = (static_cast<uint16_t>(port[0]) << 8) | port[1];
    return true;
}

// Send a reply. bnd_addr/bnd_port are in network byte order, as found in
// sockaddr_in.sin_addr.s_addr / sin_port; they default to 0.0.0.0:0.
inline bool send_reply(int sock, uint8_t rep, uint32_t bnd_addr = 0, uint16_t bnd_port = 0) {
    uint8_t reply[10] = {VERSION, rep, 0x00, ATYP_IPV4, 0, 0, 0, 0, 0, 0};
    std::memcpy(&reply[4], &bnd_addr, 4);
    std::memcpy(&reply[8], &bnd_port, 2);
    return send_all(sock, reply, sizeof(reply));
}

} // namespace socks5

#endif // SOCKS5_HPP
