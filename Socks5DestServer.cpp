#include <iostream>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <cstring>

int main() {
    int server_sock, client_sock;
    struct sockaddr_in server_addr, client_addr;
    socklen_t client_len = sizeof(client_addr);
    char response[] = "HTTP/1.1 200 OK\r\nContent-Length: 12\r\n\r\nHello World\n";

    // Create socket
    server_sock = socket(AF_INET, SOCK_STREAM, 0);
    if (server_sock == -1) {
        std::cerr << "Error creating socket\n";
        return 1;
    }

    // Bind to port
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    server_addr.sin_port = htons(5556); 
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

    std::cout << "Server listening on port 5556\n";

    while (true) {
        // Accept incoming connection
        client_sock = accept(server_sock, (struct sockaddr*)&client_addr, &client_len);
        if (client_sock == -1) {
            std::cerr << "Error accepting connection\n";
            close(server_sock);
            return 1;
        }

        std::cout << "Accepted connection from " << inet_ntoa(client_addr.sin_addr) << ":" << ntohs(client_addr.sin_port) << "\n";
        while(true){
            char buffer[1024]={0};

            int bytes_received = recv(client_sock, buffer, sizeof(buffer) - 1, 0);
            if (bytes_received == -1) {
                std::cerr << "Error receiving data\n";
                close(client_sock);
                close(server_sock);
                return 1;
            }
            if (bytes_received == 0) {
                std::cout << "Client disconnected" << std::endl;
                break;
            }

            // Null-terminate the received data
            buffer[bytes_received] = '\0';

            if(std::string(buffer)=="CLOSE"){
                std::cout << "CLOSE requested from client: " << buffer << std::endl;
                break;
            }

            std::cout << "Received data from client: " << buffer << std::endl;

            // Echo back the received data to the client
            if (send(client_sock, buffer, bytes_received, 0) == -1) {
                std::cerr << "Error sending data\n";
                close(client_sock);
                close(server_sock);
                return 1;
            }
        }
        // Send HTTP response
        //send(client_sock, response, sizeof(response), 0);

        // Close client socket
        close(client_sock);
    }

    // Close server socket (unreachable in this example)
    close(server_sock);

    return 0;
}
