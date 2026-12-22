const tokenInput = document.getElementById('token-input');
tokenInput.value = localStorage.getItem('admin-token') || ''; // Pre-fill saved token if entered previously.

document.getElementById('send-button').addEventListener('click', async () => {
	const input = document.getElementById('message-input');
	const status = document.getElementById('status');
	localStorage.setItem('admin-token', tokenInput.value); // Save token in browser so you don't retype it next time.
	status.textContent = 'Sending...';
	const response = await fetch('/', {
		method: 'POST',
		headers: { 'x-admin-token': tokenInput.value },
		body: input.value
	});

	const reply = await response.text();
	status.textContent = reply;
	if (response.ok) input.value = '';
});

let chatLog = document.getElementById(`feed`)
let nameInput = document.getElementById(`name-input`)
let nameInfo = document.getElementById(`name-info`)
let renameButton = document.getElementById(`rename-button`)
let chatField = document.getElementById(`chat-field`)
let statusLine = document.getElementById(`status`)

let clientId = localStorage.getItem(`client-id`) || `` // Identifies this browser to the server so it is listed once, however many tabs are open.
if (clientId === ``) {
	clientId = Math.random().toString(36).slice(2) + Date.now().toString(36) // Not crypto.randomUUID, because it only exists on https or localhost pages and this page may be opened over plain http.
	localStorage.setItem(`client-id`, clientId)
}

let nameChangesLeft = 0 // Filled in by every heartbeat reply. The server is the authority, this copy only drives the buttons.
let isAdmin = false // Filled in by every heartbeat reply. It only decides whether delete buttons are drawn, the server still checks the token on every delete.

let loadMessages = async () => {
	let response = await fetch(`/messages`)
	let historyText = await response.text()

	let wasAtBottom = chatLog.scrollTop + chatLog.clientHeight >= chatLog.scrollHeight - 20 // Only jump to the newest message if the reader was already at the bottom, so polling never pulls them away from older messages.

	chatLog.replaceChildren() // Clear the old rows before redrawing the whole history.

	for (let line of historyText.split(/\r?\n/)) {
		if (line === ``) continue

		let [messageId, timestampSeconds, authorName, messageText, authorRole = `0`] = line.split(`\t`) // Older messages have no role field, so they default to a normal user. The text never contains a tab because the server swaps those for spaces.

		let messageRow = document.createElement(`div`)
		messageRow.className = `chat-message`

		let timestampLabel = document.createElement(`small`)
		timestampLabel.textContent = new Date(Number(timestampSeconds) * 1000).toLocaleString(undefined, {
			year: 'numeric',
			month: 'numeric',
			day: 'numeric',
			hour: 'numeric',
			minute: '2-digit',
			hour12: true
		});

		let nameLabel = document.createElement(`strong`)
		nameLabel.textContent = authorName // textContent (never innerHTML) so posted text can never run as code.
		if (authorRole === `1`) nameLabel.classList.add(`admin`) // The role the author had when they sent this message.

		let textLabel = document.createElement(`span`)
		textLabel.textContent = messageText

		let buttons = document.createElement(`div`)
		buttons.className = `buttons-wrapper`

		if (isAdmin) { // Only show delete buttons to admin clients. The server still checks the token, this just hides buttons that could not work.
			let deleteButton = document.createElement(`button`)
			deleteButton.className = `delete-button`
			deleteButton.addEventListener(`click`, () => deleteMessage(messageId))
			buttons.append(deleteButton)
		}

		messageRow.append(nameLabel, timestampLabel, document.createElement(`br`), textLabel, buttons)

		chatLog.append(messageRow)
	}

	if (wasAtBottom) chatLog.scrollTop = chatLog.scrollHeight
}

let sendMessage = async () => {
	let messageText = chatField.value.trim()

	if (messageText === ``) return

	let response = await fetch(`/send`, {
		method: `POST`,
		body: `${clientId}\n${messageText}` // The server splits this at the first line break into client id and message, then looks up your name itself.
	})

	statusLine.textContent = await response.text()
	if (response.ok) chatField.value = ``
	loadMessages()
}

let deleteMessage = async (messageId) => {
	let response = await fetch(`/delete`, {
		method: `POST`,
		headers: {
			[`x-admin-token`]: tokenInput.value
		},
		body: messageId
	})

	statusLine.textContent = await response.text() // Show 'Deleted.' or the reason it failed.
	loadMessages()
}

chatField.addEventListener(`keydown`, (event) => {
	if (event.key === `Enter`) sendMessage() // Enter sends, like a normal chat box.
})

let connectionList = document.getElementById(`connection-list`)

let changeName = async () => {
	let newName = nameInput.value.trim()

	if (newName === `` || nameChangesLeft <= 0) return

	if (new TextEncoder().encode(newName).length > 23) { // The server keeps at most 23 bytes (MAX_NAME_LEN minus the end marker), and accents and emoji take more than one byte each.
		statusLine.textContent = `That name is too long.`
		return
	}

	if (!confirm(`Change your name to ${newName}? This uses 1 of your ${nameChangesLeft} remaining name changes.`)) return // Ask first, because a change cannot be undone.

	let response = await fetch(`/rename`, {
		method: `POST`,
		body: `${clientId}\n${newName}`
	})

	statusLine.textContent = await response.text() // Show 'Name changed.' or the reason it failed.

	if (response.ok) nameInput.value = ``

	refreshConnections() // Show the new name and the new count straight away.
}

let unlockAdmin = async () => {
	if (tokenInput.value === ``) return

	let response = await fetch(`/unlock`, {
		method: `POST`,
		headers: {
			[`x-admin-token`]: tokenInput.value
		},
		body: clientId
	})

	statusLine.textContent = await response.text() // Show 'Admin unlocked.' or the reason it failed.

	if (response.ok) localStorage.setItem(`admin-token`, tokenInput.value) // Keep the token only once it has proved correct, so it is still there for deleting after a reload.

	refreshConnections() // Pick up the new role straight away.
}

let refreshConnections = async () => {
	let response = await fetch(`/heartbeat`, {
		method: `POST`,
		body: clientId
	})

	if (!response.ok) return // Keep showing the old list rather than blanking it on an error.

	let listText = await response.text()

	let connections = []

	for (let line of listText.split(/\r?\n/)) {
		if (line === ``) continue

		let [connectionName, isOnlineFlag, isYouFlag, lastSeenSeconds, changesLeft, role] = line.split(`\t`)

		connections.push({
			name: connectionName,
			isOnline: isOnlineFlag === `1`,
			isYou: isYouFlag === `1`,
			lastSeenSeconds: Number(lastSeenSeconds),
			changesLeft: Number(changesLeft),
			isAdmin: role === `1`
		})
	}

	connections.sort((first, second) => first.name.localeCompare(second.name, undefined, {
		numeric: true
	})) // Every group is sorted by name alone, with digits compared as numbers so anon2 comes before anon10, and never by last seen because that would reshuffle the rows on every heartbeat.

	connectionList.replaceChildren() // Clear the old rows before redrawing the whole list.

	let groups = [
		{
			key: `admin`,
			title: `Administrator`,
			rows: []
		},
		{
			key: `client`,
			title: `Client`,
			rows: []
		},
		{
			key: `offline`,
			title: `Offline`,
			rows: []
		}
	] // The order here is the order on screen. Offline comes last and overrides roles, so an offline administrator is listed under Offline.

	for (let connection of connections) {
		let connectionRow = document.createElement(`div`)
		connectionRow.classList.add(`connection`)
		connectionRow.classList.add(connection.isOnline ? `online` : `offline`)

		if (connection.isYou) {
			connectionRow.classList.add(`you`)

			if (isAdmin !== connection.isAdmin) { // The role just changed, for example right after unlocking.
				isAdmin = connection.isAdmin
				loadMessages() // Redraw the chat now so the delete buttons appear or disappear straight away.
			}

			nameChangesLeft = connection.changesLeft
			let changesText = nameChangesLeft === 0 ? `no name changes left` : `${nameChangesLeft} name ${nameChangesLeft === 1 ? `change` : `changes`} left`
			nameInfo.textContent = `You are ${connection.name} \u00b7 ${changesText}`
			nameInput.disabled = nameChangesLeft === 0 // Block the box and button once every change is used.
			renameButton.disabled = nameChangesLeft === 0
		}

		let statusMarker = document.createElement(`span`)
		statusMarker.className = `status-marker`

		let nameLabel = document.createElement(`span`)
		nameLabel.className = `connection-name`
		if (connection.isAdmin) nameLabel.classList.add(`admin`)
		nameLabel.textContent = connection.isYou ? `${connection.name} (you)` : connection.name // textContent (never innerHTML) so a name can never run as code.

		connectionRow.append(statusMarker, nameLabel)

		let groupKey = !connection.isOnline ? `offline` : connection.isAdmin ? `admin` : `client` // Offline beats role, and role then decides between the two online groups.
		groups.find((group) => group.key === groupKey).rows.push(connectionRow) // Rows are collected per group first so each heading can show its count before anything is drawn.
	}

	for (let group of groups) {
		if (group.rows.length === 0) continue // A group with nobody in it is hidden.

		let groupHeading = document.createElement(`div`)
		groupHeading.className = `group-heading`
		groupHeading.textContent = `${group.title} \u2014 ${group.rows.length}` // The title, a dash, then how many connections are in the group.

		connectionList.append(groupHeading, ...group.rows)
	}
}

renameButton.addEventListener(`click`, changeName)

tokenInput.addEventListener(`change`, unlockAdmin) // 'change' fires when the box is left or Enter is pressed after typing, so the token is checked once instead of on every keystroke.

nameInput.addEventListener(`keydown`, (event) => {
	if (event.key === `Enter`) changeName() // Enter asks to change the name, like the chat box.
})

loadMessages()
refreshConnections() // Register as connected straight away instead of waiting for the first interval.
setInterval(loadMessages, 3000) // Re-fetch the history every 3 seconds so other people's messages appear.
setInterval(refreshConnections, 3000) // Send a heartbeat and refresh the connections list every 3 seconds. The server shows anyone silent for 10 seconds as offline.