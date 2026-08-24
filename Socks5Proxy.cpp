#include <iostream>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <cstring>
#include <cerrno>
#include <vector>
#include <netdb.h>

// Read exactly n bytes from sock into buf. Returns false if the peer closes early.
static bool recv_all(int sock, void* buf, size_t n) {
    size_t total = 0;
    char* p = static_cast<char*>(buf);
    while (total < n) {
        int r = recv(sock, p + total, n - total, 0);
        if (r <= 0) return false;
        total += static_cast<size_t>(r);
    }
    return true;
}

// Write exactly n bytes to sock. Returns false on error or when the peer closes.
static bool send_all(int sock, const void* buf, size_t n) {
    size_t total = 0;
    const char* p = static_cast<const char*>(buf);
    while (total < n) {
        int r = send(sock, p + total, n - total, 0);
        if (r <= 0) return false;
        total += static_cast<size_t>(r);
    }
    return true;
}

// Send a SOCKS5 reply carrying the given REP code with a zeroed IPv4 BND.ADDR/PORT.
static void send_reply(int sock, unsigned char rep) {
    unsigned char reply[10] = {0x05, rep, 0x00, 0x01, 0, 0, 0, 0, 0, 0};
    send_all(sock, reply, sizeof(reply));
}

void handle_client(int client_sock) {
    std::cerr<<"handle_client"<<std::endl;

    // Greeting: VER | NMETHODS | METHODS[NMETHODS]
    unsigned char ver_nmethods[2];
    if (!recv_all(client_sock, ver_nmethods, 2) || ver_nmethods[0] != 0x05) {
        std::cerr<<"handle_client not proper handshake "<<std::endl;
        close(client_sock);
        return;
    }
    int nmethods = ver_nmethods[1];
    std::vector<unsigned char> methods(nmethods);
    if (nmethods > 0 && !recv_all(client_sock, methods.data(), nmethods)) {
        std::cerr<<"handle_client truncated handshake "<<std::endl;
        close(client_sock);
        return;
    }
    bool no_auth = false;
    for (int i = 0; i < nmethods; ++i) {
        if (methods[i] == 0x00) {
            no_auth = true;
            break;
        }
    }
    if (!no_auth) {
        std::cerr<<"handle_client no NO_AUTH method offered "<<std::endl;
        const unsigned char no_method[] = {0x05, 0xFF};
        send_all(client_sock, no_method, sizeof(no_method));
        close(client_sock);
        return;
    }

    // Respond to the SOCKS5 handshake
    const unsigned char response[] = {0x05, 0x00};
    std::cerr<<"handle_client handshake response= "<<std::endl;
    send_all(client_sock, response, sizeof(response));

    // Request header: VER | CMD | RSV | ATYP
    std::cerr<<"handle_client handling request "<<std::endl;
    unsigned char req[4];
    if (!recv_all(client_sock, req, 4) || req[0] != 0x05) {
        close(client_sock);
        return;
    }
    if (req[1] != 0x01) { // only CONNECT is supported
        send_reply(client_sock, 0x07); // command not supported
        close(client_sock);
        return;
    }

    // Extract destination address and port from the connect request
    std::string dest_addr;
    uint16_t dest_port = 0;
    if (req[3] == 0x01) { // IPv4 address
        unsigned char addr[4];
        unsigned char port[2];
        if (!recv_all(client_sock, addr, sizeof(addr)) || !recv_all(client_sock, port, sizeof(port))) {
            close(client_sock);
            return;
        }
        char ip_addr[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, addr, ip_addr, sizeof(ip_addr));
        dest_addr = ip_addr;
        // Port arrives in network byte order (big-endian).
        dest_port = (port[0] << 8) | port[1];
    } else if (req[3] == 0x03) { // Domain name
        unsigned char domain_len;
        if (!recv_all(client_sock, &domain_len, 1)) {
            close(client_sock);
            return;
        }
        std::vector<char> domain(domain_len);
        unsigned char port[2];
        if (!recv_all(client_sock, domain.data(), domain_len) || !recv_all(client_sock, port, sizeof(port))) {
            close(client_sock);
            return;
        }
        dest_addr.assign(domain.data(), domain_len);
        dest_port = (port[0] << 8) | port[1];
    } else if (req[3] == 0x04) { // IPv6 address (not handled in this example)
        send_reply(client_sock, 0x08); // address type not supported
        close(client_sock);
        return;
    } else {
        send_reply(client_sock, 0x08); // address type not supported
        close(client_sock);
        return;
    }
    std::cerr<<"handle_client dest address= "<<dest_addr <<" "<<dest_port<<std::endl;


    struct addrinfo hints, *dest_server_info;
    struct sockaddr_in server_addr;
    // Initialize hints
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    // Get server address info
    if (getaddrinfo(dest_addr.c_str(), nullptr, &hints, &dest_server_info) != 0) {
        std::cerr << "Error getting address info for server\n";
        send_reply(client_sock, 0x04); // host unreachable
        close(client_sock);
        return ;
    }

    // Create socket
    int dest_sock = socket(dest_server_info->ai_family, dest_server_info->ai_socktype, dest_server_info->ai_protocol);
    if (dest_sock == -1) {
        std::cerr << "Error creating socket\n";
        send_reply(client_sock, 0x01); // general SOCKS server failure
        freeaddrinfo(dest_server_info);
        close(client_sock);
        return ;
    }

    // Set server address
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(dest_port);
    server_addr.sin_addr = ((struct sockaddr_in*)dest_server_info->ai_addr)->sin_addr;

    // Connect to server
    if (connect(dest_sock, reinterpret_cast<struct sockaddr*>(&server_addr), sizeof(server_addr)) == -1) {
        std::cerr << "Error connecting to server\n";
        unsigned char rep = 0x01; // general SOCKS server failure
        if (errno == ECONNREFUSED) rep = 0x05;
        else if (errno == ENETUNREACH) rep = 0x03;
        else if (errno == EHOSTUNREACH) rep = 0x04;
        else if (errno == ETIMEDOUT) rep = 0x06;
        send_reply(client_sock, rep);
        close(dest_sock);
        freeaddrinfo(dest_server_info);
        close(client_sock);
        return ;
    }

    std::cout << "Connected to server\n";


    std::cout << "Connected to destination server " << dest_addr << ":" << dest_port << "\n";


    // Success reply with BND.ADDR/PORT set to the proxy's local endpoint toward the destination.
    struct sockaddr_in bnd;
    socklen_t bnd_len = sizeof(bnd);
    unsigned char conn_response[10] = {0x05, 0x00, 0x00, 0x01, 0, 0, 0, 0, 0, 0};
    if (getsockname(dest_sock, reinterpret_cast<struct sockaddr*>(&bnd), &bnd_len) == 0) {
        memcpy(&conn_response[4], &bnd.sin_addr, 4);
        memcpy(&conn_response[8], &bnd.sin_port, 2);
    }
    std::cerr<<"sending connect response"<<std::endl;
    send_all(client_sock, conn_response, sizeof(conn_response));

    // Forward data between client and destination server
    char buffer[4096];
    int bytes_received;
    while (true) {
        fd_set read_fds;
        FD_ZERO(&read_fds);
        FD_SET(client_sock, &read_fds);
        FD_SET(dest_sock, &read_fds);

        int max_fd = std::max(client_sock, dest_sock) + 1;
        if (select(max_fd, &read_fds, nullptr, nullptr, nullptr) == -1) {
            break;
        }

        if (FD_ISSET(client_sock, &read_fds)) {
            bytes_received = recv(client_sock, buffer, sizeof(buffer), 0);
            if (bytes_received <= 0) {
                break;
            }
            if (!send_all(dest_sock, buffer, bytes_received)) {
                break;
            }
        }

        if (FD_ISSET(dest_sock, &read_fds)) {
            bytes_received = recv(dest_sock, buffer, sizeof(buffer), 0);
            if (bytes_received <= 0) {
                break;
            }
            if (!send_all(client_sock, buffer, bytes_received)) {
                break;
            }
        }
    }

    close(client_sock);
    close(dest_sock);
}

int main() {
    int server_sock, client_sock;
    struct sockaddr_in server_addr, client_addr;
    socklen_t client_len = sizeof(client_addr);

    // Create socket
    server_sock = socket(AF_INET, SOCK_STREAM, 0);
    if (server_sock == -1) {
        std::cerr << "Error creating socket\n";
        return 1;
    }

    // Bind to port
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    server_addr.sin_port = htons(5555); // Change port as needed
    if (bind(server_sock, (struct sockaddr*)&server_addr, sizeof(server_addr)) == -1) {
        std::cerr << "Error binding socket\n";
        close(server_sock);
        return 1;
    }

    // Listen for connections
    if (listen(server_sock, 5) == -1) {
        std::cerr << "Error listening on socket\n";
        close(server_sock);
        return 1;
    }

    std::cout << "SOCKS5 proxy server running on port 5555\n";

    while (true) {
        // Accept incoming connection
        client_sock = accept(server_sock, (struct sockaddr*)&client_addr, &client_len);
        if (client_sock == -1) {
            std::cerr << "Error accepting connection\n";
            close(server_sock);
            return 1;
        }

        std::cout << "Accepted connection from " << inet_ntoa(client_addr.sin_addr) << ":" << ntohs(client_addr.sin_port) << "\n";

        // Handle client request in a separate thread or process
        handle_client(client_sock);
    }

    // Close server socket
    close(server_sock);

    return 0;
}
