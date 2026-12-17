// STANDARD C LIBRARIES
#include <stdio.h> // Standard I/O functions.
#include <stdlib.h> // General utilities.
#include <string.h> // String manipulation.

// PLATFORM-SPECIFIC NETWORKING
#ifdef _WIN32

	// WINDOWS (WINSOCK)
	#include <winsock2.h> // Windows's built-in networking code.
	#include <ws2tcpip.h> // Extra Windows internet definitions.
	#pragma comment(lib, "ws2_32.lib") // Tells the Windows compiler to attach its network engine.
	typedef SOCKET socket_t; // Creates a custom nickname 'socket_t' for Windows's connection ID.
	#define INVALID_SOCK INVALID_SOCKET // Nickname for the error value Windows gives when a connection fails.
	#define CLOSE_SOCKET closesocket // Nickname for Windows's 'stop' command.
	#define READ_SOCKET(s, b, l) recv(s, b, l, 0) // Nickname for Windows's 'receive data' command.
	#define WRITE_SOCKET(s, b, l) send(s, b, l, 0) // Nickname for Windows's 'send data' command.

#else

	// POSIX / UNIX (MACOS, LINUX)
	#include <unistd.h> // Gives macOS basic system commands.
	#include <sys/socket.h> // Gives macOS network connection commands.
	#include <netinet/in.h> // Gives macOS internet address structures.
	typedef int socket_t; // a network connection ID is just an integer.
	#define INVALID_SOCK -1 // On macOS, -1 means a network connection failed to open.
	#define CLOSE_SOCKET close // Nickname for macOS's 'stop' command.
	#define READ_SOCKET(s, b, l) read(s, b, l) // Nickname for macOS's 'receive data' command.
	#define WRITE_SOCKET(s, b, l) write(s, b, l) // Nickname for macOS's 'send data' command.

#endif

// FIXED SETTINGS
#define PORT 8000 // Traffic sent to ':8000' goes here.
#define BUFFER_SIZE 4096 // Sets a 4 KB limit for any single incoming or outgoing message.

// PROGRAM
int main() {

	// TURN ON NETWORKING ON WINDOWS (WINSOCK)
	#ifdef _WIN32
		WSADATA wsa;
		if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
			printf("Windows networking failed to start.\n");
			return 1; // Returning 1 tells the operating system the program stopped due to an error.
		}
	#endif

	// RESERVE MEMORY SLOTS
	socket_t server_fd; // Holds the ID number for the main listening line.
	socket_t client_fd; // Holds the temporary ID number for a single visitor who just connected.
	int opt = 1; // '1' (meaning Yes/On) used to skip the timeout after a server stops.
	struct sockaddr_in address; // A grouped container holding 3 settings: IP version, IP address, and Port number.
	socklen_t addrlen = sizeof(address); // Measures how many bytes of memory 'address' takes up.
	char buffer[BUFFER_SIZE]; // Reserves a row of 4,096 empty character slots in RAM to hold incoming text.

	// CREATE THE NETWORK ENDPOINT
	server_fd = socket(AF_INET, SOCK_STREAM, 0);
	if (server_fd == INVALID_SOCK) {
		perror("Failed to create socket");
		return 1;
	}
	setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, (const char *)&opt, sizeof(opt)); // When a server stops, the operating system locks that port number for ~30 seconds. SO_REUSEADDR allows the server to restart immediately after recompiling.

	// FILL IN THE ADDRESS CONTAINER
	address.sin_family = AF_INET; // Set address type to standard IPv4.
	address.sin_addr.s_addr = INADDR_ANY; // Accept connections from ANY source (this computer, local Wi-Fi, or VPN).
	address.sin_port = htons(PORT); // Different computer chips store numbers backwards or forwards in memory, htons() flips 8000 into the universal network order all routers expect.

	// CLAIM PORT 8000 AND START LISTENING
	if (bind(server_fd, (struct sockaddr *)&address, sizeof(address)) < 0) {
		perror("Failed to claim port 8000");
		CLOSE_SOCKET(server_fd);
		return 1; // If another program is already using port 8000, bind() fails and returns a negative number.
	}
	listen(server_fd, 5); // switches the socket into 'waiting for visitors' mode with a maximum of 5 simultaneous connections.
	printf("=== SERVER ONLINE (Port %d) ===\n", PORT);
	printf("Waiting for incoming POST requests...\n\n");

	// LOOP WAITING FOR A PROMPT
	while (1) {
		client_fd = accept(server_fd, (struct sockaddr *)&address, &addrlen); // freeze the program until a device connects, when a message arrives, accept() wakes up and hands back a private connection ID (client_fd).
		if (client_fd == INVALID_SOCK) continue; // If the connection dropped instantly, skip and wait again.
		memset(buffer, 0, BUFFER_SIZE); // fills all 4,096 slots of the buffer with zeros, otherwise long messages bleeds into new shorter messages.
		int total_read = 0;
		int content_length = 0;
		char *body_start = NULL;
		while (total_read < BUFFER_SIZE - 1) {
			int n = READ_SOCKET(client_fd, buffer + total_read, (BUFFER_SIZE - 1) - total_read);
			if (n <= 0) break; // Connection closed or error.
			total_read += n;
			buffer[total_read] = '\0';

			if (body_start == NULL) { // Once we have the full headers, check how big the body should be.
				body_start = strstr(buffer, "\r\n\r\n");
				if (body_start != NULL) {
					body_start += 4; // Point to start of message body.
					char *cl = strstr(buffer, "Content-Length:");
					if (cl == NULL) cl = strstr(buffer, "content-length:"); // Proxies often lowercase headers.
					if (cl != NULL) {
						content_length = atoi(cl + 15);
					}
				}
			}

			if (body_start != NULL && (total_read - (body_start - buffer)) >= content_length) { // Stop reading once we have headers + full body.
				break;
			}
		}
		int bytes_read = total_read;
		if (bytes_read > 0) { // Only process the request if at least 1 character was actually received.
			char response[BUFFER_SIZE]; // Reserves 4,096 empty slots for an outgoing response.
			memset(response, 0, sizeof(response)); // Wipes the 4,096 slots clean with zeros.

			// BROWSER PERMISSION CHECK
			if (strncmp(buffer, "OPTIONS ", 8) == 0) { // Check for a validity message before sending any data.
				snprintf(response, sizeof(response), // Safely build a formatted text block inside the response message.
					"HTTP/1.1 204 No Content\r\n" // Status 204: "Request understood, sending empty approval".
					"Access-Control-Allow-Origin: *\r\n" // Grant permission to any webpage address.
					"Access-Control-Allow-Methods: POST, OPTIONS\r\n"
					"Access-Control-Allow-Headers: Content-Type\r\n\r\n");
			}

			// INCOMING DATA MESSAGE ('POST')
			else if (strncmp(buffer, "POST ", 5) == 0) { // Check for a data packet.
				char *message = strstr(buffer, "\r\n\r\n"); // Find location of content after headers.
				if (message != NULL) {
					message += 4; // Skip past the blank line.
				} else {
					message = "(empty)"; // Fallback text if no message body was found.
				}
				printf("[IN]  %s\n", message); // Print the message to the server's local console window.
				const char *reply = "Received by server."; // Confirm message as received in response to sender.
				snprintf(response, sizeof(response), // Wrap the reply in standard HTTP format so web browsers accept it.
					"HTTP/1.1 200 OK\r\n" // Status 200: 'Success'.
					"Access-Control-Allow-Origin: *\r\n" // Allow the browser to read this reply.
					"Content-Type: text/plain\r\n" // Tell the browser the message is plain text, not HTML.
					"Content-Length: %zu\r\n\r\n%s", // Exact byte length so the browser knows when to stop reading.
					strlen(reply), reply);
				printf("[OUT] %s\n\n", reply);
			}
			WRITE_SOCKET(client_fd, response, (int)strlen(response)); // Push the finished response back across the network
		}
		CLOSE_SOCKET(client_fd); // Stop the connection with this specific visitor to continue the loop for listening for connections.
	}
	// SHUTDOWN CLEANUP
	CLOSE_SOCKET(server_fd);
	#ifdef _WIN32
		WSACleanup(); // Turns Windows's networking engine back off cleanly
	#endif
	return 0; // Report to the operating system that this program is finished with zero errors.
}