#include <cstring>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

int main() {
  // craete socket
  int clientSocket = socket(AF_INET, SOCK_STREAM, 0);


  // specify the address
  sockaddr_in serverAddress;
  serverAddress.sin_family = AF_INET;
  serverAddress.sin_port = htons(8080);
  serverAddress.sin_addr.s_addr = INADDR_ANY;

  // send connection request
  connect(clientSocket, (struct sockaddr *)&serverAddress,
          sizeof(serverAddress));

  // send data
  const char *message = "hello, server!";
  send(clientSocket, message, strlen(message), 0);

  close(clientSocket);

  return 0;
}
