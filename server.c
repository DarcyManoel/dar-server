// STANDARD C LIBRARIES
#include <stdio.h> // Standard I/O functions.
#include <stdlib.h> // General utilities.
#include <string.h> // String manipulation.
#include <time.h> // Time functions for seeding random token generation.

// FILES FOR WEB ACCESS
#include "web_html.h"
#include "web_css.h"
#include "web_js.h"

// PLATFORM-SPECIFIC NETWORKING
#ifdef _WIN32 // WINDOWS (WINSOCK)
	#include <winsock2.h> // Networking code.
	#include <ws2tcpip.h> // Internet definitions.
	#include <direct.h> // Creating folders.
	#pragma comment(lib, "ws2_32.lib") // Tells the Windows compiler to attach its network engine.
	typedef SOCKET socket_t; // Creates a custom nickname 'socket_t' for Windows's connection ID.
	#define INVALID_SOCK INVALID_SOCKET
	#define CLOSE_SOCKET closesocket
	#define READ_SOCKET(s, b, l) recv(s, b, l, 0)
	#define WRITE_SOCKET(s, b, l) send(s, b, l, 0)
	#define MAKE_DIR(d) _mkdir(d)
#else // POSIX / UNIX (MACOS, LINUX)
	#include <unistd.h> // Basic system commands.
	#include <libgen.h> // Find the executable's folder.
	#include <sys/stat.h> // Creating folders.
	#include <sys/socket.h> // Network connection commands.
	#include <netinet/in.h> // Internet address structures.
	typedef int socket_t; // A network connection ID is just an integer.
	#define INVALID_SOCK -1
	#define CLOSE_SOCKET close
	#define READ_SOCKET(s, b, l) read(s, b, l)
	#define WRITE_SOCKET(s, b, l) write(s, b, l)
	#define MAKE_DIR(d) mkdir(d, 0755) // Create folder command.
#endif

// FIXED SETTINGS
#define PORT 8000 // Traffic sent to ':8000' goes here.
#define BUFFER_SIZE 4096 // Sets a 4 KB limit for any single incoming request.
#define CHAT_FILE "data/chat.txt" // Where every chat message is stored, one per line.
#define CHAT_TEMP_FILE "data/chat.tmp" // Scratch file used while deleting a message.
#define MAX_NAME_LEN 24 // Longest display name in bytes (including the end marker).
#define MAX_TEXT_LEN 500 // Longest chat message in bytes (including the end marker).

// WEB FILE SEND HELPER
void send_asset(socket_t client, const char *mime_type, const unsigned char *data, unsigned int len) {
	char header[256]; // Reserve a small text buffer just for the HTTP delivery label.
	int h_len = snprintf(header, sizeof(header),
		"HTTP/1.1 200 OK\r\n" // Status 200: 'Success, here is the file'.
		"Content-Type: %s\r\n" // Tell the browser what kind of file is being sent (HTML, CSS, or JS).
		"Content-Length: %u\r\n\r\n", // Tell the browser the exact byte size of the file.
		mime_type, len);
	WRITE_SOCKET(client, header, h_len); // Send the HTTP delivery label first.
	WRITE_SOCKET(client, (const char *)data, len); // Send the raw file bytes immediately after.
}

// TOKEN GENERATION HELPER
void load_or_create_token(char *token_out, size_t max_len) {
	const char *filename = "data/admin_token.txt";
	FILE *file = fopen(filename, "r"); // Try opening an existing token file.
	if (file != NULL) { // Read the existing token if the file was found.
		if (fgets(token_out, (int)max_len, file) != NULL) {
			token_out[strcspn(token_out, "\r\n")] = '\0'; // Strip any trailing newline characters.
		}
		fclose(file);
	} else {
		const char charset[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
		int token_len = (max_len > 17) ? 16 : (int)max_len - 1; // Ensure the token always fits safely inside the buffer.
		srand((unsigned int)time(NULL)); // Seed the random generator with the current clock time.
		for (int i = 0; i < token_len; i++) {
			token_out[i] = charset[rand() % (sizeof(charset) - 1)];
		}
		token_out[token_len] = '\0'; // Cap the end of the token string.

		// Save the newly generated token to disk so it persists across restarts.
		file = fopen(filename, "w");
		if (file != NULL) {
			fprintf(file, "%s\n", token_out);
			fclose(file);
		}
	}
}

// PLAIN TEXT REPLY HELPER
void send_reply(socket_t client, const char *status, const char *reply) {
	char response[512]; // Small buffer, replies here are only short sentences.
	int r_len = snprintf(response, sizeof(response),
		"HTTP/1.1 %s\r\n" // Insert a status such as '200 OK' or '401 Unauthorized'.
		"Access-Control-Allow-Origin: *\r\n" // Allow the browser to read this reply.
		"Content-Type: text/plain\r\n" // Tell the browser the reply is plain text.
		"Content-Length: %zu\r\n\r\n%s", // Exact byte length followed by the reply text.
		status, strlen(reply), reply);
	WRITE_SOCKET(client, response, r_len); // Send the formatted HTTP reply once.
}

// CHAT TEXT CLEANING HELPER
void clean_field(char *dest, const char *src, size_t max_len) {
	size_t i = 0; // Position in both strings.
	while (src[i] != '\0' && i < max_len - 1) { // Stop at the end of the text or when the destination is full.
		char c = src[i];
		if (c == '\t' || c == '\r' || c == '\n') c = ' '; // Tabs and line breaks are the file's separators, so they can never be stored.
		dest[i] = c;
		i++;
	}
	dest[i] = '\0'; // Cap the end of the cleaned string.
}

// NEXT MESSAGE ID HELPER
int get_next_chat_id(void) {
	int highest_id = 0; // Tracks the largest id seen so far.
	FILE *file = fopen(CHAT_FILE, "r"); // Open the chat history for reading.
	if (file == NULL) return 1; // No file yet means this is the very first message.
	char line[1024]; // Holds one stored message line at a time.
	while (fgets(line, sizeof(line), file) != NULL) {
		int id = atoi(line); // atoi stops at the first tab, so this reads just the id at the start of the line.
		if (id > highest_id) highest_id = id;
	}
	fclose(file);
	return highest_id + 1; // Using highest + 1 (not a line count) keeps ids unique even after deletions.
}

// ADD MESSAGE HELPER
void append_chat_message(const char *name, const char *text) {
	FILE *file = fopen(CHAT_FILE, "a"); // 'a' adds to the end and creates the file if missing.
	if (file == NULL) return;
	fprintf(file, "%d\t%ld\t%s\t%s\n", get_next_chat_id(), (long)time(NULL), name, text); // id, unix time, name, text.
	fclose(file);
}

// REMOVE MESSAGE HELPER
int delete_chat_message(int target_id) {
	FILE *source = fopen(CHAT_FILE, "r"); // The current history.
	if (source == NULL) return 0;
	FILE *temp = fopen(CHAT_TEMP_FILE, "w"); // A new history that will leave out the deleted line.
	if (temp == NULL) {
		fclose(source);
		return 0;
	}
	int found = 0; // Becomes 1 if the target id was seen.
	char line[1024];
	while (fgets(line, sizeof(line), source) != NULL) {
		if (atoi(line) == target_id) { // This is the line to remove, so skip copying it.
			found = 1;
			continue;
		}
		fputs(line, temp); // Copy every other line unchanged.
	}
	fclose(source);
	fclose(temp);
	remove(CHAT_FILE); // Windows will not rename over an existing file, so delete the old one first.
	rename(CHAT_TEMP_FILE, CHAT_FILE); // The scratch file becomes the real history.
	return found;
}

// CHAT HISTORY SEND HELPER
void send_chat_file(socket_t client) {
	FILE *file = fopen(CHAT_FILE, "rb"); // Binary mode so the byte count matches what is sent.
	long file_len = 0; // Stays 0 if there are no messages yet.
	if (file != NULL) {
		fseek(file, 0, SEEK_END); // Jump to the end to measure the file.
		file_len = ftell(file);
		rewind(file); // Jump back to the start to read it.
	}
	char header[256];
	int h_len = snprintf(header, sizeof(header),
		"HTTP/1.1 200 OK\r\n"
		"Content-Type: text/plain; charset=utf-8\r\n" // Names with accents or emoji need UTF-8 declared.
		"Cache-Control: no-store\r\n" // Stops the browser showing an old copy while polling.
		"Content-Length: %ld\r\n\r\n", // Tell the browser the exact byte size of the history.
		file_len);
	WRITE_SOCKET(client, header, h_len); // Send the HTTP delivery label first.
	if (file != NULL) {
		char chunk[1024]; // The file is sent in pieces because the history can outgrow any fixed buffer.
		size_t n;
		while ((n = fread(chunk, 1, sizeof(chunk), file)) > 0) {
			WRITE_SOCKET(client, chunk, (int)n);
		}
		fclose(file);
	}
}

// PROGRAM
int main(int argc, char *argv[]) {

	// LOCK WORKING DIRECTORY TO THE EXECUTABLE'S OWN FOLDER
	#ifndef _WIN32
		char exe_path[1024];
		snprintf(exe_path, sizeof(exe_path), "%s", argv[0]); // Copy the program's full file path.
		chdir(dirname(exe_path)); // Switch working directory to the folder containing this executable.
	#endif

	MAKE_DIR("data"); // Create a 'data' subfolder inside the program's folder if it does not exist yet.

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
		#ifdef _WIN32
			WSACleanup(); // Turns Windows's networking engine back off cleanly on error.
		#endif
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
		#ifdef _WIN32
			WSACleanup(); // Turns Windows's networking engine back off cleanly on error.
		#endif
		return 1; // If another program is already using port 8000, bind() fails.
	}

	// LOAD OR GENERATE PERSISTENT ADMIN TOKEN
	char admin_token[32] = {0}; // Reserves memory to hold the active admin token.
	load_or_create_token(admin_token, sizeof(admin_token)); // Reads 'admin_token.txt' or creates it if missing.

	listen(server_fd, 5); // Switches the socket into 'waiting for visitors' mode with a queue of 5.
	printf("=== SERVER ONLINE (Port %d) ===\n", PORT);
	printf("=== ADMIN TOKEN: %s ===\n", admin_token);
	printf("Waiting for incoming connections...\n\n");
	fflush(stdout);

	// LOOP WAITING FOR REQUESTS
	while (1) {
		client_fd = accept(server_fd, (struct sockaddr *)&address, &addrlen); // Pause until a device connects.
		if (client_fd == INVALID_SOCK) continue; // If the connection dropped instantly, skip and wait again.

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
			if (strncmp(buffer, "GET / ", 6) == 0) { // Check if a browser is asking for the main landing page.
				send_asset(client_fd, "text/html", web_html, web_html_len);
			}

			// SERVE STYLING
			else if (strncmp(buffer, "GET /web.css ", 13) == 0) { // Check if the browser is asking for 'web.css'.
				send_asset(client_fd, "text/css", web_css, web_css_len);
			}

			// SERVE LOGIC
			else if (strncmp(buffer, "GET /web.js ", 12) == 0) { // Check if the browser is asking for 'web.js'.
				send_asset(client_fd, "application/javascript", web_js, web_js_len);
			}

			// SERVE CHAT HISTORY
			else if (strncmp(buffer, "GET /messages ", 14) == 0) { // Check if the browser is asking for the chat history.
				send_chat_file(client_fd);
			}

			// RECEIVE A CHAT MESSAGE (PUBLIC)
			else if (strncmp(buffer, "POST /send ", 11) == 0) { // Check if a visitor is posting a chat message.
				const char *status = "400 Bad Request"; // Default HTTP status when the message is unusable.
				const char *reply = "Message was empty."; // Default reply text when rejected.
				if (body_start != NULL) {
					char *split = strchr(body_start, '\n'); // The body is 'name', a line break, then the message.
					if (split != NULL) {
						*split = '\0'; // Cut the body in two so 'body_start' is the name and 'split + 1' is the message.
						char name[MAX_NAME_LEN];
						char text[MAX_TEXT_LEN];
						clean_field(name, body_start, sizeof(name));
						clean_field(text, split + 1, sizeof(text));
						if (name[0] == '\0') snprintf(name, sizeof(name), "Anonymous"); // Fall back when no name was given.
						if (text[0] != '\0') {
							append_chat_message(name, text);
							printf("[CHAT] %s: %s\n", name, text); // Log the chat message in the server's terminal window.
							fflush(stdout);
							status = "200 OK";
							reply = "Sent.";
						}
					}
				}
				send_reply(client_fd, status, reply);
			}

			// REMOVE A CHAT MESSAGE (ADMIN ONLY)
			else if (strncmp(buffer, "POST /delete ", 13) == 0) { // Check if someone is trying to delete a chat message.
				char expected[64];
				snprintf(expected, sizeof(expected), "\r\nx-admin-token: %s\r\n", admin_token); // Same exact header match used by the existing POST check.
				if (strstr(buffer, expected) == NULL) {
					printf("[BLOCKED] Unauthorized delete attempt.\n\n");
					fflush(stdout);
					send_reply(client_fd, "401 Unauthorized", "Unauthorized: Invalid or missing token.");
				} else if (body_start != NULL && delete_chat_message(atoi(body_start))) { // The body holds the message id.
					printf("[CHAT] Message %d deleted by admin.\n\n", atoi(body_start));
					fflush(stdout);
					send_reply(client_fd, "200 OK", "Deleted.");
				} else {
					send_reply(client_fd, "404 Not Found", "No message with that id.");
				}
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

				// ADMIN VERIFICATION
				char expected[64];
				snprintf(expected, sizeof(expected), "\r\nx-admin-token: %s\r\n", admin_token); // Match exact header line and case-sensitive token.

				const char *status = "401 Unauthorized"; // Default HTTP status when token verification fails.
				const char *reply = "Unauthorized: Invalid or missing token."; // Default reply text when rejected.
				if (strstr(buffer, expected) != NULL) { // Verify the incoming request carries the matching admin token.
					char *message = (body_start != NULL) ? body_start : "(empty)"; // Point to the message body after headers.
					printf("[IN]  %s\n", message); // Print the incoming message to the server's terminal window.
					status = "200 OK"; // Set HTTP status to approved.
					reply = "Received by server."; // Set confirmation text for valid requests.
					printf("[OUT] %s\n\n", reply); // Log the outgoing confirmation.
				} else {
					printf("[BLOCKED] Unauthorized POST attempt.\n\n"); // Log rejected attempts in the server console.
				}
				fflush(stdout); // Force terminal output to print immediately.

				int r_len = snprintf(response, sizeof(response),
					"HTTP/1.1 %s\r\n" // Insert either '200 OK' or '401 Unauthorized'.
					"Access-Control-Allow-Origin: *\r\n" // Allow the browser to read this reply.
					"Content-Type: text/plain\r\n" // Tell the browser the reply is plain text.
					"Content-Length: %zu\r\n\r\n%s", // Exact byte length followed by the reply text.
					status, strlen(reply), reply);
				WRITE_SOCKET(client_fd, response, r_len); // Send the formatted HTTP reply once.
			}
		}
		CLOSE_SOCKET(client_fd); // Stop the connection with this specific visitor to continue the loop for listening for connections.
	}
	return 0; // Report to the operating system that this program is finished with zero errors.
}