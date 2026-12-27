// STANDARD C LIBRARIES
#define _CRT_RAND_S // Lets Windows provide rand_s, its secure random number source. It must come before stdlib.h.
#include <stdio.h> // Standard I/O functions.
#include <stdlib.h> // General utilities.
#include <string.h> // String manipulation.
#include <time.h> // Time functions for message and client timestamps.
#include <signal.h> // Ignoring the signal raised when a browser hangs up mid-download.

// FILES FOR WEB ACCESS
#include "web_html.h"
#include "web_css.h"
#include "web_js.h"

// PLATFORM-SPECIFIC NETWORKING
#ifdef _WIN32 // WINDOWS (WINSOCK)
	#include <winsock2.h> // Networking code.
	#include <ws2tcpip.h> // Internet definitions.
	#include <direct.h> // Creating folders.
	#include <io.h> // Listing a folder.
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
	#include <sys/stat.h> // Creating folders and reading file details.
	#include <dirent.h> // Listing a folder.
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
#define BUFFER_SIZE 4096 // Sets a 4 KB limit for any single incoming request, apart from file uploads, which stream to disk.
#define UPLOAD_DIR "data/uploads" // Where uploaded files are stored, under names the server chooses.
#define MAX_UPLOAD_BYTES (10 * 1024 * 1024) // Largest file accepted. The page checks the same figure before sending.
#define UPLOAD_TIME_LIMIT_SECONDS 60 // A slower upload is abandoned, because everyone else waits while it runs.
#define SOCKET_TIMEOUT_SECONDS 10 // A connection that goes silent this long is dropped so it cannot freeze the server.
#define VIDEO_CHUNK_BYTES (1024 * 1024) // Most sent for an open-ended video request, so one viewer cannot hold up the server for long.
#define ROOMS_FILE "data/rooms.txt" // The next room id on the first line, then one room per line in display order: id, name.
#define NEXT_ID_FILE "data/next_id.txt" // The lowest id the next message may use, so ids are never reused after deleting.
#define MAX_ROOMS 50
#define MAX_ROOM_NAME_LEN 33 // Longest room name in bytes (including the end marker).
#define MAX_FILE_NAME_LEN 100 // Longest original file name kept, in bytes (including the end marker).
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
#define DEVICES_FILE "data/devices.txt" // Extra devices linked to an account, one per line: device id, tab, account id.
#define LINK_CODE_SECONDS 120 // Each account's linking code changes this often. The one before it still works for one more period.
#define LINK_CODE_ATTEMPTS 5 // Wrong guesses allowed per period, counted across everyone, before linking pauses.
#define ROLE_USER 0 // The default role everyone starts with.
#define ROLE_ADMIN 1 // Held by the very first client ever, and by anyone an existing admin appoints.

// KNOWN CLIENT TABLE
typedef struct {
	time_t first_seen; // Clock time of the very first contact, or 0 when it is not known (clients saved before this was recorded).
	time_t last_seen; // Clock time of the most recent heartbeat.
	int number; // Permanent client number, used to build the starting name such as 'anon3'.
	int name_count; // How many names are stored. 1 means only the starting name, the maximum is MAX_NAME_CHANGES + 1.
	int role; // ROLE_USER or ROLE_ADMIN. It is not stored in the clients file, the admins file remembers it instead.
	char id[33]; // Random id made by the browser.
	unsigned int link_code; // The linking code last shown to this account. Kept in memory only.
	unsigned int previous_link_code; // The one before it, so a code typed just as it changes still works.
	long link_period; // Which time period 'link_code' was made in, 0 when there is no usable code.
	char names[MAX_NAME_CHANGES + 1][MAX_NAME_LEN]; // Every name this client has had, oldest first. The last one stored is the current name.
	int name_roles[MAX_NAME_CHANGES + 1]; // The highest role held while each name was in use, in the same order as the names. This is what colours an old name in the rename window.
	time_t name_ended[MAX_NAME_CHANGES + 1]; // When each name stopped being used, in the same order as the names. 0 for the name in use now, and for old names whose date was never recorded.
} client_slot;
client_slot *clients = NULL; // The list of every known client. It starts empty and grows as needed, so there is no maximum.
int client_count = 0; // How many clients are in the list.
int client_capacity = 0; // How many clients the list has room for before it must grow.
int next_client_number = 1; // The number the next brand new client receives. It only ever goes up, so no number is handed out twice.
int clients_dirty = 0; // 1 when something changed since the last save to disk.
time_t clients_last_saved = 0; // Clock time of the last save to disk.
void make_client_admin(int index); // Declared early because record_client hands out the very first admin role before this helper is defined.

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

// LINKED DEVICE TABLE
typedef struct {
	char device_id[33]; // The id of a linked browser.
	char account_id[33]; // The client record it uses.
} device_link;
device_link *links = NULL; // Grows as needed, like the client list.
int link_count = 0;
int link_capacity = 0;
long guess_period = 0; // The time period that wrong guesses are being counted in.
int wrong_guesses = 0;
void save_clients(void); // Declared early because linking saves the client list before this helper is defined.

// FIND DEVICE LINK HELPER
int find_link(const char *device_id) {
	for (int i = 0; i < link_count; i++) {
		if (strcmp(links[i].device_id, device_id) == 0) return i;
	}
	return -1;
}

// FIND CLIENT HELPER
int find_client(const char *id) {
	int link = find_link(id);
	if (link != -1) { // A linked device uses its account's record.
		for (int i = 0; i < client_count; i++) {
			if (strcmp(clients[i].id, links[link].account_id) == 0) return i;
		}
	} // If that account has since been forgotten, fall through and treat the device as itself.
	for (int i = 0; i < client_count; i++) {
		if (strcmp(clients[i].id, id) == 0) return i; // Found, so give back its position in the list.
	}
	return -1; // Not in the list.
}

// SAVE DEVICE LINKS HELPER
void save_links(void) {
	FILE *file = fopen(DEVICES_FILE, "w");
	if (file == NULL) return;
	for (int i = 0; i < link_count; i++) fprintf(file, "%s\t%s\n", links[i].device_id, links[i].account_id);
	fclose(file);
}

// SET DEVICE LINK HELPER
int set_link(const char *device_id, const char *account_id) {
	int i = find_link(device_id);
	if (i == -1) {
		if (link_count == link_capacity) { // Full, so grow.
			int new_capacity = (link_capacity == 0) ? 8 : link_capacity * 2;
			device_link *grown = realloc(links, (size_t)new_capacity * sizeof(device_link));
			if (grown == NULL) return 0;
			links = grown;
			link_capacity = new_capacity;
		}
		i = link_count++;
		snprintf(links[i].device_id, sizeof(links[i].device_id), "%s", device_id);
	}
	snprintf(links[i].account_id, sizeof(links[i].account_id), "%s", account_id);
	return 1;
}

// LOAD DEVICE LINKS HELPER
void load_links(void) {
	FILE *file = fopen(DEVICES_FILE, "r");
	if (file == NULL) return; // Nothing has been linked yet.
	char line[96];
	while (fgets(line, sizeof(line), file) != NULL) {
		char device_id[33];
		char account_id[33];
		if (sscanf(line, "%32[^\t]%*c%32[^\r\n]", device_id, account_id) == 2) set_link(device_id, account_id);
	}
	fclose(file);
}

// FIND CLIENT BY NUMBER HELPER
int find_client_by_number(int number) {
	for (int i = 0; i < client_count; i++) {
		if (clients[i].number == number) return i; // Found, so give back its position in the list.
	}
	return -1; // No client has that number.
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
	int has_admin = 0; // Becomes 1 if anyone at all already holds the admin role.
	for (int i = 0; i < client_count; i++) {
		if (clients[i].role == ROLE_ADMIN) {
			has_admin = 1;
			break;
		}
	}
	index = add_client(id, next_client_number, now); // A brand new client takes the next number.
	if (index == -1) return -1;
	snprintf(clients[index].names[0], MAX_NAME_LEN, "anon%d", next_client_number); // Its starting name is 'anon' plus its number.
	clients[index].first_seen = now; // Remember when this client first appeared.
	clients[index].name_count = 1;
	next_client_number++;
	clients_last_saved = 0; // Pretend the last save was long ago so the next request saves immediately.
	if (!has_admin) make_client_admin(index); // Nobody is an admin yet, so the very first connection becomes one. After that, only an existing admin can appoint more.
	return index;
}

// CHANGE CLIENT NAME HELPER
int rename_client(int index, const char *new_name) {
	if (clients[index].name_count - 1 >= MAX_NAME_CHANGES) return 1; // Every change has been used, so refuse. 1 means 'no changes left'.
	if (strcmp(current_name(index), new_name) == 0) return 2; // 2 means 'that is already the name'.
	snprintf(clients[index].names[clients[index].name_count], MAX_NAME_LEN, "%s", new_name); // The new name goes after the old ones, so the history is kept.
	clients[index].name_ended[clients[index].name_count - 1] = time(NULL); // The name being left was last used right now.
	clients[index].name_roles[clients[index].name_count] = clients[index].role; // The new name starts out with whatever role the client holds right now.
	clients[index].name_count++;
	clients_dirty = 1;
	clients_last_saved = 0; // Save the change on the next request.
	return 0; // 0 means success.
}

// MAKE CLIENT AN ADMIN HELPER
void make_client_admin(int index) {
	if (clients[index].role == ROLE_ADMIN) return; // Already an admin, so there is nothing new to save.
	clients[index].role = ROLE_ADMIN;
	clients[index].name_roles[clients[index].name_count - 1] = ROLE_ADMIN; // The name in use right now has now been held by an administrator, while earlier names keep what they had.
	clients_dirty = 1;
	clients_last_saved = 0; // Save the new name role on the next request.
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
		if (index != -1) {
			clients[index].role = ROLE_ADMIN; // Hand the role back to a client that is already loaded.
			clients[index].name_roles[clients[index].name_count - 1] = ROLE_ADMIN; // And mark the name they use now as held by an administrator, whatever an older clients file said.
		}
	}
	fclose(file);
}

// REWRITE ADMINS FILE HELPER
void save_admins(void) {
	FILE *file = fopen(ADMINS_FILE, "w");
	if (file == NULL) return;
	for (int i = 0; i < client_count; i++) {
		if (clients[i].role == ROLE_ADMIN) fprintf(file, "%s\n", clients[i].id);
	}
	fclose(file);
}

// SECURE RANDOM NUMBER HELPER
int secure_random(unsigned int *value) {
	#ifdef _WIN32
		return rand_s(value) == 0;
	#else
		FILE *file = fopen("/dev/urandom", "rb"); // The operating system's unpredictable byte source.
		if (file == NULL) return 0;
		size_t got = fread(value, sizeof(*value), 1, file);
		fclose(file);
		return got == 1;
	#endif
}

// CURRENT LINK CODE HELPER
unsigned int current_link_code(int index) {
	long period = (long)(time(NULL) / LINK_CODE_SECONDS);
	if (clients[index].link_period != period) { // Time for a new code.
		unsigned int random_value = 0;
		if (!secure_random(&random_value)) return 0;
		clients[index].previous_link_code = (clients[index].link_period == period - 1) ? clients[index].link_code : 0; // Only a code from the period just gone is remembered.
		clients[index].link_code = 100000 + random_value % 900000; // Always six digits.
		clients[index].link_period = period;
	}
	return clients[index].link_code;
}

// JOIN AN ACCOUNT HELPER
const char *join_account(const char *device_id, const char *code) {
	long period = (long)(time(NULL) / LINK_CODE_SECONDS);
	if (guess_period != period) { // A new period wipes the wrong guess count.
		guess_period = period;
		wrong_guesses = 0;
	}
	if (wrong_guesses >= LINK_CODE_ATTEMPTS) return "Too many wrong codes. Try again in a couple of minutes.";
	unsigned int typed = (unsigned int)strtoul(code, NULL, 10);
	int target = -1;
	for (int i = 0; i < client_count && typed >= 100000; i++) {
		int is_current = (clients[i].link_period == period && (typed == clients[i].link_code || typed == clients[i].previous_link_code));
		int is_just_gone = (clients[i].link_period == period - 1 && typed == clients[i].link_code);
		if (is_current || is_just_gone) target = i;
	}
	if (target == -1) {
		wrong_guesses++;
		return "Wrong code.";
	}
	char account_id[33];
	snprintf(account_id, sizeof(account_id), "%s", clients[target].id);
	int source = find_client(device_id);
	if (source == target) return "This device is already on that account.";
	if (find_link(device_id) == -1 && source != -1) { // This device has an account of its own, which is about to be given up.
		for (int i = 0; i < link_count; i++) {
			if (strcmp(links[i].account_id, clients[source].id) == 0) return "Sign out your other devices first."; // Otherwise they would be left pointing at nothing.
		}
		if (!set_link(device_id, account_id)) return "Out of memory.";
		if (clients[source].role == ROLE_ADMIN) make_client_admin(target); // The same person owns both, so the admin role is not lost.
		clients[target].link_period = 0; // A code works once.
		memmove(&clients[source], &clients[source + 1], (size_t)(client_count - source - 1) * sizeof(client_slot)); // Remove the old record by closing the gap.
		client_count--;
		save_clients();
		save_admins();
	} else {
		if (!set_link(device_id, account_id)) return "Out of memory."; // Already a linked device (or brand new), so only its link changes.
		clients[target].link_period = 0; // A code works once.
	}
	save_links();
	return NULL; // NULL means success.
}

// SIGN OUT EVERY OTHER DEVICE HELPER
void keep_only_device(int index, const char *device_id) {
	char old_id[33];
	snprintf(old_id, sizeof(old_id), "%s", clients[index].id);
	int kept = 0;
	for (int i = 0; i < link_count; i++) {
		if (strcmp(links[i].account_id, old_id) == 0 || strcmp(links[i].device_id, device_id) == 0) continue; // Drop every link to this account.
		links[kept++] = links[i];
	}
	link_count = kept;
	snprintf(clients[index].id, sizeof(clients[index].id), "%s", device_id); // The account now belongs to this device's id, so even the original device loses access.
	clients[index].link_period = 0; // A code seen by a lost device must not survive.
	save_links();
	save_clients();
	save_admins();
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
	fprintf(file, "v3\t%d\n", next_client_number); // The first line says this file stores a first seen time per client and a role and end date per name ('v3'), then gives the number the next new client will get.
	for (int i = 0; i < client_count; i++) {
		fprintf(file, "%s\t%d\t%ld\t%ld", clients[i].id, clients[i].number, (long)clients[i].first_seen, (long)clients[i].last_seen); // id, client number, first seen unix time, last seen unix time.
		for (int n = 0; n < clients[i].name_count; n++) {
			fprintf(file, "\t%s\t%d\t%ld", clients[i].names[n], clients[i].name_roles[n], (long)clients[i].name_ended[n]); // Then every name this client has had, oldest first, each followed by the highest role held under it and the time it stopped being used.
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
	int file_version = 1; // Files written before name roles were stored have no version marker, so they count as version 1.
	if (fgets(line, sizeof(line), file) != NULL) { // The first line is the next client number, marked 'v2' or 'v3' when newer details are stored.
		if (strncmp(line, "v3\t", 3) == 0) {
			file_version = 3;
			next_client_number = atoi(line + 3);
		} else if (strncmp(line, "v2\t", 3) == 0) {
			file_version = 2;
			next_client_number = atoi(line + 3);
		} else {
			next_client_number = atoi(line);
		}
		if (next_client_number < 1) next_client_number = 1;
	}
	while (fgets(line, sizeof(line), file) != NULL) {
		line[strcspn(line, "\r\n")] = '\0'; // Strip the trailing line break.
		char *id = strtok(line, "\t"); // strtok cuts the line at each tab, one piece per call.
		char *number_text = strtok(NULL, "\t");
		char *first_seen_text = (file_version >= 3) ? strtok(NULL, "\t") : NULL; // Only version 3 files record when a client first appeared.
		char *last_seen_text = strtok(NULL, "\t");
		char *name = strtok(NULL, "\t"); // The first stored name.
		if (id == NULL || number_text == NULL || (file_version >= 3 && first_seen_text == NULL) || last_seen_text == NULL || name == NULL) continue; // Skip damaged lines.
		int index = add_client(id, atoi(number_text), (time_t)atol(last_seen_text));
		if (index == -1) continue;
		if (first_seen_text != NULL) clients[index].first_seen = (time_t)atol(first_seen_text); // Older files leave it at 0, which means unknown.
		while (name != NULL && clients[index].name_count <= MAX_NAME_CHANGES) { // Every remaining piece is another name, up to the limit. Version 2 follows each name with its role.
			int slot = clients[index].name_count; // Where this name goes in the history.
			snprintf(clients[index].names[slot], MAX_NAME_LEN, "%s", name);
			clients[index].name_count++;
			if (file_version >= 2) {
				char *role_text = strtok(NULL, "\t");
				clients[index].name_roles[slot] = (role_text != NULL && atoi(role_text) == ROLE_ADMIN) ? ROLE_ADMIN : ROLE_USER; // Anything unreadable counts as a normal client.
			}
			if (file_version >= 3) {
				char *ended_text = strtok(NULL, "\t");
				if (ended_text != NULL) clients[index].name_ended[slot] = (time_t)atol(ended_text); // 0 stays for the name in use and for anything unreadable.
			}
			name = strtok(NULL, "\t");
		}
		if (clients[index].number >= next_client_number) next_client_number = clients[index].number + 1; // Guard against a counter that fell behind.
	}
	fclose(file);
}

// BUILD CLIENT LIST HELPER
char *build_client_list(const char *viewer_id, unsigned int *len_out) {
	size_t capacity = (size_t)client_count * (MAX_NAME_LEN + 128) + 1; // Even with every number at its longest a line is shorter than name length plus 128, so this always fits. It is sized from the client count, so it has no maximum either.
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
		int is_viewer = (i == find_client(viewer_id)); // 1 marks the line belonging to whoever asked, whichever of their devices it is.
		int changes_left = is_viewer ? MAX_NAME_CHANGES - (clients[i].name_count - 1) : 0; // Only the asker is told how many name changes they have left.
		used += (size_t)snprintf(out + used, capacity - used, "%s\t%d\t%d\t%ld\t%d\t%d\t%d\t%ld\t%ld\n", current_name(i), is_online, is_viewer, (long)clients[i].last_seen, changes_left, clients[i].role, clients[i].number, (long)clients[i].first_seen, (long)(now - clients[i].last_seen)); // One line per client: name, online flag, you flag, last seen, changes left, role, client number, first seen, seconds since last seen. The idle time is counted here so the page never depends on its own clock being right. Ids are never sent out.
	}
	*len_out = (unsigned int)used;
	return out; // The caller must free this once it has been sent.
}

// NEXT MESSAGE ID HELPER
int get_next_chat_id(void) {
	int highest_id = 0; // Tracks the largest id seen so far.
	FILE *file = fopen(CHAT_FILE, "r"); // Open the chat history for reading.
	char line[1024]; // Holds one stored message line at a time.
	while (file != NULL && fgets(line, sizeof(line), file) != NULL) {
		int id = atoi(line); // atoi stops at the first tab, so this reads just the id at the start of the line.
		if (id > highest_id) highest_id = id;
	}
	if (file != NULL) fclose(file);

	int next_id = highest_id + 1;
	FILE *counter = fopen(NEXT_ID_FILE, "r");
	if (counter != NULL) {
		int stored_id = 0;
		if (fscanf(counter, "%d", &stored_id) == 1 && stored_id > next_id) next_id = stored_id; // Unread dots rely on ids only going up.
		fclose(counter);
	}
	counter = fopen(NEXT_ID_FILE, "w");
	if (counter != NULL) {
		fprintf(counter, "%d\n", next_id + 1);
		fclose(counter);
	}
	return next_id;
}

// ROOM LIST
typedef struct {
	int id; // Permanent, so renaming or moving a room never mixes up its messages.
	char name[MAX_ROOM_NAME_LEN];
} room_entry;
room_entry rooms[MAX_ROOMS];
int room_count = 0;
int next_room_id = 1;

int find_room(int id) {
	for (int i = 0; i < room_count; i++) if (rooms[i].id == id) return i;
	return -1;
}

void save_rooms(void) {
	FILE *file = fopen(ROOMS_FILE, "w");
	if (file == NULL) return;
	fprintf(file, "%d\n", next_room_id);
	for (int i = 0; i < room_count; i++) fprintf(file, "%d\t%s\n", rooms[i].id, rooms[i].name);
	fclose(file);
}

void load_rooms(void) {
	FILE *file = fopen(ROOMS_FILE, "r");
	if (file != NULL) {
		char line[128];
		if (fgets(line, sizeof(line), file) != NULL) next_room_id = atoi(line);
		while (room_count < MAX_ROOMS && fgets(line, sizeof(line), file) != NULL) {
			char *tab = strchr(line, '\t');
			if (tab == NULL) continue;
			line[strcspn(line, "\r\n")] = '\0';
			rooms[room_count].id = atoi(line);
			snprintf(rooms[room_count].name, MAX_ROOM_NAME_LEN, "%s", tab + 1);
			room_count++;
		}
		fclose(file);
	}
	if (room_count == 0) { // First run with rooms. Older messages have no room number and count as room 1.
		rooms[0].id = 1;
		snprintf(rooms[0].name, MAX_ROOM_NAME_LEN, "general");
		room_count = 1;
		next_room_id = 2;
		save_rooms();
	}
}

int message_room(const char *line) {
	for (int tabs = 0; tabs < 8 && line != NULL; tabs++) { // The room id is the ninth field.
		line = strchr(line, '\t');
		if (line != NULL) line++;
	}
	return line == NULL ? 1 : atoi(line); // Messages from before rooms belong to the first one.
}

// ADD MESSAGE HELPER
void append_chat_message(const char *name, const char *text, int role, int number, int room_id) {
	FILE *file = fopen(CHAT_FILE, "a"); // 'a' adds to the end and creates the file if missing.
	if (file == NULL) return;
	fprintf(file, "%d\t%ld\t%s\t%s\t%d\t%d\t\t\t%d\n", get_next_chat_id(), (long)time(NULL), name, text, role, number, room_id); // id, unix time, name, text, the author's role at the time, the author's client number. Newer fields go last so older lines without them still read correctly.
	fclose(file);
}

// ADD A MESSAGE THAT CARRIES A FILE
void append_chat_file_message(const char *name, const char *text, int role, int number, const char *stored_name, const char *file_name, int room_id) {
	FILE *file = fopen(CHAT_FILE, "a");
	if (file == NULL) return;
	fprintf(file, "%d\t%ld\t%s\t%s\t%d\t%d\t%s\t%s\t%d\n", get_next_chat_id(), (long)time(NULL), name, text, role, number, stored_name, file_name, room_id); // The usual fields, then the stored file name and the original one.
	fclose(file);
}

// SEND EVERY BYTE HELPER
int write_all(socket_t client, const char *data, size_t len) {
	while (len > 0) {
		int sent = (int)WRITE_SOCKET(client, data, (int)len); // A large write may only be partly accepted.
		if (sent <= 0) return 0; // The browser went away or stopped listening.
		data += sent;
		len -= (size_t)sent;
	}
	return 1;
}

// QUERY STRING HELPER
void read_query_value(const char *request, const char *key, char *dest, size_t max_len) {
	dest[0] = '\0';
	const char *position = strchr(request, '?');
	const char *end = strstr(request, " HTTP/"); // The query stops where the protocol version starts.
	if (position == NULL || end == NULL) return;
	size_t key_len = strlen(key);
	while (position != NULL && position < end) {
		position++; // Step past the '?' or '&'.
		if (strncmp(position, key, key_len) == 0 && position[key_len] == '=') {
			char decoded[BUFFER_SIZE];
			size_t used = 0;
			for (const char *c = position + key_len + 1; c < end && *c != '&' && used < sizeof(decoded) - 1; c++) {
				unsigned int byte = (unsigned char)*c;
				if (*c == '%' && c + 2 < end && sscanf(c + 1, "%2x", &byte) == 1) c += 2; // '%20' and the like become the byte they stand for.
				decoded[used++] = (char)byte;
			}
			decoded[used] = '\0';
			clean_field(dest, decoded, max_len); // Removes tabs and line breaks, which would break the chat file.
			size_t length = strlen(dest);
			if (length < strlen(decoded)) { // It was cut short, so drop any half of a multi-byte character left at the end.
				while (length > 0 && ((unsigned char)decoded[length] & 0xC0) == 0x80) length--;
				dest[length] = '\0';
			}
			return;
		}
		position = strchr(position, '&');
	}
}

// RECEIVE AN UPLOADED FILE
void receive_upload(socket_t client, const char *request, const char *body, int body_read, long content_length) {
	char client_id[33], file_name[MAX_FILE_NAME_LEN], text[MAX_TEXT_LEN];
	read_query_value(request, "client", client_id, sizeof(client_id));
	read_query_value(request, "name", file_name, sizeof(file_name));
	read_query_value(request, "text", text, sizeof(text));
	char room_text[12];
	read_query_value(request, "room", room_text, sizeof(room_text));
	int room_id = atoi(room_text);

	if (client_id[0] == '\0' || file_name[0] == '\0' || content_length <= 0 || content_length > MAX_UPLOAD_BYTES || find_room(room_id) == -1) {
		send_reply(client, "400 Bad Request", "Missing details or room, or the file is empty or over 10 MB.");
		return;
	}

	char extension[9] = "bin"; // Only short, plain extensions are kept. Nothing else from the sender's name reaches the disk.
	const char *dot = strrchr(file_name, '.');
	if (dot != NULL) {
		size_t length = strlen(dot + 1);
		if (length > 0 && length <= 8 && strspn(dot + 1, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") == length) {
			for (size_t i = 0; i <= length; i++) extension[i] = (dot[1 + i] >= 'A' && dot[1 + i] <= 'Z') ? (char)(dot[1 + i] + 32) : dot[1 + i];
		}
	}

	unsigned int first, second;
	if (!secure_random(&first) || !secure_random(&second)) {
		send_reply(client, "500 Internal Server Error", "Could not name the file.");
		return;
	}
	char stored_name[32], path[64];
	snprintf(stored_name, sizeof(stored_name), "%08x%08x.%s", first, second, extension); // Random, so it cannot be guessed or overwrite another file.
	snprintf(path, sizeof(path), "%s/%s", UPLOAD_DIR, stored_name);

	FILE *file = fopen(path, "wb");
	if (file == NULL) {
		send_reply(client, "500 Internal Server Error", "Could not save the file.");
		return;
	}

	time_t started = time(NULL);
	long received = body_read > content_length ? content_length : body_read; // The first part of the file arrived along with the headers.
	int failed = fwrite(body, 1, (size_t)received, file) != (size_t)received;
	char chunk[8192];
	while (!failed && received < content_length) {
		long wanted = content_length - received;
		if (wanted > (long)sizeof(chunk)) wanted = (long)sizeof(chunk);
		int n = (int)READ_SOCKET(client, chunk, (int)wanted);
		if (n <= 0 || time(NULL) - started > UPLOAD_TIME_LIMIT_SECONDS || fwrite(chunk, 1, (size_t)n, file) != (size_t)n) failed = 1;
		else received += n;
	}
	if (fclose(file) != 0) failed = 1;

	int index = failed ? -1 : record_client(client_id);
	if (index == -1) {
		remove(path); // Never leave a partial file behind.
		send_reply(client, "400 Bad Request", "Upload failed.");
		return;
	}
	append_chat_file_message(current_name(index), text, clients[index].role, clients[index].number, stored_name, file_name, room_id);
	printf("[FILE] %s uploaded %s\n", current_name(index), file_name);
	fflush(stdout);
	send_reply(client, "200 OK", "Sent.");
}

// SEND AN UPLOADED FILE
void send_uploaded_file(socket_t client, const char *request) {
	const char *start = request + strlen("GET /files/");
	size_t length = strcspn(start, " ?");
	char stored_name[32], path[64];
	FILE *file = NULL;
	if (length > 0 && length < sizeof(stored_name)) {
		memcpy(stored_name, start, length);
		stored_name[length] = '\0';
		if (strspn(stored_name, "abcdefghijklmnopqrstuvwxyz0123456789.") == length && stored_name[0] != '.') { // No slashes, so nothing outside the uploads folder can be asked for.
			snprintf(path, sizeof(path), "%s/%s", UPLOAD_DIR, stored_name);
			file = fopen(path, "rb");
		}
	}
	if (file == NULL) {
		send_reply(client, "404 Not Found", "No such file.");
		return;
	}

	const char *dot = strrchr(stored_name, '.');
	const char *extension = dot != NULL ? dot + 1 : "";
	const char *type = "application/octet-stream"; // Anything not listed below is downloaded, never displayed.
	if (strcmp(extension, "png") == 0) type = "image/png";
	else if (strcmp(extension, "jpg") == 0 || strcmp(extension, "jpeg") == 0) type = "image/jpeg";
	else if (strcmp(extension, "gif") == 0) type = "image/gif";
	else if (strcmp(extension, "webp") == 0) type = "image/webp";
	else if (strcmp(extension, "svg") == 0) type = "image/svg+xml";
	else if (strcmp(extension, "mp4") == 0 || strcmp(extension, "m4v") == 0) type = "video/mp4";
	else if (strcmp(extension, "webm") == 0) type = "video/webm";
	else if (strcmp(extension, "mov") == 0) type = "video/quicktime";
	int is_video = strncmp(type, "video/", 6) == 0;
	int is_shown = is_video || strncmp(type, "image/", 6) == 0;

	fseek(file, 0, SEEK_END);
	long file_len = ftell(file);

	long first_byte = 0, last_byte = file_len - 1;
	int is_partial = 0;
	const char *range = strstr(request, "Range: bytes="); // Video players ask for the file in pieces, and Safari will not play without this.
	if (range == NULL) range = strstr(request, "range: bytes="); // Lowercase from some proxies.
	if (range != NULL) {
		long from = 0, to = 0;
		int found = sscanf(range + strlen("Range: bytes="), "%ld-%ld", &from, &to);
		if (found >= 1 && from >= 0 && from < file_len) {
			is_partial = 1;
			first_byte = from;
			if (found == 2 && to >= from && to < file_len) last_byte = to;
			else if (found == 1 && is_video && file_len - from > VIDEO_CHUNK_BYTES) last_byte = from + VIDEO_CHUNK_BYTES - 1; // The player asks again for the rest.
		}
	}
	long send_len = last_byte - first_byte + 1;
	fseek(file, first_byte, SEEK_SET);

	char content_range[96] = "";
	if (is_partial) snprintf(content_range, sizeof(content_range), "Content-Range: bytes %ld-%ld/%ld\r\n", first_byte, last_byte, file_len);

	char header[512];
	int h_len = snprintf(header, sizeof(header),
		"HTTP/1.1 %s\r\n"
		"Content-Type: %s\r\n"
		"Accept-Ranges: bytes\r\n"
		"%s"
		"%s"
		"%s"
		"X-Content-Type-Options: nosniff\r\n" // Stops the browser guessing a different, riskier type.
		"Cache-Control: max-age=31536000, immutable\r\n" // A stored file never changes, so the browser can keep it.
		"Content-Length: %ld\r\n\r\n",
		is_partial ? "206 Partial Content" : "200 OK",
		type, content_range,
		is_shown ? "" : "Content-Disposition: attachment\r\n",
		strcmp(type, "image/svg+xml") == 0 ? "Content-Security-Policy: sandbox\r\n" : "", // Scripts inside an SVG opened directly are not allowed to run.
		send_len);
	int sending = write_all(client, header, (size_t)h_len);
	char chunk[8192];
	size_t n;
	while (sending && send_len > 0 && (n = fread(chunk, 1, send_len < (long)sizeof(chunk) ? (size_t)send_len : sizeof(chunk), file)) > 0) {
		sending = write_all(client, chunk, n);
		send_len -= (long)n;
	}
	fclose(file);
}

// REMOVE A MESSAGE'S FILE
void remove_message_file(const char *line) {
	for (int tabs = 0; tabs < 6 && line != NULL; tabs++) { // The stored file name is the seventh field.
		line = strchr(line, '\t');
		if (line != NULL) line++;
	}
	if (line == NULL) return; // An ordinary message.
	int length = (int)strcspn(line, "\t\n");
	if (length == 0) return; // No file. Removing the bare path would target the uploads folder itself.
	char path[64];
	snprintf(path, sizeof(path), "%s/%.*s", UPLOAD_DIR, length, line);
	remove(path);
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
			remove_message_file(line); // Its uploaded file goes with it.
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

// REMOVE EVERY MESSAGE IN A ROOM
void delete_room_messages(int room_id) {
	FILE *source = fopen(CHAT_FILE, "r");
	if (source == NULL) return;
	FILE *temp = fopen(CHAT_TEMP_FILE, "w");
	if (temp == NULL) {
		fclose(source);
		return;
	}
	get_next_chat_id(); // Record the highest id before any messages disappear.
	char line[1024];
	while (fgets(line, sizeof(line), source) != NULL) {
		if (message_room(line) == room_id) remove_message_file(line);
		else fputs(line, temp);
	}
	fclose(source);
	fclose(temp);
	remove(CHAT_FILE);
	rename(CHAT_TEMP_FILE, CHAT_FILE);
}

// SEND THE ROOM LIST
void send_room_list(socket_t client) {
	char list[MAX_ROOMS * 48];
	size_t used = 0;
	for (int i = 0; i < room_count; i++) used += (size_t)snprintf(list + used, sizeof(list) - used, "%d\t%s\n", rooms[i].id, rooms[i].name);
	send_asset(client, "text/plain; charset=utf-8", (const unsigned char *)list, (unsigned int)used);
}

// CREATE, RENAME, MOVE OR DELETE A ROOM
void change_rooms(socket_t client, char *body) {
	char *parts[4] = { body, NULL, NULL, NULL }; // Client id, action, room id, name.
	for (int i = 1; i < 4 && parts[i - 1] != NULL; i++) {
		char *split = strchr(parts[i - 1], '\n');
		if (split != NULL) {
			*split = '\0';
			parts[i] = split + 1;
		}
	}
	if (parts[3] == NULL) {
		send_reply(client, "400 Bad Request", "Incomplete request.");
		return;
	}
	int asker = find_client(parts[0]);
	if (asker == -1 || clients[asker].role != ROLE_ADMIN) {
		send_reply(client, "403 Forbidden", "Forbidden: admins only.");
		return;
	}
	const char *action = parts[1];
	int index = find_room(atoi(parts[2]));
	char name[MAX_ROOM_NAME_LEN];
	clean_field(name, parts[3], sizeof(name));
	size_t length = strlen(name);
	if (length < strlen(parts[3])) { // Cut short, so drop any half of a multi-byte character.
		while (length > 0 && ((unsigned char)parts[3][length] & 0xC0) == 0x80) length--;
		name[length] = '\0';
	}
	char reply[16] = "0";

	if (strcmp(action, "create") == 0 && name[0] != '\0' && room_count < MAX_ROOMS) {
		rooms[room_count].id = next_room_id++;
		snprintf(rooms[room_count].name, MAX_ROOM_NAME_LEN, "%s", name);
		snprintf(reply, sizeof(reply), "%d", rooms[room_count].id);
		room_count++;
	} else if (strcmp(action, "rename") == 0 && index != -1 && name[0] != '\0') {
		snprintf(rooms[index].name, MAX_ROOM_NAME_LEN, "%s", name);
	} else if ((strcmp(action, "up") == 0 && index > 0) || (strcmp(action, "down") == 0 && index != -1 && index < room_count - 1)) {
		int other = action[0] == 'u' ? index - 1 : index + 1;
		room_entry moved = rooms[index];
		rooms[index] = rooms[other];
		rooms[other] = moved;
	} else if (strcmp(action, "delete") == 0 && index != -1 && room_count > 1) { // The last room can never be deleted.
		delete_room_messages(rooms[index].id);
		for (int i = index; i < room_count - 1; i++) rooms[i] = rooms[i + 1];
		room_count--;
	} else {
		send_reply(client, "400 Bad Request", "That change is not possible.");
		return;
	}
	save_rooms();
	printf("[ROOM] %s: %s\n", current_name(asker), action);
	fflush(stdout);
	send_reply(client, "200 OK", reply);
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

// STATE STORAGE FOR OTHER WEBSITES (same routes, header, replies and file names as the old relay server)
#define STATES_DIR "data/states" // One <key>.json file per website.
#define READ_SECRET_FILE "data/read_secret.txt"
#define WRITE_SECRET_FILE "data/write_secret.txt"
#define MAX_SYNC_BYTES (10 * 1024 * 1024)
#define MAX_KEY_LEN 65 // 64 characters and the end marker.
#define MAX_LOG_ENTRIES 200
#define MAX_COUNTED_KEYS 200

typedef struct {
	int id;
	time_t time;
	char key[MAX_KEY_LEN];
	int is_inbound;
	int status;
	long bytes;
} transfer_entry;
typedef struct {
	char key[MAX_KEY_LEN];
	long long bytes_in;
	long long bytes_out;
} key_counter;
transfer_entry transfer_log[MAX_LOG_ENTRIES]; // A ring: entry number n lives in slot n % MAX_LOG_ENTRIES.
int transfer_count = 0;
key_counter key_counters[MAX_COUNTED_KEYS];
int key_counter_count = 0;
long long total_bytes_in = 0, total_bytes_out = 0; // Counted since the server started.
time_t server_started = 0;

int is_valid_key(const char *key) {
	size_t length = strlen(key);
	return length >= 1 && length <= 64 && strspn(key, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == length; // No dots or slashes, so a key can never leave the folder.
}

key_counter *find_counter(const char *key, int create) {
	for (int i = 0; i < key_counter_count; i++) if (strcmp(key_counters[i].key, key) == 0) return &key_counters[i];
	if (!create || key_counter_count == MAX_COUNTED_KEYS) return NULL;
	key_counter *counter = &key_counters[key_counter_count++];
	memset(counter, 0, sizeof(*counter));
	snprintf(counter->key, MAX_KEY_LEN, "%s", key);
	return counter;
}

void record_transfer(const char *key, int is_inbound, int status, long bytes) {
	transfer_entry *entry = &transfer_log[transfer_count % MAX_LOG_ENTRIES];
	entry->id = ++transfer_count;
	entry->time = time(NULL);
	snprintf(entry->key, MAX_KEY_LEN, "%s", key);
	entry->is_inbound = is_inbound;
	entry->status = status;
	entry->bytes = bytes;
	if (status != 200) return;
	if (is_inbound) total_bytes_in += bytes;
	else total_bytes_out += bytes;
	key_counter *counter = find_counter(key, 1);
	if (counter == NULL) return;
	if (is_inbound) counter->bytes_in += bytes;
	else counter->bytes_out += bytes;
}

void read_secret(const char *path, char *dest, size_t max_len) {
	dest[0] = '\0';
	FILE *file = fopen(path, "r");
	if (file == NULL) return;
	if (fgets(dest, (int)max_len, file) == NULL) dest[0] = '\0';
	dest[strcspn(dest, "\r\n \t")] = '\0';
	fclose(file);
}

void create_secret(const char *path) {
	const char *alphabet = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_";
	char secret[25];
	unsigned int value = 0;
	for (int i = 0; i < 24; i++) {
		if (i % 4 == 0 && !secure_random(&value)) return; // Keep the old secret rather than write a weak one.
		secret[i] = alphabet[value & 63];
		value >>= 6;
	}
	secret[24] = '\0';
	FILE *file = fopen(path, "w");
	if (file == NULL) return;
	#ifndef _WIN32
		chmod(path, 0600); // Only the account running the server may read it.
	#endif
	fputs(secret, file);
	fclose(file);
}

void ensure_storage(void) {
	MAKE_DIR(STATES_DIR);
	char secret[128];
	read_secret(READ_SECRET_FILE, secret, sizeof(secret));
	if (secret[0] == '\0') create_secret(READ_SECRET_FILE);
	read_secret(WRITE_SECRET_FILE, secret, sizeof(secret));
	if (secret[0] == '\0') create_secret(WRITE_SECRET_FILE);
	server_started = time(NULL);
}

int token_matches(const char *provided, const char *path) {
	char secret[128];
	read_secret(path, secret, sizeof(secret));
	size_t length = strlen(secret);
	if (length == 0 || strlen(provided) != length) return 0;
	unsigned char difference = 0;
	for (size_t i = 0; i < length; i++) difference |= (unsigned char)(provided[i] ^ secret[i]); // Every byte is compared, so timing reveals nothing about how much was right.
	return difference == 0;
}

void read_header(const char *request, const char *name, char *dest, size_t max_len) {
	dest[0] = '\0';
	size_t name_len = strlen(name);
	const char *line = strstr(request, "\r\n");
	while (line != NULL) {
		line += 2;
		if (line[0] == '\r') return; // The blank line ends the headers.
		size_t i = 0;
		while (i < name_len && ((line[i] | 32) == (name[i] | 32))) i++; // Header names ignore capitals.
		if (i == name_len && line[i] == ':') {
			const char *value = line + i + 1;
			while (*value == ' ') value++;
			size_t length = strcspn(value, "\r\n");
			if (length >= max_len) return;
			memcpy(dest, value, length);
			dest[length] = '\0';
			return;
		}
		line = strstr(line, "\r\n");
	}
}

void send_json(socket_t client, const char *status, const char *json) {
	char response[768];
	int length = snprintf(response, sizeof(response),
		"HTTP/1.1 %s\r\n"
		"Content-Type: application/json\r\n"
		"Cache-Control: no-store\r\n"
		"Access-Control-Allow-Origin: *\r\n" // Other websites are the callers.
		"Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
		"Access-Control-Allow-Headers: Content-Type, X-Auth-Token\r\n"
		"Content-Length: %zu\r\n\r\n%s",
		status, strlen(json), json);
	write_all(client, response, (size_t)length);
}

// JSON CHECKER. Each function returns the position after what it read, or NULL if it is not valid.
const char *skip_spaces(const char *p) {
	while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
	return p;
}

const char *check_string(const char *p) {
	if (*p != '"') return NULL;
	for (p++; *p != '"'; p++) {
		if ((unsigned char)*p < 0x20) return NULL; // Also catches the end of the text.
		if (*p != '\\') continue;
		p++;
		if (*p == 'u') {
			for (int i = 0; i < 4; i++) {
				p++;
				if (*p == '\0' || strchr("0123456789abcdefABCDEF", *p) == NULL) return NULL;
			}
		} else if (*p == '\0' || strchr("\"\\/bfnrt", *p) == NULL) return NULL;
	}
	return p + 1;
}

const char *skip_digits(const char *p) {
	if (*p < '0' || *p > '9') return NULL;
	while (*p >= '0' && *p <= '9') p++;
	return p;
}

const char *check_value(const char *p, int depth) {
	if (depth > 500) return NULL; // Stops deeply nested text from exhausting memory.
	p = skip_spaces(p);
	if (*p == '"') return check_string(p);
	if (*p == '{' || *p == '[') {
		char close = *p == '{' ? '}' : ']';
		p = skip_spaces(p + 1);
		if (*p == close) return p + 1;
		while (1) {
			if (close == '}') {
				p = check_string(skip_spaces(p));
				if (p == NULL) return NULL;
				p = skip_spaces(p);
				if (*p != ':') return NULL;
				p++;
			}
			p = check_value(p, depth + 1);
			if (p == NULL) return NULL;
			p = skip_spaces(p);
			if (*p == close) return p + 1;
			if (*p != ',') return NULL;
			p++;
		}
	}
	const char *words[] = { "true", "false", "null", "NaN", "Infinity", "-Infinity" }; // The last three because the old server accepted them.
	for (int i = 0; i < 6; i++) if (strncmp(p, words[i], strlen(words[i])) == 0) return p + strlen(words[i]);
	if (*p == '-') p++;
	if (*p == '0') p++;
	else if ((p = skip_digits(p)) == NULL) return NULL;
	if (*p == '.' && (p = skip_digits(p + 1)) == NULL) return NULL;
	if (*p == 'e' || *p == 'E') {
		p++;
		if (*p == '+' || *p == '-') p++;
		p = skip_digits(p);
	}
	return p;
}

int is_valid_json(const char *text, size_t length) {
	if (strlen(text) != length) return 0; // A zero byte is never valid.
	const char *end = check_value(text, 0);
	return end != NULL && *skip_spaces(end) == '\0';
}

// Reads and throws away a rejected body, so the browser receives the error instead of a broken connection.
void discard_body(socket_t client, long remaining) {
	char chunk[8192];
	time_t started = time(NULL);
	if (remaining > 2 * MAX_SYNC_BYTES) return;
	while (remaining > 0 && time(NULL) - started <= 10) {
		int n = (int)READ_SOCKET(client, chunk, (int)sizeof(chunk));
		if (n <= 0) return;
		remaining -= n;
	}
}

void handle_sync(socket_t client, const char *request, const char *body, int body_read, long content_length, int is_post) {
	char key[MAX_KEY_LEN + 8] = "default";
	const char *line_end = strstr(request, " HTTP/");
	const char *has_key = strstr(request, "?key=");
	if (has_key == NULL) has_key = strstr(request, "&key=");
	if (has_key != NULL && line_end != NULL && has_key < line_end) read_query_value(request, "key", key, sizeof(key));
	long unread = content_length - body_read;
	const char *status = NULL, *reply = NULL;
	char token[128], path[128];
	read_header(request, "X-Auth-Token", token, sizeof(token));

	if (!is_valid_key(key)) {
		status = "400 Bad Request";
		reply = "{\"error\": \"invalid key\"}";
		snprintf(key, sizeof(key), "(invalid)");
	} else if (!token_matches(token, WRITE_SECRET_FILE) && (is_post || !token_matches(token, READ_SECRET_FILE))) { // Reading accepts either token, writing only the write token.
		status = "401 Unauthorized";
		reply = "{\"error\": \"unauthorized\"}";
	} else if (is_post && content_length < 0) {
		status = "400 Bad Request";
		reply = "{\"error\": \"bad content length\"}";
	} else if (is_post && content_length > MAX_SYNC_BYTES) {
		status = "413 Payload Too Large";
		reply = "{\"error\": \"payload too large\"}";
	}
	if (status != NULL) {
		if (is_post) discard_body(client, unread);
		record_transfer(key, is_post, atoi(status), 0);
		send_json(client, status, reply);
		return;
	}
	snprintf(path, sizeof(path), "%s/%s.json", STATES_DIR, key);

	if (!is_post) {
		FILE *file = fopen(path, "rb");
		if (file == NULL) {
			record_transfer(key, 0, 404, 0);
			send_json(client, "404 Not Found", "{\"error\": \"no state for key\"}");
			return;
		}
		fseek(file, 0, SEEK_END);
		long length = ftell(file);
		rewind(file);
		char header[384];
		int header_len = snprintf(header, sizeof(header), "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nCache-Control: no-store\r\nAccess-Control-Allow-Origin: *\r\nContent-Length: %ld\r\n\r\n", length);
		int sending = write_all(client, header, (size_t)header_len);
		char chunk[8192];
		size_t n;
		while (sending && (n = fread(chunk, 1, sizeof(chunk), file)) > 0) sending = write_all(client, chunk, n);
		fclose(file);
		record_transfer(key, 0, 200, length);
		return;
	}

	char *data = malloc((size_t)content_length + 1);
	if (data == NULL) {
		record_transfer(key, 1, 500, 0);
		send_json(client, "500 Internal Server Error", "{\"error\": \"could not save\"}");
		return;
	}
	long received = body_read > content_length ? content_length : body_read;
	if (received > 0) memcpy(data, body, (size_t)received);
	time_t started = time(NULL);
	while (received < content_length && time(NULL) - started <= UPLOAD_TIME_LIMIT_SECONDS) {
		int n = (int)READ_SOCKET(client, data + received, (int)(content_length - received));
		if (n <= 0) break;
		received += n;
	}
	data[received] = '\0';

	if (received != content_length || !is_valid_json(data, (size_t)received)) {
		record_transfer(key, 1, 400, received);
		send_json(client, "400 Bad Request", "{\"error\": \"invalid json\"}");
	} else {
		char temporary_path[140];
		snprintf(temporary_path, sizeof(temporary_path), "%s.tmp", path);
		FILE *file = fopen(temporary_path, "wb");
		int saved = file != NULL && fwrite(data, 1, (size_t)received, file) == (size_t)received;
		if (file != NULL && fclose(file) != 0) saved = 0;
		#ifdef _WIN32
			if (saved) remove(path); // Windows will not rename over an existing file.
		#else
			if (saved) chmod(temporary_path, 0600);
		#endif
		if (saved && rename(temporary_path, path) == 0) { // A reader never sees a half-written state.
			char json[256];
			snprintf(json, sizeof(json), "{\"status\": \"saved\", \"key\": \"%s\", \"bytes\": %ld, \"timestamp\": %ld}", key, received, (long)time(NULL));
			record_transfer(key, 1, 200, received);
			send_json(client, "200 OK", json);
		} else {
			remove(temporary_path);
			record_transfer(key, 1, 500, 0);
			send_json(client, "500 Internal Server Error", "{\"error\": \"could not save\"}");
		}
	}
	free(data);
}

// DASHBOARD DATA FOR ADMINS
typedef struct {
	char *text;
	size_t used;
	size_t capacity;
} text_buffer;

void add_text(text_buffer *buffer, const char *line) {
	size_t length = strlen(line);
	if (buffer->used + length + 1 > buffer->capacity) {
		size_t capacity = (buffer->capacity + length) * 2 + 1024;
		char *grown = realloc(buffer->text, capacity);
		if (grown == NULL) return;
		buffer->text = grown;
		buffer->capacity = capacity;
	}
	memcpy(buffer->text + buffer->used, line, length + 1);
	buffer->used += length;
}

void add_key_line(text_buffer *buffer, const char *key) {
	char path[128], line[256];
	snprintf(path, sizeof(path), "%s/%s.json", STATES_DIR, key);
	struct stat info;
	int exists = stat(path, &info) == 0;
	key_counter *counter = find_counter(key, 0);
	snprintf(line, sizeof(line), "K\t%s\t%ld\t%ld\t%lld\t%lld\n", key, exists ? (long)info.st_size : 0L, exists ? (long)info.st_mtime : 0L, counter ? counter->bytes_in : 0LL, counter ? counter->bytes_out : 0LL);
	add_text(buffer, line);
}

void add_stored_file(text_buffer *buffer, const char *name) {
	size_t length = strlen(name);
	if (length <= 5 || length - 5 >= MAX_KEY_LEN || strcmp(name + length - 5, ".json") != 0) return;
	char key[MAX_KEY_LEN];
	snprintf(key, sizeof(key), "%.*s", (int)(length - 5), name);
	if (is_valid_key(key)) add_key_line(buffer, key);
}

void send_storage_stats(socket_t client) {
	text_buffer buffer = { NULL, 0, 0 };
	char line[320], read_token[128], write_token[128];
	read_secret(READ_SECRET_FILE, read_token, sizeof(read_token));
	read_secret(WRITE_SECRET_FILE, write_token, sizeof(write_token));
	snprintf(line, sizeof(line), "T\t%s\t%s\n", read_token, write_token);
	add_text(&buffer, line);
	snprintf(line, sizeof(line), "C\t%d\t%lld\t%lld\t%ld\n", transfer_count, total_bytes_in, total_bytes_out, (long)(time(NULL) - server_started));
	add_text(&buffer, line);

	#ifdef _WIN32
		struct _finddata_t found;
		intptr_t search = _findfirst(STATES_DIR "/*.json", &found);
		if (search != -1) {
			do add_stored_file(&buffer, found.name); while (_findnext(search, &found) == 0);
			_findclose(search);
		}
	#else
		DIR *folder = opendir(STATES_DIR);
		if (folder != NULL) {
			struct dirent *item;
			while ((item = readdir(folder)) != NULL) add_stored_file(&buffer, item->d_name);
			closedir(folder);
		}
	#endif

	int first = transfer_count > MAX_LOG_ENTRIES ? transfer_count - MAX_LOG_ENTRIES : 0;
	for (int i = first; i < transfer_count; i++) {
		transfer_entry *entry = &transfer_log[i % MAX_LOG_ENTRIES];
		snprintf(line, sizeof(line), "L\t%d\t%ld\t%s\t%s\t%d\t%ld\n", entry->id, (long)entry->time, entry->key, entry->is_inbound ? "IN" : "OUT", entry->status, entry->bytes);
		add_text(&buffer, line);
	}
	if (buffer.text == NULL) send_reply(client, "500 Internal Server Error", "Out of memory.");
	else send_asset(client, "text/plain; charset=utf-8", (const unsigned char *)buffer.text, (unsigned int)buffer.used);
	free(buffer.text);
}

void handle_storage(socket_t client, char *body) {
	char *action = strchr(body, '\n'); // The body is the client id, the action, then what it applies to.
	char *argument = NULL;
	if (action != NULL) {
		*action++ = '\0';
		argument = strchr(action, '\n');
		if (argument != NULL) *argument++ = '\0';
	}
	int asker = argument != NULL ? find_client(body) : -1;
	if (asker == -1 || clients[asker].role != ROLE_ADMIN) {
		send_reply(client, "403 Forbidden", "Forbidden: admins only.");
		return;
	}
	char path[128];
	snprintf(path, sizeof(path), "%s/%.64s.json", STATES_DIR, argument);

	if (strcmp(action, "stats") == 0) {
		send_storage_stats(client);
	} else if (strcmp(action, "cycle") == 0 && (strcmp(argument, "read") == 0 || strcmp(argument, "write") == 0)) {
		create_secret(argument[0] == 'r' ? READ_SECRET_FILE : WRITE_SECRET_FILE);
		printf("[STORAGE] %s cycled the %s token\n", current_name(asker), argument);
		fflush(stdout);
		send_reply(client, "200 OK", "Cycled.");
	} else if (strcmp(action, "view") == 0 && is_valid_key(argument)) {
		FILE *file = fopen(path, "rb");
		if (file == NULL) {
			send_reply(client, "404 Not Found", "No state for key.");
			return;
		}
		fseek(file, 0, SEEK_END);
		long length = ftell(file);
		rewind(file);
		char *data = malloc((size_t)length + 1);
		if (data != NULL && fread(data, 1, (size_t)length, file) == (size_t)length) send_asset(client, "text/plain; charset=utf-8", (const unsigned char *)data, (unsigned int)length);
		else send_reply(client, "500 Internal Server Error", "Could not read it.");
		free(data);
		fclose(file);
	} else if (strcmp(action, "delete") == 0 && is_valid_key(argument)) {
		remove(path);
		key_counter *counter = find_counter(argument, 0);
		if (counter != NULL) *counter = key_counters[--key_counter_count];
		send_reply(client, "200 OK", "Deleted.");
	} else {
		send_reply(client, "400 Bad Request", "Unknown request.");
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
	MAKE_DIR(UPLOAD_DIR);
	ensure_storage();

	#ifndef _WIN32
		signal(SIGPIPE, SIG_IGN); // A browser closing mid-download must not stop the server.
	#endif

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

	// LOAD EVERY CLIENT SEEN IN EARLIER RUNS
	load_clients(); // They all show as offline until their page sends its next heartbeat. Any older than the forget limit are dropped by the first clean-up.
	load_admins(); // Must come after the clients are loaded, because it hands the admin role to clients already in the list.
	load_links(); // Which extra devices belong to which account.
	load_rooms();

	listen(server_fd, 32); // Switches the socket into 'waiting for visitors' mode with a queue of 32, as a page with several videos asks for many things at once.
	printf("=== SERVER ONLINE (Port %d) ===\n", PORT);
	printf("Waiting for incoming connections...\n\n");
	fflush(stdout);

	// LOOP WAITING FOR REQUESTS
	while (1) {
		client_fd = accept(server_fd, (struct sockaddr *)&address, &addrlen); // Pause until a device connects.
		if (client_fd == INVALID_SOCK) continue; // If the connection dropped instantly, skip and wait again.

		#ifdef _WIN32
			DWORD timeout = SOCKET_TIMEOUT_SECONDS * 1000; // Windows counts in milliseconds.
		#else
			struct timeval timeout = { SOCKET_TIMEOUT_SECONDS, 0 };
		#endif
		setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, (const char *)&timeout, sizeof(timeout));
		setsockopt(client_fd, SOL_SOCKET, SO_SNDTIMEO, (const char *)&timeout, sizeof(timeout));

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

			// RECEIVE A FILE (PUBLIC)
			else if (strncmp(buffer, "POST /upload?", 13) == 0 && body_start != NULL) {
				receive_upload(client_fd, buffer, body_start, total_read - (int)(body_start - buffer), content_length);
			}

			// SERVE AN UPLOADED FILE
			else if (strncmp(buffer, "GET /files/", 11) == 0) {
				send_uploaded_file(client_fd, buffer);
			}

			// SAVE STATES FOR OTHER WEBSITES
			else if (strncmp(buffer, "OPTIONS /sync", 13) == 0) { // The browser asking permission before a cross-site request.
				send_json(client_fd, "204 No Content", "");
			}
			else if ((strncmp(buffer, "GET /sync", 9) == 0 && (buffer[9] == '?' || buffer[9] == ' ')) || (strncmp(buffer, "POST /sync", 10) == 0 && (buffer[10] == '?' || buffer[10] == ' '))) {
				if (body_start != NULL) handle_sync(client_fd, buffer, body_start, total_read - (int)(body_start - buffer), content_length, buffer[0] == 'P');
			}
			else if (strncmp(buffer, "POST /storage ", 14) == 0 && body_start != NULL) {
				handle_storage(client_fd, body_start);
			}

			// ROOMS
			else if (strncmp(buffer, "GET /rooms ", 11) == 0) {
				send_room_list(client_fd);
			}
			else if (strncmp(buffer, "POST /rooms ", 12) == 0 && body_start != NULL) {
				change_rooms(client_fd, body_start);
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
					char *split = strchr(body_start, '\n'); // The body is the client id, a line break, then the room id, a line break and the message.
					char *second_split = split != NULL ? strchr(split + 1, '\n') : NULL;
					if (second_split != NULL) {
						*split = '\0'; // Cut the body so 'body_start' is the client id, 'split + 1' the room id and 'second_split + 1' the message.
						int room_id = atoi(split + 1);
						char client_id[33];
						char text[MAX_TEXT_LEN];
						clean_field(client_id, body_start, sizeof(client_id));
						clean_field(text, second_split + 1, sizeof(text));
						if (client_id[0] != '\0' && text[0] != '\0' && find_room(room_id) != -1) {
							int index = record_client(client_id); // Look the client up, creating it if this is its first contact. The server decides the name, so nobody can post under a name they have not been given.
							if (index == -1) {
								status = "500 Internal Server Error";
								reply = "Out of memory.";
							} else {
								const char *name = current_name(index);
								append_chat_message(name, text, clients[index].role, clients[index].number, room_id); // The role is stamped on the message now, so later changes to the role do not rewrite history. The number says who wrote it, because names can change or be shared.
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

			// REMOVE A CHAT MESSAGE (ADMINS ONLY)
			else if (strncmp(buffer, "POST /delete ", 13) == 0) { // Check if someone is trying to delete a chat message.
				char client_id[33] = {0};
				int message_id = 0;
				if (body_start != NULL) {
					char *split = strchr(body_start, '\n'); // The body is the client id, a line break, then the message id.
					if (split != NULL) {
						*split = '\0'; // Cut the body in two so 'body_start' is the id and 'split + 1' is the message id.
						clean_field(client_id, body_start, sizeof(client_id));
						message_id = atoi(split + 1);
					}
				}
				int index = (client_id[0] != '\0') ? find_client(client_id) : -1;
				if (index == -1 || clients[index].role != ROLE_ADMIN) { // The server's own record of the role decides, never anything the page claims.
					printf("[BLOCKED] Delete attempt from a client that is not an admin.\n\n");
					fflush(stdout);
					send_reply(client_fd, "403 Forbidden", "Forbidden: admins only.");
				} else if (delete_chat_message(message_id)) {
					printf("[CHAT] Message %d deleted by %s.\n\n", message_id, current_name(index));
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

			// APPOINT ANOTHER CLIENT AS AN ADMIN (ADMINS ONLY)
			else if (strncmp(buffer, "POST /appoint ", 14) == 0) { // Check if a client wants to appoint someone as an admin.
				char client_id[33] = {0};
				int target_number = 0;
				if (body_start != NULL) {
					char *split = strchr(body_start, '\n'); // The body is the appointing client's id, a line break, then the client number of the person to appoint.
					if (split != NULL) {
						*split = '\0'; // Cut the body in two so 'body_start' is the id and 'split + 1' is the number.
						clean_field(client_id, body_start, sizeof(client_id));
						target_number = atoi(split + 1);
					}
				}
				int index = (client_id[0] != '\0') ? find_client(client_id) : -1;
				if (index == -1 || clients[index].role != ROLE_ADMIN) { // Only an existing admin may appoint, and the server's own record decides.
					printf("[BLOCKED] Appoint attempt from a client that is not an admin.\n\n");
					fflush(stdout);
					send_reply(client_fd, "403 Forbidden", "Forbidden: admins only.");
				} else {
					int target_index = find_client_by_number(target_number);
					if (target_index == -1) {
						send_reply(client_fd, "404 Not Found", "No client with that number.");
					} else {
						make_client_admin(target_index);
						printf("[ROLE] %s appointed %s as an admin.\n\n", current_name(index), current_name(target_index));
						fflush(stdout);
						send_reply(client_fd, "200 OK", "Appointed.");
					}
				}
			}

			// SEND A CLIENT'S NAME HISTORY (PUBLIC, TO ANY KNOWN CLIENT)
			else if (strncmp(buffer, "POST /names ", 12) == 0) { // Check if a page wants a list of names.
				char client_id[33] = {0};
				int target_number = 0; // 0 means 'my own history'.
				if (body_start != NULL) {
					char *split = strchr(body_start, '\n'); // The body is the asking client's id, optionally followed by a line break and the client number whose history is wanted.
					if (split != NULL) {
						*split = '\0'; // Cut the body in two so 'body_start' is the id and 'split + 1' is the number.
						target_number = atoi(split + 1);
					}
					clean_field(client_id, body_start, sizeof(client_id));
				}
				int asker_index = (client_id[0] != '\0') ? find_client(client_id) : -1; // The asker must still be a known client, so strangers cannot read the history.
				int index = (target_number != 0) ? find_client_by_number(target_number) : asker_index;
				if (asker_index == -1 || index == -1) {
					send_reply(client_fd, "404 Not Found", "Unknown client.");
				} else {
					char names_list[256]; // Six names of up to 23 bytes plus separators come to well under 200 bytes.
					size_t used = 0;
					names_list[0] = '\0';
					for (int n = 0; n < clients[index].name_count; n++) {
						used += (size_t)snprintf(names_list + used, sizeof(names_list) - used, "%s\t%d\t%ld\n", clients[index].names[n], clients[index].name_roles[n], (long)clients[index].name_ended[n]); // One line per name, oldest first: the name, the highest role held under it, then when it stopped being used (0 for the name in use).
					}
					send_reply(client_fd, "200 OK", names_list);
				}
			}

			// SEND YOUR OWN CURRENT LINKING CODE
			else if (strncmp(buffer, "POST /linkcode ", 15) == 0) { // Check if a page wants the code to show in its owner's window.
				char client_id[33] = {0};
				if (body_start != NULL) clean_field(client_id, body_start, sizeof(client_id));
				int index = (client_id[0] != '\0') ? find_client(client_id) : -1;
				unsigned int code = (index != -1) ? current_link_code(index) : 0;
				if (code == 0) {
					send_reply(client_fd, "400 Bad Request", "Could not make a code.");
				} else {
					char code_text[16];
					snprintf(code_text, sizeof(code_text), "%u", code);
					send_reply(client_fd, "200 OK", code_text);
				}
			}

			// USE A LINKING CODE
			else if (strncmp(buffer, "POST /link ", 11) == 0) { // Check if a device is trying to join an account.
				char client_id[33] = {0};
				char code[7] = {0};
				if (body_start != NULL) {
					char *split = strchr(body_start, '\n'); // The body is this device's id, a line break, then the code.
					if (split != NULL) {
						*split = '\0';
						clean_field(client_id, body_start, sizeof(client_id));
						clean_field(code, split + 1, sizeof(code));
					}
				}
				const char *problem = (client_id[0] == '\0') ? "Missing client id." : join_account(client_id, code);
				if (problem == NULL) {
					printf("[LINK] A device was linked to %s.\n\n", current_name(find_client(client_id)));
					fflush(stdout);
					send_reply(client_fd, "200 OK", "Device linked.");
				} else {
					send_reply(client_fd, "400 Bad Request", problem);
				}
			}

			// SIGN OUT OTHER DEVICES
			else if (strncmp(buffer, "POST /signout ", 14) == 0) { // Check if a device wants to be the only one on its account.
				char client_id[33] = {0};
				if (body_start != NULL) clean_field(client_id, body_start, sizeof(client_id));
				int index = (client_id[0] != '\0') ? find_client(client_id) : -1;
				if (index == -1) {
					send_reply(client_fd, "404 Not Found", "Unknown client.");
				} else {
					keep_only_device(index, client_id);
					send_reply(client_fd, "200 OK", "Other devices signed out.");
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

			// ANYTHING ELSE SENT BY POST
			else if (strncmp(buffer, "POST ", 5) == 0) { // Check if a device is sending something this server has no route for.
				send_reply(client_fd, "404 Not Found", "Unknown request."); // Every real POST route sits above this one, so whatever reaches here is a mistake.
			}
		}
		CLOSE_SOCKET(client_fd); // Stop the connection with this specific visitor to continue the loop for listening for connections.
		forget_old_clients(); // Drop anyone not seen for 30 days (checks at most once a minute).
		save_clients_if_due(); // Write the client list to disk if something changed and 30 seconds have passed (or a new client, name change or forgotten client is waiting).
	}
	return 0; // Report to the operating system that this program is finished with zero errors.
}