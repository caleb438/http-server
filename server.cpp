#include <asm-generic/socket.h>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <map>
#include <netinet/in.h>
#include <string>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

const int MAX_HEADER_SIZE = 8000; // Maybe 8 or 16KB

struct HttpRequest {
  std::string method;
  std::string target;
  std::string version;
  std::map<std::string, std::string> headers;
};

struct HttpResponse {
  int status_code;
  std::string status_text;
  std::map<std::string, std::string> headers;
  std::string body;
};

HttpRequest parse_request(std::string &raw_request) {
  HttpRequest request{};
  request.method = raw_request.substr(0, raw_request.find(" "));
  return request;
}

int create_server_socket();

std::string handle_client(int client_socket) {
  std::string request{};
  char buffer[4096] = {0};

  while (request.find("\r\n\r\n") == std::string::npos) {
    // Check max header size
    ssize_t bytes_recieved = recv(client_socket, buffer, sizeof(buffer), 0);
    if (request.size() + bytes_recieved > MAX_HEADER_SIZE) {
      // TODO: Send 431 if header is too big
      return "";
    }

    // Only writes amount of data recieved
    request.append(buffer, bytes_recieved);
  }
  // std::cout << request << std::endl;
  return request;
}

int main() {
  // Create socket
  // AF_INT: IPv4 protocol
  // SOCK_STREAM: TCP socket
  int serverSocket = socket(AF_INET, SOCK_STREAM, 0);
  if (serverSocket == -1) {
    perror("socket");
    return 1;
  }

  // Specify address
  // sockaddr_in: data type to store socket address
  sockaddr_in serverAddress{};
  serverAddress.sin_family = AF_INET;
  // htons(): converts port to network byte order
  serverAddress.sin_port = htons(8080);
  serverAddress.sin_addr.s_addr = INADDR_ANY; // accept connections on any IP

  int opt = 1;
  if (setsockopt(serverSocket, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) <
      0) {
    std::cerr << "setsockopt(SO_REUSEADDR) failed" << std::endl;
  }

  // bind socket to address
  int bind_result = bind(serverSocket, (struct sockaddr *)&serverAddress,
                         sizeof(serverAddress));
  if (bind_result == -1) {
    perror("bind");
    return 1;
  }

  int listen_result = listen(serverSocket, 5);
  if (listen_result == -1) {
    perror("result");
    return 1;
  }

    std::cout << "Test1";
  while (true) {
    int clientSocket = accept(serverSocket, nullptr, nullptr);
    if (clientSocket == -1) {
      perror("clientSocket");
      return 1;
    }

    std::cout << "Test2";
    std::string request_string = handle_client(clientSocket);

    HttpRequest request = parse_request(request_string);
    std::cout << "Test3";


    // html to send
    std::string html_content =
        "<html><head><title>Please "
        "work</title></head><body><p>hi</p></body></html>";

    // send response
    std::string http_response = "HTTP/1.1 200 OK\r\n"
                                "Content-Type: text/html; charset=UTF-8\r\n"
                                "Content-Length: " +
                                std::to_string(html_content.length()) +
                                "\r\n"
                                "Connection: close\r\n"
                                "\r\n" +
                                html_content;

    write(clientSocket, http_response.c_str(), http_response.length());
    std::cout << "Test4";

    close(clientSocket);
  }

  // close socket
  close(serverSocket);
  return 0;
}
