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
#define MAX_NAME_CHANGES 5 // How many times a client may change the name it started with.
#define CLIENTS_FILE "data/clients.txt" // Where every known client is stored, one per line.
#define CLIENTS_TEMP_FILE "data/clients.tmp" // Scratch file used while saving the client list.
#define ONLINE_TIMEOUT_SECONDS 10 // A client not heard from for this long is shown as offline.
#define CLIENT_SAVE_SECONDS 30 // The client file is rewritten at most this often, so constant heartbeats do not hammer the disk.
#define FORGET_AFTER_SECONDS (60 * 60 * 24 * 30) // A client not seen for 30 days is forgotten completely. Change the 30 to change the time.
#define ADMINS_FILE "data/admins.txt" // The ids of clients that have unlocked the admin role, one per line.
#define ROLE_USER 0 // The default role everyone starts with.
#define ROLE_ADMIN 1 // Given to a client once it enters the correct admin token.

// KNOWN CLIENT TABLE
typedef struct {
	time_t last_seen; // Clock time of the most recent heartbeat.
	int number; // Permanent client number, used to build the starting name such as 'anon3'.
	int name_count; // How many names are stored. 1 means only the starting name, the maximum is MAX_NAME_CHANGES + 1.
	int role; // ROLE_USER or ROLE_ADMIN. It is not stored in the clients file, the admins file remembers it instead.
	char id[33]; // Random id made by the browser.
	char names[MAX_NAME_CHANGES + 1][MAX_NAME_LEN]; // Every name this client has had, oldest first. The last one stored is the current name.
} client_slot;
client_slot *clients = NULL; // The list of every known client. It starts empty and grows as needed, so there is no maximum.
int client_count = 0; // How many clients are in the list.
int client_capacity = 0; // How many clients the list has room for before it must grow.
int next_client_number = 1; // The number the next brand new client receives. It only ever goes up, so no number is handed out twice.
int clients_dirty = 0; // 1 when something changed since the last save to disk.
time_t clients_last_saved = 0; // Clock time of the last save to disk.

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

// FIND CLIENT HELPER
int find_client(const char *id) {
	for (int i = 0; i < client_count; i++) {
		if (strcmp(clients[i].id, id) == 0) return i; // Found, so give back its position in the list.
	}
	return -1; // Not in the list.
}

// CURRENT NAME HELPER
const char *current_name(int index) {
	return clients[index].names[clients[index].name_count - 1]; // The newest stored name is the current one.
}

// ADD CLIENT TO LIST HELPER
int add_client(const char *id, int number, time_t last_seen) {
	if (client_count == client_capacity) { // The list is full, so make it bigger.
		int new_capacity = (client_capacity == 0) ? 16 : client_capacity * 2; // Doubling means growing is rare.
		client_slot *grown = realloc(clients, (size_t)new_capacity * sizeof(client_slot)); // Resize, keeping the existing entries.
		if (grown == NULL) return -1; // Out of memory, so the client is simply not added.
		clients = grown;
		client_capacity = new_capacity;
	}
	memset(&clients[client_count], 0, sizeof(client_slot)); // Start from a clean, empty slot.
	snprintf(clients[client_count].id, sizeof(clients[client_count].id), "%s", id);
	clients[client_count].number = number;
	clients[client_count].last_seen = last_seen;
	client_count++;
	return client_count - 1; // The caller fills in the names.
}

// RECORD CLIENT ACTIVITY HELPER
int record_client(const char *id) {
	time_t now = time(NULL); // The moment this contact arrived.
	clients_dirty = 1; // Something changed (at least the last seen time), so a save is now owed.
	int index = find_client(id);
	if (index != -1) { // This client is already known, so just refresh it.
		clients[index].last_seen = now;
		return index;
	}
	index = add_client(id, next_client_number, now); // A brand new client takes the next number.
	if (index == -1) return -1;
	snprintf(clients[index].names[0], MAX_NAME_LEN, "anon%d", next_client_number); // Its starting name is 'anon' plus its number.
	clients[index].name_count = 1;
	next_client_number++;
	clients_last_saved = 0; // Pretend the last save was long ago so the next request saves immediately.
	return index;
}

// CHANGE CLIENT NAME HELPER
int rename_client(int index, const char *new_name) {
	if (clients[index].name_count - 1 >= MAX_NAME_CHANGES) return 1; // Every change has been used, so refuse. 1 means 'no changes left'.
	if (strcmp(current_name(index), new_name) == 0) return 2; // 2 means 'that is already the name'.
	snprintf(clients[index].names[clients[index].name_count], MAX_NAME_LEN, "%s", new_name); // The new name goes after the old ones, so the history is kept.
	clients[index].name_count++;
	clients_dirty = 1;
	clients_last_saved = 0; // Save the change on the next request.
	return 0; // 0 means success.
}

// MAKE CLIENT AN ADMIN HELPER
void make_client_admin(int index) {
	if (clients[index].role == ROLE_ADMIN) return; // Already an admin, so there is nothing new to save.
	clients[index].role = ROLE_ADMIN;
	FILE *file = fopen(ADMINS_FILE, "a"); // 'a' adds to the end and creates the file if missing.
	if (file == NULL) return;
	fprintf(file, "%s\n", clients[index].id); // Remember the id so the role survives a restart.
	fclose(file);
}

// LOAD ADMINS HELPER
void load_admins(void) {
	FILE *file = fopen(ADMINS_FILE, "r"); // Try opening the admin list from the last run.
	if (file == NULL) return; // No file yet means nobody has unlocked the role.
	char line[64]; // Holds one saved client id at a time.
	while (fgets(line, sizeof(line), file) != NULL) {
		line[strcspn(line, "\r\n")] = '\0'; // Strip the trailing line break.
		int index = find_client(line);
		if (index != -1) clients[index].role = ROLE_ADMIN; // Hand the role back to a client that is already loaded.
	}
	fclose(file);
}

// FORGET OLD CLIENTS HELPER
void forget_old_clients(void) {
	static time_t last_checked = 0; // Remembers when this last ran. 'static' keeps the value between calls.
	time_t now = time(NULL);
	if (now - last_checked < 60) return; // Checking once a minute is plenty for a 30 day limit.
	last_checked = now;
	int kept = 0; // How many clients survive the clean-up.
	for (int i = 0; i < client_count; i++) {
		if (clients[i].role != ROLE_ADMIN && now - clients[i].last_seen > FORGET_AFTER_SECONDS) continue; // Too old, so it is not copied forward and is gone. Admins are exempt, so their role is never lost.
		if (kept != i) clients[kept] = clients[i]; // Slide survivors left to fill the gaps, keeping their order.
		kept++;
	}
	if (kept != client_count) { // At least one client was forgotten.
		client_count = kept;
		clients_dirty = 1;
		clients_last_saved = 0; // Save the shorter list on the next request.
	}
}

// SAVE CLIENT LIST HELPER
void save_clients(void) {
	FILE *file = fopen(CLIENTS_TEMP_FILE, "w"); // Write a fresh copy to a scratch file first.
	if (file == NULL) return;
	fprintf(file, "%d\n", next_client_number); // The first line is the number the next new client will get.
	for (int i = 0; i < client_count; i++) {
		fprintf(file, "%s\t%d\t%ld", clients[i].id, clients[i].number, (long)clients[i].last_seen); // id, client number, last seen unix time.
		for (int n = 0; n < clients[i].name_count; n++) {
			fprintf(file, "\t%s", clients[i].names[n]); // Then every name this client has had, oldest first.
		}
		fputc('\n', file);
	}
	fclose(file);
	remove(CLIENTS_FILE); // Windows will not rename over an existing file, so delete the old one first.
	rename(CLIENTS_TEMP_FILE, CLIENTS_FILE); // The scratch file becomes the real list.
}

// SAVE CLIENT LIST IF ENOUGH TIME HAS PASSED HELPER
void save_clients_if_due(void) {
	time_t now = time(NULL);
	if (!clients_dirty || now - clients_last_saved < CLIENT_SAVE_SECONDS) return; // Nothing changed, or it was saved recently.
	save_clients();
	clients_dirty = 0;
	clients_last_saved = now;
}

// LOAD CLIENT LIST HELPER
void load_clients(void) {
	FILE *file = fopen(CLIENTS_FILE, "r"); // Try opening the saved list from the last run.
	if (file == NULL) return; // No file yet means nobody has connected before.
	char line[512]; // Holds one saved client line at a time. The longest possible line is about 210 bytes.
	if (fgets(line, sizeof(line), file) != NULL) { // The first line is the next client number.
		next_client_number = atoi(line);
		if (next_client_number < 1) next_client_number = 1;
	}
	while (fgets(line, sizeof(line), file) != NULL) {
		line[strcspn(line, "\r\n")] = '\0'; // Strip the trailing line break.
		char *id = strtok(line, "\t"); // strtok cuts the line at each tab, one piece per call.
		char *number_text = strtok(NULL, "\t");
		char *last_seen_text = strtok(NULL, "\t");
		char *name = strtok(NULL, "\t"); // The first stored name.
		if (id == NULL || number_text == NULL || last_seen_text == NULL || name == NULL) continue; // Skip damaged lines.
		int index = add_client(id, atoi(number_text), (time_t)atol(last_seen_text));
		if (index == -1) continue;
		while (name != NULL && clients[index].name_count <= MAX_NAME_CHANGES) { // Every remaining piece is another name, up to the limit.
			snprintf(clients[index].names[clients[index].name_count], MAX_NAME_LEN, "%s", name);
			clients[index].name_count++;
			name = strtok(NULL, "\t");
		}
		if (clients[index].number >= next_client_number) next_client_number = clients[index].number + 1; // Guard against a counter that fell behind.
	}
	fclose(file);
}

// BUILD CLIENT LIST HELPER
char *build_client_list(const char *viewer_id, unsigned int *len_out) {
	size_t capacity = (size_t)client_count * (MAX_NAME_LEN + 64) + 1; // Every line is far shorter than name length plus 64, so this always fits. It is sized from the client count, so it has no maximum either.
	char *out = malloc(capacity);
	if (out == NULL) {
		*len_out = 0;
		return NULL;
	}
	time_t now = time(NULL);
	size_t used = 0; // How many bytes of 'out' are filled so far.
	out[0] = '\0'; // Start with an empty list.
	for (int i = 0; i < client_count; i++) {
		int is_online = (now - clients[i].last_seen <= ONLINE_TIMEOUT_SECONDS); // Heard from recently means online.
		int is_viewer = (strcmp(clients[i].id, viewer_id) == 0); // 1 marks the line belonging to whoever asked, so the page can add '(you)'.
		int changes_left = is_viewer ? MAX_NAME_CHANGES - (clients[i].name_count - 1) : 0; // Only the asker is told how many name changes they have left.
		used += (size_t)snprintf(out + used, capacity - used, "%s\t%d\t%d\t%ld\t%d\t%d\n", current_name(i), is_online, is_viewer, (long)clients[i].last_seen, changes_left, clients[i].role); // One line per client: name, online flag, you flag, last seen, changes left, role. Ids are never sent out.
	}
	*len_out = (unsigned int)used;
	return out; // The caller must free this once it has been sent.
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
void append_chat_message(const char *name, const char *text, int role) {
	FILE *file = fopen(CHAT_FILE, "a"); // 'a' adds to the end and creates the file if missing.
	if (file == NULL) return;
	fprintf(file, "%d\t%ld\t%s\t%s\t%d\n", get_next_chat_id(), (long)time(NULL), name, text, role); // id, unix time, name, text, the author's role at the time. The role goes last so older lines without it still read correctly.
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

	// LOAD EVERY CLIENT SEEN IN EARLIER RUNS
	load_clients(); // They all show as offline until their page sends its next heartbeat. Any older than the forget limit are dropped by the first clean-up.
	load_admins(); // Must come after the clients are loaded, because it hands the admin role to clients already in the list.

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
					char *split = strchr(body_start, '\n'); // The body is the client id, a line break, then the message.
					if (split != NULL) {
						*split = '\0'; // Cut the body in two so 'body_start' is the client id and 'split + 1' is the message.
						char client_id[33];
						char text[MAX_TEXT_LEN];
						clean_field(client_id, body_start, sizeof(client_id));
						clean_field(text, split + 1, sizeof(text));
						if (client_id[0] != '\0' && text[0] != '\0') {
							int index = record_client(client_id); // Look the client up, creating it if this is its first contact. The server decides the name, so nobody can post under a name they have not been given.
							if (index == -1) {
								status = "500 Internal Server Error";
								reply = "Out of memory.";
							} else {
								const char *name = current_name(index);
								append_chat_message(name, text, clients[index].role); // The role is stamped on the message now, so later changes to the role do not rewrite history.
								printf("[CHAT] %s: %s\n", name, text); // Log the chat message in the server's terminal window.
								fflush(stdout);
								status = "200 OK";
								reply = "Sent.";
							}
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

			// CHANGE A CLIENT'S NAME (PUBLIC, BUT LIMITED PER CLIENT)
			else if (strncmp(buffer, "POST /rename ", 13) == 0) { // Check if a client wants a different name.
				char client_id[33] = {0};
				char new_name[MAX_NAME_LEN] = {0};
				if (body_start != NULL) {
					char *split = strchr(body_start, '\n'); // The body is the client id, a line break, then the new name.
					if (split != NULL) {
						*split = '\0'; // Cut the body in two so 'body_start' is the id and 'split + 1' is the new name.
						clean_field(client_id, body_start, sizeof(client_id));
						clean_field(new_name, split + 1, sizeof(new_name));
					}
				}
				int index = (client_id[0] != '\0') ? find_client(client_id) : -1; // Only known clients can rename.
				if (new_name[0] == '\0' || index == -1) {
					send_reply(client_fd, "400 Bad Request", "Missing name or unknown client.");
				} else {
					char old_name[MAX_NAME_LEN];
					snprintf(old_name, sizeof(old_name), "%s", current_name(index)); // Keep the old name for the log line below.
					int result = rename_client(index, new_name); // The limit is enforced here, so skipping the page's checks does not help anyone.
					if (result == 0) {
						printf("[NAME] %s is now %s\n\n", old_name, new_name); // Renames are rare, so logging them is safe.
						fflush(stdout);
						send_reply(client_fd, "200 OK", "Name changed.");
					} else if (result == 1) {
						send_reply(client_fd, "403 Forbidden", "No name changes left.");
					} else {
						send_reply(client_fd, "400 Bad Request", "That is already your name.");
					}
				}
			}

			// REGISTER A CLIENT AND SEND THE CONNECTIONS LIST (PUBLIC)
			else if (strncmp(buffer, "POST /heartbeat ", 16) == 0) { // Check if a page is saying 'I am still here'.
				char client_id[33] = {0};
				if (body_start != NULL) clean_field(client_id, body_start, sizeof(client_id)); // The body is just the client id. The server decides the name.
				if (client_id[0] == '\0') {
					send_reply(client_fd, "400 Bad Request", "Missing client id.");
				} else {
					record_client(client_id);
					unsigned int list_len = 0;
					char *client_list = build_client_list(client_id, &list_len);
					if (client_list == NULL) {
						send_reply(client_fd, "500 Internal Server Error", "Out of memory.");
					} else {
						send_asset(client_fd, "text/plain; charset=utf-8", (const unsigned char *)client_list, list_len); // Reuse the file sender: the list is just text of any length.
						free(client_list); // Hand the memory back now that it has been sent.
					}
				}
			}

			// UNLOCK THE ADMIN ROLE (NEEDS THE ADMIN TOKEN)
			else if (strncmp(buffer, "POST /unlock ", 13) == 0) { // Check if a client is trying to become an admin.
				char expected[64];
				snprintf(expected, sizeof(expected), "\r\nx-admin-token: %s\r\n", admin_token); // Same exact header match used by the delete route.
				char client_id[33] = {0};
				if (body_start != NULL) clean_field(client_id, body_start, sizeof(client_id)); // The body is just the client id.
				if (strstr(buffer, expected) == NULL) {
					printf("[BLOCKED] Wrong admin token on an unlock attempt.\n\n");
					fflush(stdout);
					send_reply(client_fd, "401 Unauthorized", "Unauthorized: Invalid or missing token.");
				} else if (client_id[0] == '\0') {
					send_reply(client_fd, "400 Bad Request", "Missing client id.");
				} else {
					int index = record_client(client_id); // Look the client up, creating it if needed.
					if (index == -1) {
						send_reply(client_fd, "500 Internal Server Error", "Out of memory.");
					} else {
						make_client_admin(index);
						printf("[ROLE] %s is now an admin.\n\n", current_name(index));
						fflush(stdout);
						send_reply(client_fd, "200 OK", "Admin unlocked.");
					}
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
		forget_old_clients(); // Drop anyone not seen for 30 days (checks at most once a minute).
		save_clients_if_due(); // Write the client list to disk if something changed and 30 seconds have passed (or a new client, name change or forgotten client is waiting).
	}
	return 0; // Report to the operating system that this program is finished with zero errors.
}