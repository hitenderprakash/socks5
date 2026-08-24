#include <iostream>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <cstring>
#include <vector>
#include <netdb.h>

void handle_client(int client_sock) {
    std::cerr<<"handle_client"<<std::endl;
    char buffer[1024];
    int bytes_received = recv(client_sock, buffer, sizeof(buffer), 0);
    std::cerr<<"handle_client byte received= "<<bytes_received<<std::endl;
    if (bytes_received <= 0) {
        close(client_sock);
        return;
    }

    // Check if it's a SOCKS5 handshake request: VER | NMETHODS | METHODS[NMETHODS]
    if (bytes_received < 3 || buffer[0] != 0x05) {
        std::cerr<<"handle_client not proper handshake "<<std::endl;
        close(client_sock);
        return;
    }
    int nmethods = static_cast<unsigned char>(buffer[1]);
    if (bytes_received < 2 + nmethods) {
        std::cerr<<"handle_client truncated handshake "<<std::endl;
        close(client_sock);
        return;
    }
    bool no_auth = false;
    for (int i = 0; i < nmethods; ++i) {
        if (static_cast<unsigned char>(buffer[2 + i]) == 0x00) {
            no_auth = true;
            break;
        }
    }
    if (!no_auth) {
        std::cerr<<"handle_client no NO_AUTH method offered "<<std::endl;
        const char no_method[] = {0x05, (char)0xFF};
        send(client_sock, no_method, sizeof(no_method), 0);
        close(client_sock);
        return;
    }

    // Respond to the SOCKS5 handshake
    const char response[] = {0x05, 0x00};
    std::cerr<<"handle_client handshake response= "<<std::endl;
    send(client_sock, response, sizeof(response), 0);

    // Receive the SOCKS5 connect request
    bytes_received = recv(client_sock, buffer, sizeof(buffer), 0);
    std::cerr<<"handle_client handling request "<<std::endl;
    std::cerr<<"handle_client byte received= "<<bytes_received<<std::endl;
    // Request: VER | CMD | RSV | ATYP | ADDR | PORT (min 4 header bytes)
    if (bytes_received < 4 || buffer[0] != 0x05 || buffer[1] != 0x01) {
        close(client_sock);
        return;
    }

    // Extract destination address and port from the connect request
    std::string dest_addr;
    uint16_t dest_port = 0;
    if (buffer[3] == 0x01) { // IPv4 address
        if (bytes_received < 10) { // 4 header + 4 addr + 2 port
            close(client_sock);
            return;
        }
        char ip_addr[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &buffer[4], ip_addr, sizeof(ip_addr));
        dest_addr = ip_addr;
        // Port arrives in network byte order (big-endian) at buffer[8..9]
        dest_port = (static_cast<unsigned char>(buffer[8]) << 8) | static_cast<unsigned char>(buffer[9]);
    } else if (buffer[3] == 0x03) { // Domain name
        int domain_len = static_cast<unsigned char>(buffer[4]);
        if (bytes_received < 5 + domain_len + 2) { // header + len byte + domain + port
            close(client_sock);
            return;
        }
        dest_addr.assign(&buffer[5], domain_len);
        dest_port = (static_cast<unsigned char>(buffer[5 + domain_len]) << 8) | static_cast<unsigned char>(buffer[5 + domain_len + 1]);
    } else if (buffer[3] == 0x04) { // IPv6 address (not handled in this example)
        close(client_sock);
        return;
    } else {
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
        return ;
    }

    // Create socket
    int dest_sock = socket(dest_server_info->ai_family, dest_server_info->ai_socktype, dest_server_info->ai_protocol);
    if (dest_sock == -1) {
        std::cerr << "Error creating socket\n";
        freeaddrinfo(dest_server_info);
        return ;
    }

    // Set server address
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(dest_port);
    server_addr.sin_addr = ((struct sockaddr_in*)dest_server_info->ai_addr)->sin_addr;

    // Connect to server
    if (connect(dest_sock, reinterpret_cast<struct sockaddr*>(&server_addr), sizeof(server_addr)) == -1) {
        std::cerr << "Error connecting to server\n";
        close(dest_sock);
        freeaddrinfo(dest_server_info);
        return ;
    }

    std::cout << "Connected to server\n";


    std::cout << "Connected to destination server " << dest_addr << ":" << dest_port << "\n";


    // Respond to the client that the connection is established
    const char conn_response[] = {0x05, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    std::cerr<<"sending connect response"<<std::endl;
    send(client_sock, conn_response, sizeof(conn_response), 0);

    // Forward data between client and destination server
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
            send(dest_sock, buffer, bytes_received, 0);
        }

        if (FD_ISSET(dest_sock, &read_fds)) {
            bytes_received = recv(dest_sock, buffer, sizeof(buffer), 0);
            if (bytes_received <= 0) {
                break;
            }
            send(client_sock, buffer, bytes_received, 0);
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
