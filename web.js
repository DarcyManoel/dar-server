let chatLog = document.getElementById(`feed`)
let nameInput = document.getElementById(`name-input`)
let profileButton = document.getElementById(`profile-button`)
let profileName = document.getElementById(`profile-name`)
let profileRole = document.getElementById(`profile-role`)
let modalBackdrop = document.getElementById(`modal-backdrop`)
let nameHistory = document.getElementById(`name-history`)
let contextMenu = document.getElementById(`context-menu`)
let appointButton = document.getElementById(`appoint-button`)
let chatField = document.getElementById(`chat-field`)

let clientId = localStorage.getItem(`client-id`) || `` // Identifies this browser to the server so it is listed once, however many tabs are open.
if (clientId === ``) {
	clientId = Array.from(crypto.getRandomValues(new Uint8Array(16)), (byteValue) => byteValue.toString(16).padStart(2, `0`)).join(``) // 32 hex characters from the browser's secure random source, because the id is now the only proof that you are an admin. Not crypto.randomUUID, because that only exists on https or localhost pages and this page may be opened over plain http.
	localStorage.setItem(`client-id`, clientId)
}

let nameChangesLeft = 0 // Filled in by every heartbeat reply. The server is the authority, this copy only drives the buttons.
let isAdmin = false // Filled in by every heartbeat reply. It only decides whether delete buttons are drawn, the server still checks the role on every delete.
let currentName = `` // Filled in by every heartbeat reply, so renaming to the name you already have can be skipped without asking.
let appointTargetNumber = 0 // The client number of whoever the appoint menu was opened for.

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

		if (isAdmin) { // Only show delete buttons to admin clients. The server still checks the role, this just hides buttons that could not work.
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

	if (response.ok) chatField.value = ``
	loadMessages()
}

let deleteMessage = async (messageId) => {
	await fetch(`/delete`, {
		method: `POST`,
		body: `${clientId}\n${messageId}` // The server checks that this client is an admin, so the page cannot delete anything on its own say-so.
	})

	loadMessages()
}

chatField.addEventListener(`keydown`, (event) => {
	if (event.key === `Enter`) sendMessage() // Enter sends, like a normal chat box.
})

let connectionList = document.getElementById(`connection-list`)

let checkNameLength = () => {
	let isTooLong = new TextEncoder().encode(nameInput.value.trim()).length > 23 // The server keeps at most 23 bytes (MAX_NAME_LEN minus the end marker), and accents and emoji take more than one byte each.
	nameInput.classList.toggle(`invalid`, isTooLong) // A red outline says why Enter does nothing.
	return isTooLong
}

let changeName = async () => {
	let newName = nameInput.value.trim()

	if (newName === `` || newName === currentName || nameChangesLeft <= 0 || checkNameLength()) return // Nothing to change, no changes left, or the name is too long.

	if (!confirm(`Change your name to ${newName}? This uses 1 of your ${nameChangesLeft} remaining name changes.`)) return // Ask first, because a change cannot be undone.

	let response = await fetch(`/rename`, {
		method: `POST`,
		body: `${clientId}\n${newName}`
	})

	if (response.ok) nameInput.value = ``

	refreshConnections() // Show the new name and the new count straight away.
	loadNameHistory() // The name you just left joins the list under the box.
}

let loadNameHistory = async () => {
	let response = await fetch(`/names`, {
		method: `POST`,
		body: clientId
	})

	if (!response.ok) return

	let historyText = await response.text()

	let pastNames = []

	for (let line of historyText.split(/\r?\n/)) {
		if (line === ``) continue

		let [pastName, pastRole] = line.split(`\t`)

		pastNames.push({
			name: pastName,
			isAdmin: pastRole === `1`
		})
	}

	pastNames.pop() // The newest entry is your current name, which is already shown at the top of the page.
	pastNames.reverse() // Most recent previous name first.

	nameHistory.replaceChildren()

	for (let previousName of pastNames) {
		let previousNameRow = document.createElement(`div`)
		previousNameRow.className = `previous-name`
		if (previousName.isAdmin) previousNameRow.classList.add(`admin`) // The highest role you held while you wore this name.
		previousNameRow.textContent = previousName.name // textContent (never innerHTML) so a name can never run as code.

		nameHistory.append(previousNameRow)
	}
}

let openProfile = () => {
	modalBackdrop.classList.add(`open`)
	nameInput.value = ``
	nameInput.classList.remove(`invalid`)
	nameInput.focus()
	loadNameHistory()
}

let closeProfile = () => {
	modalBackdrop.classList.remove(`open`)
}

let showContextMenu = (event, connection) => {
	event.stopPropagation() // Stops the page-wide click handler from closing the menu in the same click that opened it.

	appointTargetNumber = connection.number

	contextMenu.hidden = false
	contextMenu.style.left = `${Math.min(event.clientX, window.innerWidth - contextMenu.offsetWidth - 8)}px` // Slide the menu left if it would run off the right edge, which matters because the connections list sits on the right.
	contextMenu.style.top = `${Math.min(event.clientY, window.innerHeight - contextMenu.offsetHeight - 8)}px`
}

let appointAdmin = async () => {
	contextMenu.hidden = true

	await fetch(`/appoint`, {
		method: `POST`,
		body: `${clientId}\n${appointTargetNumber}` // The server checks that the sender is an admin, then promotes the client with this number.
	})

	refreshConnections() // Show the new admin in the list straight away.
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

		let [connectionName, isOnlineFlag, isYouFlag, lastSeenSeconds, changesLeft, role, clientNumber] = line.split(`\t`)

		connections.push({
			name: connectionName,
			isOnline: isOnlineFlag === `1`,
			isYou: isYouFlag === `1`,
			lastSeenSeconds: Number(lastSeenSeconds),
			changesLeft: Number(changesLeft),
			isAdmin: role === `1`,
			number: Number(clientNumber)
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

	let viewerIsAdmin = connections.some((connection) => connection.isYou && connection.isAdmin) // Worked out before drawing, so every row knows whether it should be clickable.

	for (let connection of connections) {
		let connectionRow = document.createElement(`div`)
		connectionRow.classList.add(`connection`)
		connectionRow.classList.add(connection.isOnline ? `online` : `offline`)

		if (viewerIsAdmin && !connection.isAdmin) { // Admins can click anyone who is not an admin yet to open a menu for appointing them.
			connectionRow.classList.add(`appointable`)
			connectionRow.addEventListener(`click`, (event) => showContextMenu(event, connection))
		}

		if (connection.isYou) {
			if (isAdmin !== connection.isAdmin) { // The role just changed, for example right after being appointed.
				isAdmin = connection.isAdmin
				loadMessages() // Redraw the chat now so the delete buttons appear or disappear straight away.
			}

			currentName = connection.name
			nameChangesLeft = connection.changesLeft
			nameInput.placeholder = nameChangesLeft === 0 ? `No name changes left` : `New name (${nameChangesLeft} ${nameChangesLeft === 1 ? `change` : `changes`} left)...`
			nameInput.disabled = nameChangesLeft === 0 // Block the box once every change is used.
			profileName.textContent = connection.name
			profileName.classList.toggle(`admin`, connection.isAdmin) // The big name wears the same role colour as everywhere else.
			profileRole.textContent = connection.isAdmin ? `Administrator` : `` // Only admins get the fine print, and it stays uncoloured.
		}

		let statusMarker = document.createElement(`span`)
		statusMarker.className = `status-marker`

		let nameLabel = document.createElement(`span`)
		nameLabel.className = `connection-name`
		if (connection.isAdmin) nameLabel.classList.add(`admin`)
		nameLabel.textContent = connection.name // textContent (never innerHTML) so a name can never run as code.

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

profileButton.addEventListener(`click`, openProfile)

appointButton.addEventListener(`click`, appointAdmin)

nameInput.addEventListener(`input`, checkNameLength)

nameInput.addEventListener(`keydown`, (event) => {
	if (event.key === `Enter`) changeName() // Enter asks to change the name, and the confirmation prompt has the final say.
})

modalBackdrop.addEventListener(`click`, (event) => {
	if (event.target === modalBackdrop) closeProfile() // Only a click on the dark area closes the window, not clicks inside it.
})

document.addEventListener(`click`, () => {
	contextMenu.hidden = true // Any click elsewhere closes the appoint menu.
})

document.addEventListener(`keydown`, (event) => {
	if (event.key !== `Escape`) return

	closeProfile()
	contextMenu.hidden = true
})

loadMessages()
refreshConnections() // Register as connected straight away instead of waiting for the first interval.
setInterval(loadMessages, 3000) // Re-fetch the history every 3 seconds so other people's messages appear.
setInterval(refreshConnections, 3000) // Send a heartbeat and refresh the connections list every 3 seconds. The server shows anyone silent for 10 seconds as offline.