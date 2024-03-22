#include <iostream>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <cstring>
#include <netdb.h>

int main() {
    int client_sock;
    struct sockaddr_in server_addr;
    struct addrinfo hints, *server_info;
    const char* server_host = "localhost"; // Server domain name
    uint16_t server_port = 8888; // Server port

    // Initialize hints
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    // Get server address info
    if (getaddrinfo(server_host, nullptr, &hints, &server_info) != 0) {
        std::cerr << "Error getting address info for server\n";
        return 1;
    }

    // Create socket
    client_sock = socket(server_info->ai_family, server_info->ai_socktype, server_info->ai_protocol);
    if (client_sock == -1) {
        std::cerr << "Error creating socket\n";
        freeaddrinfo(server_info);
        return 1;
    }

    // Set server address
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(server_port);
    server_addr.sin_addr = ((struct sockaddr_in*)server_info->ai_addr)->sin_addr;

    // Connect to server
    if (connect(client_sock, reinterpret_cast<struct sockaddr*>(&server_addr), sizeof(server_addr)) == -1) {
        std::cerr << "Error connecting to server\n";
        close(client_sock);
        freeaddrinfo(server_info);
        return 1;
    }

    std::cout << "Connected to server\n";

    // Close socket and free address info
    close(client_sock);
    freeaddrinfo(server_info);

    return 0;
}
