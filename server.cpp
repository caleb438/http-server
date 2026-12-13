#include <cstddef>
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
  std::size_t position = 0;
  std::size_t space1 = raw_request.find(' ', position);
  if (space1 == std::string::npos) {
    return std::unexpected("400 Bad Request: Invalid request line");
  }
  request.method = raw_request.substr(position, space1 - position);
  position = space1 + 1;

  std::size_t space2 = raw_request.find(' ', position);
  if (space2 == std::string::npos) {
    return std::unexpected("400 Bad Request: Invalid request line");
  }

  request.target = raw_request.substr(position, space2 - position);
  position = space2 + 1;

  std::size_t line_end = raw_request.find("\r\n", position);
  if (line_end == std::string::npos) {
    return std::unexpected("400 Bad Request: Missing HTTP version");
  }

  request.version = raw_request.substr(position, line_end - position);
  position = line_end + 2;
  if (raw_request.find("\r\n", position) == std::string::npos) {
    return std::unexpected("400 Bad Request: Invalid header format");
  }

  while (true) {
    std::size_t next_crlf = raw_request.find("\r\n", position);
    if (next_crlf == std::string::npos) {
      return std::unexpected("400 Bad Request: Malformed header line");
    }
    std::string line = raw_request.substr(position, next_crlf - position);
    position = next_crlf + 2;
    if (line.empty()) {
      break;
    }
    std::size_t colon = line.find(':');
    if (colon == std::string::npos) {
      return std::unexpected("400 Bad Request: Invalid header format");
    }
    std::string header_field = line.substr(0, colon);
    if (header_field.empty() || header_field != trimWhitespace(header_field)) {
      return std::unexpected("400 Bad Request: Invalid header name");
    }
    std::string value = trimWhitespace(line.substr(colon + 1));
    request.headers.push_back({header_field, value});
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
      std::cout << "Client closed connection" << std::endl;
      return "";
    }
    if (bytes_received < 0) {
      perror("recv");
      return "";
    }
    if (request.size() + static_cast<std::size_t>(bytes_received) >
        MAX_HEADER_SIZE) {
      return "";
    }

    // Only writes amount of data recieved
    request.append(buffer, static_cast<std::size_t>(bytes_received));
  }
  return request;
}

std::string serialize_response(HttpResponse response) {
  std::string serialized_response;
  serialized_response += "HTTP/1.1 " + std::to_string(response.status_code) +
                         " " + response.status_text + "\r\n";
  bool has_content_length = false;
  bool has_connection = false;

  for (const auto &[name, value] : response.headers) {
    serialized_response += name + ": " + value + "\r\n";
    if (name == "Content-Length") {
      has_content_length = true;
    }
    if (name == "Connection") {
      has_connection = true;
    }
  }

  if (!has_content_length) {
    serialized_response +=
        "Content-Length: " + std::to_string(response.body.size()) + "\r\n";
  }
  if (!has_connection) {
    serialized_response += "Connection: close\r\n";
  }

  serialized_response += "\r\n" + response.body;

  return serialized_response;
}

HttpResponse make_error_response(int code, const std::string &text,
                                 const std::string &extra_header_name = "",
                                 const std::string &extra_header_value = "") {
  HttpResponse response;
  response.status_code = code;
  response.status_text = text;
  response.body = "<html><body><h1>" + std::to_string(code) + " " + text +
                  "</h1></body></html>";
  response.headers.push_back({"Content-Type", "text/html; charset=UTF-8"});
  response.headers.push_back(
      {"Content-Length", std::to_string(response.body.size())});
  if (!extra_header_name.empty()) {
    response.headers.push_back({extra_header_name, extra_header_value});
  }
  response.headers.push_back({"Connection", "close"});
  return response;
}

std::string get_content_type(const std::filesystem::path &path) {
  static const std::unordered_map<std::string, std::string> mime_types = {
      {".html", "text/html; charset=UTF-8"},
      {".htm", "text/html; charset=UTF-8"},
      {".css", "text/css; charset=UTF-8"},
      {".js", "text/javascript; charset=UTF-8"},
      {".json", "application/json; charset=UTF-8"},
      {".txt", "text/plain; charset=UTF-8"},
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

HttpResponse build_response(const HttpRequest &request,
                            const ServerConfig &config) {
  // Send 405 Method Not Allowed
  if (request.method != "GET") {
    return make_error_response(405, "Method Not Allowed", "Allow", "GET");
  }

  // Turn URL into filesystem path
  std::string target_str = request.target.string();
  std::size_t query_pos = target_str.find('?');
  if (query_pos != std::string::npos) {
    target_str = target_str.substr(0, query_pos);
  }
  std::filesystem::path requested_path(target_str);

  // Prevent traversal
  // Send 403 Forbidden
  for (const auto &component : requested_path) {
    if (component == "..") {
      return make_error_response(403, "Forbidden");
    }
  }

    // Make / direct to index.html
  if (requested_path == "/" || requested_path.empty()) {
    requested_path = "/web/index.html";
  }

  std::filesystem::path rel_path = requested_path.relative_path();
  std::filesystem::path file_path = config.document_root / rel_path;

  // Check web/ if not found at document_root
  if (!std::filesystem::is_regular_file(file_path)) {
    std::filesystem::path web_fallback = config.document_root / "web" / rel_path;
    if (std::filesystem::is_regular_file(web_fallback)) {
      file_path = web_fallback;
    } else {
      return make_error_response(404, "Not Found");
    }
  }


  // Read file
  std::ifstream file(file_path, std::ios::binary);

  if (!file.is_open()) {
    // Send 404 Not Found
    return make_error_response(404, "Not Found");
  }

  std::ostringstream buffer;
  buffer << file.rdbuf();
  std::string file_contents = buffer.str();

  HttpResponse response;
  response.status_code = 200;
  response.status_text = "OK";
  response.headers.push_back({"Content-Type", get_content_type(file_path)});
  response.headers.push_back(
      {"Content-Length", std::to_string(file_contents.size())});
  response.headers.push_back({"Connection", "close"});
  response.body = std::move(file_contents);
  return response;
}

bool send_all(int socket_fd, const std::string &data) {
  std::size_t total_sent = 0;
  while (total_sent < data.size()) {
    ssize_t sent =
        write(socket_fd, data.data() + total_sent, data.size() - total_sent);
    if (sent < 0) {
      if (errno == EINTR) {
        continue;
      }
      perror("write");
      return false;
    }
    if (sent == 0) {
      return false;
    }
    total_sent += static_cast<std::size_t>(sent);
  }
  return true;
}

ServerConfig parse_args(int argc, char *argv[]) {
  ServerConfig config{
      "127.0.0.1",
      8080,
      std::filesystem::current_path(),
  };
  for (int i = 1; i < argc; ++i) {
    std::string arg = argv[i];

    if (arg == "--root") {
      if (i + 1 >= argc || std::string(argv[i + 1]).starts_with("--")) {
        std::cerr << "Error: --root requires a directory path\n";
        std::exit(1);
      }
      config.document_root = argv[++i];
    } else if (arg.starts_with("--root=")) {
      config.document_root = arg.substr(std::string("--root=").size());
    } else if (arg == "--port") {
      if (i + 1 >= argc || std::string(argv[i + 1]).starts_with("--")) {
        std::cerr << "Error: --port requires a port number\n";
        std::exit(1);
      }
      config.port = std::stoi(argv[++i]);
    } else if (arg.starts_with("--port=")) {
      config.port = std::stoi(arg.substr(std::string("--port=").size()));
    }
  }
  return config;
}

int main(int argc, char *argv[]) {
  ServerConfig config = parse_args(argc, argv);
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
  serverAddress.sin_port = htons(static_cast<uint16_t>(config.port));
  serverAddress.sin_addr.s_addr = INADDR_ANY; // accept connections on any IP

  int opt = 1;
  if (setsockopt(serverSocket, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) <
      0) {
    std::cerr << "setsockopt(SO_REUSEADDR) failed" << std::endl;
  }

  // bind socket to address
  if (bind(serverSocket, reinterpret_cast<struct sockaddr *>(&serverAddress),
           sizeof(serverAddress)) == -1) {
    perror("bind");
    close(serverSocket);
    return 1;
  }

  if (listen(serverSocket, 5) == -1) {
    perror("listen");
    close(serverSocket);
    return 1;
  }

  std::cout << "Server listening on port " << config.port
            << " with root: " << config.document_root << std::endl;

  // ----------------------- MAIN LOOP -------------------------------
  while (true) {
    int clientSocket = accept(serverSocket, nullptr, nullptr);
    if (clientSocket == -1) {
      perror("accept");
      continue;
    }

    // Read client request header and return as string
    // Close socket and continue if reading fails
    std::string request_string = handle_client(clientSocket);
    if (request_string.empty()) {
      std::cout << "Could not read header" << std::endl;
      close(clientSocket);
      continue;
    }

    // Parse request header string into HttpRequest object
    auto parsed = parse_request(request_string);
    HttpResponse response = parsed ? build_response(*parsed, config)
                                   : make_error_response(400, "Bad Request");

    // Turn response into a string that is ready to be sent to client
    std::string http_response = serialize_response(response);

    send_all(clientSocket, http_response);

    close(clientSocket);
  }

  // close socket
  close(serverSocket);
  return 0;
}
