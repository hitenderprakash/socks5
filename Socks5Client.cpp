#include <iostream>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <cstring>
#include <netdb.h>
#include <vector>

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

    // Send SOCKS5 handshake
    const char handshake[] = {0x05, 0x01, 0x00};
    send(proxy_sock, handshake, sizeof(handshake), 0);

    // Receive SOCKS5 handshake response
    char response[1024];
    int bytes_received = recv(proxy_sock, response, sizeof(response), 0);
    std::cerr<<"socks5 connect response byte_received = "<<bytes_received<<std::endl;
    if (bytes_received <= 0 || response[0] != 0x05 || response[1] != 0x00) {
        std::cerr << "Error in SOCKS5 handshake\n";
        close(proxy_sock);
        return 1;
    }

    // Prepare SOCKS5 connect request
    const char* host = "localhost";
    const char* port_str = "5556"; // Destination port
    uint16_t port = static_cast<uint16_t>(std::atoi(port_str));

    std::vector<uint8_t> socks5_request;
    socks5_request.push_back(0x05); // SOCKS version 5
    socks5_request.push_back(0x01); // Command: connect
    socks5_request.push_back(0x00); // Reserved
    socks5_request.push_back(0x03); // Address type: domain name
    socks5_request.push_back(strlen(host)); // Length of domain name
    for (size_t i = 0; i < strlen(host); ++i) {
        socks5_request.push_back(host[i]); // Domain name
    }
    // Port in network byte order (big-endian): high byte first
    socks5_request.push_back(port >> 8); // Port high byte
    socks5_request.push_back(port & 0xFF); // Port low byte

    // Send SOCKS5 connect request through proxy
    send(proxy_sock, socks5_request.data(), socks5_request.size(), 0);

    // Receive SOCKS5 connect response
    bytes_received = recv(proxy_sock, response, sizeof(response), 0);
    std::cerr<<"bytes_received in connect resp from proxy= "<<bytes_received<<std::endl;
    if (bytes_received <= 0 || response[0] != 0x05 /*|| response[1] != 0x00*/) {
        std::cerr << "Error in SOCKS5 connect request\n";
        close(proxy_sock);
        return 1;
    }

    // Now you can send your actual application data through the proxy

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
