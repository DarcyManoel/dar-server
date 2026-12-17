// STANDARD C LIBRARIES
#include <stdio.h>  // Standard I/O functions.
#include <stdlib.h> // General utilities.
#include <string.h> // String manipulation.

// FILES FOR WEB ACCESS
#include "web_html.h"
#include "web_css.h"
#include "web_js.h"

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
	typedef int socket_t; // A network connection ID is just an integer.
	#define INVALID_SOCK -1 // On macOS, -1 means a network connection failed to open.
	#define CLOSE_SOCKET close // Nickname for macOS's 'stop' command.
	#define READ_SOCKET(s, b, l) read(s, b, l) // Nickname for macOS's 'receive data' command.
	#define WRITE_SOCKET(s, b, l) write(s, b, l) // Nickname for macOS's 'send data' command.

#endif

// FIXED SETTINGS
#define PORT 8000 // Traffic sent to ':8000' goes here.
#define BUFFER_SIZE 4096 // Sets a 4 KB limit for any single incoming request.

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
	setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, (const char *)&opt, sizeof(opt)); // Allows the server to restart immediately after recompiling.

	// FILL IN THE ADDRESS CONTAINER
	address.sin_family = AF_INET; // Set address type to standard IPv4.
	address.sin_addr.s_addr = INADDR_ANY; // Accept connections from ANY source (this computer, local Wi-Fi, or VPN).
	address.sin_port = htons(PORT); // Flips 8000 into the universal network byte order routers expect.

	// CLAIM PORT 8000 AND START LISTENING
	if (bind(server_fd, (struct sockaddr *)&address, sizeof(address)) < 0) {
		perror("Failed to claim port 8000");
		CLOSE_SOCKET(server_fd);
		return 1; // If another program is already using port 8000, bind() fails.
	}
	listen(server_fd, 5); // Switches the socket into 'waiting for visitors' mode with a queue of 5.
	printf("=== SERVER ONLINE (Port %d) ===\n", PORT);
	printf("Waiting for incoming connections...\n\n");
	fflush(stdout);

	// LOOP WAITING FOR REQUESTS
	while (1) {
		client_fd = accept(server_fd, (struct sockaddr *)&address, &addrlen); // Pause until a device connects.
		if (client_fd == INVALID_SOCK) continue; // If the connection dropped instantly, skip and wait again.
		memset(buffer, 0, BUFFER_SIZE); // Wipe all 4,096 slots of the buffer with zeros.

		// READ FULL INCOMING REQUEST (HANDLES SPLIT TCP PACKETS FROM PROXIES)
		int total_read = 0; // Tracks total bytes received so far.
		int content_length = 0; // Tracks expected message body size from HTTP headers.
		char *body_start = NULL; // Points to where the message body begins after headers.

		while (total_read < BUFFER_SIZE - 1) {
			int n = READ_SOCKET(client_fd, buffer + total_read, (BUFFER_SIZE - 1) - total_read); // Read incoming chunk.
			if (n <= 0) break; // Stop if the sender closed the connection or an error occurred.
			total_read += n;
			buffer[total_read] = '\0'; // Keep the text properly null-terminated.
			if (body_start == NULL) { // Once headers finish arriving, check if there is a message body to wait for.
				body_start = strstr(buffer, "\r\n\r\n"); // Find the blank line ending the headers.
				if (body_start != NULL) {
					body_start += 4; // Move past the 4 blank-line characters.
					char *cl = strstr(buffer, "Content-Length:"); // Look for standard header name.
					if (cl == NULL) cl = strstr(buffer, "content-length:"); // Look for lowercase header name (Tailscale proxy).
					if (cl != NULL) {
						content_length = atoi(cl + 15); // Convert the text number into an integer.
					}
				}
			}
			if (body_start != NULL && (total_read - (body_start - buffer)) >= content_length) { // Stop reading once we have received both headers and the full body.
				break;
			}
		}

		// PROCESS THE REQUEST IF DATA ARRIVED
		if (total_read > 0) {
			char response[BUFFER_SIZE]; // Reserves 4,096 empty slots for outgoing HTTP replies.
			memset(response, 0, sizeof(response)); // Wipes the outgoing buffer clean.

			// SERVE MAIN WEBPAGE
			if (strncmp(buffer, "GET / ", 6) == 0) { // Check if a browser is asking for 'the main landing page'.
				char header[256]; // Reserve a small text buffer just for the HTTP label.
				snprintf(header, sizeof(header),
					"HTTP/1.1 200 OK\r\n" // Status 200: 'Success, here is the page'.
					"Content-Type: text/html\r\n" // Tell the browser to draw this data as an HTML webpage.
					"Content-Length: %u\r\n\r\n", // Tell the browser the exact byte size of the HTML file.
					web_html_len);
				WRITE_SOCKET(client_fd, header, (int)strlen(header)); // Send the HTTP label first.
				WRITE_SOCKET(client_fd, (const char *)web_html, web_html_len); // Send the HTML bytes immediately after.
			}

			// SERVE STYLING
			else if (strncmp(buffer, "GET /web.css ", 13) == 0) { // Check if the browser is asking for 'web.css'.
				char header[256]; // Reserve a small text buffer for the HTTP label.
				snprintf(header, sizeof(header),
					"HTTP/1.1 200 OK\r\n" // Status 200: 'Success'.
					"Content-Type: text/css\r\n" // Tell the browser this file contains CSS styling rules.
					"Content-Length: %u\r\n\r\n", // Exact byte size of the CSS file.
					web_css_len);
				WRITE_SOCKET(client_fd, header, (int)strlen(header)); // Send the HTTP label.
				WRITE_SOCKET(client_fd, (const char *)web_css, web_css_len); // Send the CSS bytes.
			}

			// SERVE LOGIC
			else if (strncmp(buffer, "GET /web.js ", 12) == 0) { // Check if the browser is asking for 'web.js'.
				char header[256]; // Reserve a small text buffer for the HTTP label.
				snprintf(header, sizeof(header),
					"HTTP/1.1 200 OK\r\n" // Status 200: 'Success'.
					"Content-Type: application/javascript\r\n" // Tell the browser to run this file as JavaScript.
					"Content-Length: %u\r\n\r\n", // Exact byte size of the JS file.
					web_js_len);
				WRITE_SOCKET(client_fd, header, (int)strlen(header)); // Send the HTTP label.
				WRITE_SOCKET(client_fd, (const char *)web_js, web_js_len); // Send the JavaScript bytes.
			}

			// BROWSER PERMISSION CHECK
			else if (strncmp(buffer, "OPTIONS ", 8) == 0) { // Check if a browser is asking for permission before sending data.
				snprintf(response, sizeof(response),
					"HTTP/1.1 204 No Content\r\n" // Status 204: 'Understood, sending empty approval'.
					"Access-Control-Allow-Origin: *\r\n" // Allow any webpage address to talk to this server.
					"Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n" // List the allowed request types.
					"Access-Control-Allow-Headers: Content-Type\r\n\r\n"); // Allow standard content labels.
				WRITE_SOCKET(client_fd, response, (int)strlen(response)); // Send the permission approval back.
			}

			// INCOMING DATA MESSAGE
			else if (strncmp(buffer, "POST ", 5) == 0) { // Check if a device is sending a message payload.
				char *message = strstr(buffer, "\r\n\r\n"); // Locate the blank line separating headers from the message body.
				if (message != NULL) {
					message += 4; // Skip past the 4 blank-line characters (\r\n\r\n) to reach the actual text.
				} else {
					message = "(empty)"; // Fallback label if no body text was attached.
				}
				printf("[IN]  %s\n", message); // Print the incoming message to the server's terminal window.
				fflush(stdout); // Force the terminal to print immediately instead of waiting in memory.

				const char *reply = "Received by server."; // Plain-text confirmation message to send back.
				snprintf(response, sizeof(response),
					"HTTP/1.1 200 OK\r\n" // Status 200: 'Success'.
					"Access-Control-Allow-Origin: *\r\n" // Allow the browser to read this reply.
					"Content-Type: text/plain\r\n" // Tell the browser the message is plain text, not HTML.
					"Content-Length: %zu\r\n\r\n%s", // Exact byte length so the browser knows when to stop reading.
					strlen(reply), reply);
				printf("[OUT] %s\n\n", reply);
			}
			WRITE_SOCKET(client_fd, response, (int)strlen(response)); // Push the finished response back across the network.
		}
		CLOSE_SOCKET(client_fd); // Stop the connection with this specific visitor to continue the loop for listening for connections.
	}
	// SHUTDOWN CLEANUP
	CLOSE_SOCKET(server_fd);
	#ifdef _WIN32
		WSACleanup(); // Turns Windows's networking engine back off cleanly.
	#endif
	return 0; // Report to the operating system that this program is finished with zero errors.
}