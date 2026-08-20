#include <cstdio>
#include <cstring>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <netinet/in.h>
#include <sstream>
#include <string>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#include <unordered_map>
#include <utility>
#include <vector>

const int MAX_HEADER_SIZE = 8000;

struct HttpRequest {
  std::string method;
  std::filesystem::path target;
  std::string version;
  std::vector<std::pair<std::string, std::string>> headers;
};

struct HttpResponse {
  int status_code;
  std::string status_text;
  std::vector<std::pair<std::string, std::string>> headers;
  std::string body;
};

struct ServerConfig {
  std::string host;
  int port;
  std::filesystem::path document_root;
};

const ServerConfig config{
    "127.0.0.1",
    8080,
    std::filesystem::current_path(),
};

std::string trimWhitespace(const std::string &input) {
  auto first = input.find_first_not_of(" \t\n\r");
  if (first == std::string::npos)
    return "";
  auto last = input.find_last_not_of(" \t\n\r");
  if (last == std::string::npos)
    return "";

  return input.substr(first, last - first + 1);
}

std::expected<std::string, std::errc>
get_file(std::filesystem::path &file_path) {
  std::cout << "Reached get_file()" << std::endl;
  std::ifstream file(file_path, std::ios::binary);
  std::cout << "opened file: " << file_path << std::endl;

  if (!file.is_open())
    return std::unexpected(std::errc::no_such_file_or_directory);
  std::cout << "checked if file is open" << std::endl;

  std::ostringstream ss;
  ss << file.rdbuf();
  std::cout << "read file" << std::endl;
  return ss.str();
}

std::expected<HttpRequest, std::string>
parse_request(const std::string &raw_request) {
  HttpRequest request{};
  int position = 0;
  if (raw_request.find(" ", position) == std::string::npos) {
    return std::unexpected("400 Bad Request: Invalid header format");
  }
  request.method =
      raw_request.substr(position, raw_request.find(" ", position) - position);
  position = raw_request.find(" ", position) + 1;
  if (raw_request.find(" ", position) == std::string::npos) {
    return std::unexpected("400 Bad Request: Invalid header format");
  }

  request.target =
      raw_request.substr(position, raw_request.find(" ", position) - position);
  position = raw_request.find(" ", position) + 1;
  if (raw_request.find(" ", position) == std::string::npos) {
    return std::unexpected("400 Bad Request: Invalid header format");
  }

  request.version = raw_request.substr(
      position, raw_request.find("\r\n", position) - position);
  position = raw_request.find("\r\n", position) + 2;
  if (raw_request.find("\r\n", position) == std::string::npos) {
    return std::unexpected("400 Bad Request: Invalid header format");
  }

  std::string line = raw_request.substr(
      position, raw_request.find("\r\n", position) - position);
  while (line != "") {
    if (line.find(":") == std::string::npos) {
      return std::unexpected("400 Bad Request: Invalid header format");
    }
    std::string header_field = line.substr(0, line.find(":"));
    if (header_field != trimWhitespace(header_field)) {
      return std::unexpected("400 Bad Request: Invalid header format");
    }
    std::string value = trimWhitespace(line.substr(line.find(":") + 1));
    request.headers.push_back({header_field, value});
    position = raw_request.find("\r\n", position) + 2;
    line = raw_request.substr(position,
                              raw_request.find("\r\n", position) - position);
  }
  // TODO: Parse body for POST messages

  return request;
}

std::string handle_client(int client_socket) {
  std::string request{};
  char buffer[4096] = {0};

  // TODO: Read body of request, maybe in different function
  while (request.find("\r\n\r\n") == std::string::npos) {
    // Check max header size
    ssize_t bytes_received = recv(client_socket, buffer, sizeof(buffer), 0);
    if (bytes_received == 0) {
      perror("Client closed connection");
      return "";
    }
    if (bytes_received < 0) {
      perror("Error");
      return "";
    }
    if (request.size() + bytes_received > MAX_HEADER_SIZE) {
      // TODO: Send 431 if header is too big
      return "431 Request Header Fields Too Large";
    }

    // Only writes amount of data recieved
    request.append(buffer, bytes_received);
  }
  std::cout << request << std::endl;
  return request;
}

std::string serialize_response(HttpResponse response) {
  std::string serialized_response;
  serialized_response +=
      "HTTP/1.1 " + std::to_string(response.status_code) + " " +
      response.status_text + "\r\n" +
      "Content-Type: text/html; charset=UTF-8\r\n" +
      "Content-Length: " + std::to_string(response.body.length()) +
      "\r\n"
      "Connection: close\r\n" +
      "\r\n" + response.body;

  return serialized_response;
}

std::string get_content_type(const std::filesystem::path &path) {
  static const std::unordered_map<std::string, std::string> mime_types = {
    {".html", "text/html"},
    {".htm", "text/html"},
    {".css", "text/css"},
    {".js", "text/javascript"},
    {".json", "application/json"},
    {".txt", "text/plain"},
    {".png", "image/png"},
    {".jpg", "image/jpeg"},
    {".jpeg", "image/jpeg"},
    {".gif", "image/gif"},
    {".svg", "image/svg+xml"},
    {".ico", "image/x-icon"},
    {".pdf", "application/pdf"},
  };

  std::string extension = path.extension().string();
  auto it = mime_types.find(extension);
  if (it != mime_types.end()) {
    return it->second;
  }

  return "application/octet-stream";
}

HttpResponse build_response(const HttpRequest &request) {
  HttpResponse response;

  // Send 405 Method Not Allowed
  if (request.method != "GET") {
    response.status_code = 405;
    response.status_text = "Method Not Allowed";
    response.headers.push_back({"Content-Type", "text/html"});
    response.headers.push_back({"Content-Length", "75"});
    response.headers.push_back({"Allow", "GET"});
    response.headers.push_back({"Connection", "close"});
    response.body = "<html><body><h1>405 Method Not Allowed</h1></body></html>";
    return response;
  }

  // Turn URL into filesystem path
  std::filesystem::path requested_path(request.target);

  // Prevent traversal
  // Send 403 Forbidden
  for (const auto &component : requested_path) {
    if (component == "..") {
      response.status_code = 403;
      response.status_text = "Forbidden";
      response.headers.push_back({"Content-Type", "text/html"});
      response.headers.push_back({"Content-Length", "68"});
      response.headers.push_back({"Connection", "close"});
      response.body = "<html><body><h1>403 Forbidden</h1></body></html>";
      return response;
    }
  }

  // Make / direct to index.html
  if (requested_path == "/") {
    requested_path = "/index.html";
  }

  std::filesystem::path file_path =
      config.document_root / requested_path.relative_path();

  if (!std::filesystem::is_regular_file(file_path)) {
    // Send 404 Not Found
    response.status_code = 404;
    response.status_text = "Not Found";
    response.headers.push_back({"Content-Type", "text/html"});
    response.headers.push_back({"Content-Length", "70"});
    response.headers.push_back({"Connection", "close"});
    response.body = "<html><body><h1>404 Not Found</h1></body></html>";
    return response;
  }

  // Read file
  std::ifstream file(file_path, std::ios::binary);

  if (!file) {
    // Send 404 Not Found
    response.status_code = 404;
    response.status_text = "Not Found";
    response.headers.push_back({"Content-Type", "text/html"});
    response.headers.push_back({"Content-Length", "70"});
    response.headers.push_back({"Connection", "close"});
    response.body = "<html><body><h1>404 Not Found</h1></body></html>";
    return response;
  }

  std::stringstream buffer;
  buffer << file.rdbuf();
  std::string file_contents = buffer.str();
  response.status_code = 200;
  response.status_text = "OK";
  response.headers.push_back({"Content-Type", get_content_type(file_path)});
  response.headers.push_back(
      {"Content-Length",
       std::to_string(std::filesystem::file_size(file_path))});
  response.headers.push_back({"Connection", "close"});
  response.body = file_contents;
  return response;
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
  serverAddress.sin_port = htons(config.port);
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

  std::cout << "Server running from: " << config.document_root << std::endl;

  // ----------------------- MAIN LOOP -------------------------------
  while (true) {
    int clientSocket = accept(serverSocket, nullptr, nullptr);
    if (clientSocket == -1) {
      perror("clientSocket");
      return 1;
    }

    // Read client request header and return as string
    // Close socket and continue if reading fails
    std::string request_string = handle_client(clientSocket);
    if (request_string == "") {
      std::cout << "Could not read header" << std::endl;
      close(clientSocket);
      continue;
    }

    // Parse request header string into HttpRequest object
    auto request = parse_request(request_string);
    if (request) {
      std::cout << "Successfully parsed header" << std::endl;
    } else {
      std::cout << "Error encountered: " << request.error() << std::endl;
    }

    // Create HttpResponse and pass request to be handled
    HttpResponse response = build_response(*request);

    // Turn response into a string that is ready to be sent to client
    std::string http_response = serialize_response(response);

    write(clientSocket, http_response.c_str(), http_response.length());

    close(clientSocket);
  }

  // close socket
  close(serverSocket);
  return 0;
}
