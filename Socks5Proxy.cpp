#include <iostream>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <cstring>
#include <cerrno>
#include <vector>
#include <algorithm>
#include <netdb.h>

#include "socks5.hpp"

void handle_client(int client_sock) {
    std::cerr<<"handle_client"<<std::endl;

    // Method negotiation: read greeting, require NO_AUTH.
    std::vector<uint8_t> methods;
    if (!socks5::recv_greeting(client_sock, methods)) {
        std::cerr<<"handle_client not proper handshake "<<std::endl;
        close(client_sock);
        return;
    }
    bool no_auth = std::find(methods.begin(), methods.end(), socks5::METHOD_NO_AUTH) != methods.end();
    if (!no_auth) {
        std::cerr<<"handle_client no NO_AUTH method offered "<<std::endl;
        socks5::send_method_selection(client_sock, socks5::METHOD_NO_ACCEPTABLE);
        close(client_sock);
        return;
    }
    socks5::send_method_selection(client_sock, socks5::METHOD_NO_AUTH);

    // CONNECT request.
    socks5::Request req;
    if (!socks5::recv_request(client_sock, req)) {
        std::cerr<<"handle_client bad request "<<std::endl;
        close(client_sock);
        return;
    }
    if (req.cmd != socks5::CMD_CONNECT) {
        socks5::send_reply(client_sock, socks5::REP_COMMAND_NOT_SUPPORTED);
        close(client_sock);
        return;
    }
    if (req.atyp != socks5::ATYP_IPV4 && req.atyp != socks5::ATYP_DOMAIN) {
        socks5::send_reply(client_sock, socks5::REP_ATYP_NOT_SUPPORTED);
        close(client_sock);
        return;
    }
    const std::string& dest_addr = req.addr;
    uint16_t dest_port = req.port;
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
        socks5::send_reply(client_sock, socks5::REP_HOST_UNREACHABLE);
        close(client_sock);
        return ;
    }

    // Create socket
    int dest_sock = socket(dest_server_info->ai_family, dest_server_info->ai_socktype, dest_server_info->ai_protocol);
    if (dest_sock == -1) {
        std::cerr << "Error creating socket\n";
        socks5::send_reply(client_sock, socks5::REP_GENERAL_FAILURE);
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
        uint8_t rep = socks5::REP_GENERAL_FAILURE;
        if (errno == ECONNREFUSED) rep = socks5::REP_CONNECTION_REFUSED;
        else if (errno == ENETUNREACH) rep = socks5::REP_NETWORK_UNREACHABLE;
        else if (errno == EHOSTUNREACH) rep = socks5::REP_HOST_UNREACHABLE;
        else if (errno == ETIMEDOUT) rep = socks5::REP_TTL_EXPIRED;
        socks5::send_reply(client_sock, rep);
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
    std::memset(&bnd, 0, sizeof(bnd));
    getsockname(dest_sock, reinterpret_cast<struct sockaddr*>(&bnd), &bnd_len);
    std::cerr<<"sending connect response"<<std::endl;
    socks5::send_reply(client_sock, socks5::REP_SUCCESS, bnd.sin_addr.s_addr, bnd.sin_port);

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
            if (!socks5::send_all(dest_sock, buffer, bytes_received)) {
                break;
            }
        }

        if (FD_ISSET(dest_sock, &read_fds)) {
            bytes_received = recv(dest_sock, buffer, sizeof(buffer), 0);
            if (bytes_received <= 0) {
                break;
            }
            if (!socks5::send_all(client_sock, buffer, bytes_received)) {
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
