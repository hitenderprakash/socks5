#include <iostream>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <cstring>
#include <netdb.h>
#include <vector>

#include "socks5.hpp"

int main() {
    int proxy_sock;
    struct sockaddr_in proxy_addr;
    const char* proxy_ip = "127.0.0.1"; // Proxy server IP address
    uint16_t proxy_port = 5555; // Proxy server port

    // Create socket
    proxy_sock = socket(AF_INET, SOCK_STREAM, 0);
    if (proxy_sock == -1) {
        std::cerr << "Error creating socket\n";
        return 1;
    }

    // Set proxy server address and port
    proxy_addr.sin_family = AF_INET;
    proxy_addr.sin_port = htons(proxy_port);
    proxy_addr.sin_addr.s_addr = inet_addr(proxy_ip);

    // Connect to proxy server
    if (connect(proxy_sock, reinterpret_cast<struct sockaddr*>(&proxy_addr), sizeof(proxy_addr)) == -1) {
        std::cerr << "Error connecting to proxy server\n";
        close(proxy_sock);
        return 1;
    }

    // SOCKS5 method negotiation (offer NO_AUTH).
    if (!socks5::send_greeting(proxy_sock) ||
        socks5::recv_method_selection(proxy_sock) != socks5::METHOD_NO_AUTH) {
        std::cerr << "Error in SOCKS5 handshake\n";
        close(proxy_sock);
        return 1;
    }

    // SOCKS5 CONNECT request to the destination through the proxy.
    const char* host = "localhost";
    uint16_t port = 5556; // Destination port
    if (!socks5::send_connect_domain(proxy_sock, host, port)) {
        std::cerr << "Error sending SOCKS5 connect request\n";
        close(proxy_sock);
        return 1;
    }

    uint8_t rep;
    if (!socks5::recv_reply(proxy_sock, rep) || rep != socks5::REP_SUCCESS) {
        std::cerr << "Error in SOCKS5 connect request, REP=" << static_cast<int>(rep) << "\n";
        close(proxy_sock);
        return 1;
    }

    // Now you can send your actual application data through the proxy
    char response[1024];
    int bytes_received;

    // Send data after SOCKS5 connection is established
    for(int i =0 ; i<10; ++i){
        std::string data_to_send = "Hello, SOCKS5! packet_id = " + std::to_string(i);

        if (send(proxy_sock, data_to_send.c_str(), strlen(data_to_send.c_str()), 0) == -1) {
            std::cerr << "Error sending data\n";
            close(proxy_sock);
            return 1;
        }
        //recv resp
        bytes_received = recv(proxy_sock, response, sizeof(response) - 1, 0);
        if (bytes_received <= 0) {
            std::cerr << "Error receiving response\n";
            close(proxy_sock);
            return 1;
        }

        response[bytes_received] = '\0'; // Null-terminate the received data
        std::cout << "Response from server via proxy: " << response << std::endl;
        sleep(3);
    }
    send(proxy_sock, "CLOSE", strlen("CLOSE"), 0);

    // Close socket
    close(proxy_sock);

    return 0;
}
