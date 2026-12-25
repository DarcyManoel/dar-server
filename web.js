let chatLog = document.getElementById(`feed`)
let nameInput = document.getElementById(`name-input`)
let profileName = document.getElementById(`profile-name`) // The big name in the toolbar. It is also the button that opens the rename window.
let profileRole = document.getElementById(`profile-role`)
let modalBackdrop = document.getElementById(`modal-backdrop`)
let nameHistory = document.getElementById(`name-history`)
let profileCard = document.getElementById(`profile-card`)
let cardName = document.getElementById(`card-name`)
let cardRole = document.getElementById(`card-role`)
let cardDetails = document.getElementById(`card-details`)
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
let openCardNumber = 0 // The client number of whoever the profile window is showing, or 0 while it is closed.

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

let formatDate = (seconds) => seconds === 0 ? `Unknown` : new Date(seconds * 1000).toLocaleDateString(undefined, {
	year: `numeric`,
	month: `short`,
	day: `numeric`
}) // A time of 0 means the server never recorded it, which happens for entries saved before dates were kept.

let formatIdleTime = (idleSeconds) => {
	let minutes = Math.floor(idleSeconds / 60)
	let hours = Math.floor(minutes / 60)
	let days = Math.floor(hours / 24)

	if (days >= 1) return `${days} ${days === 1 ? `day` : `days`} ago`
	if (hours >= 1) return `${hours} ${hours === 1 ? `hour` : `hours`} ago`
	if (minutes >= 1) return `${minutes} ${minutes === 1 ? `minute` : `minutes`} ago`

	return `less than a minute ago` // Offline starts after 10 seconds of silence, so this is the shortest an offline client can show.
}

let loadNameHistory = async () => {
	let response = await fetch(`/names`, {
		method: `POST`,
		body: clientId
	})

	if (!response.ok) return

	let historyText = await response.text()

	let names = []

	for (let line of historyText.split(/\r?\n/)) {
		if (line === ``) continue

		let [pastName, pastRole, endedSeconds] = line.split(`\t`)

		names.push({
			name: pastName,
			isAdmin: pastRole === `1`,
			endedSeconds: Number(endedSeconds)
		})
	}

	names.reverse() // Newest first, so the name you have now sits at the top.

	nameHistory.replaceChildren()

	for (let [position, entry] of names.entries()) {
		let nameEntry = document.createElement(`div`)
		nameEntry.className = `name-entry`

		let entryName = document.createElement(`span`)
		entryName.className = `entry-name`
		if (entry.isAdmin) entryName.classList.add(`admin`) // The highest role you held while you wore this name.
		entryName.textContent = entry.name // textContent (never innerHTML) so a name can never run as code.

		let entryDate = document.createElement(`small`)
		entryDate.className = `entry-date`
		entryDate.textContent = position === 0 ? `Now` : formatDate(entry.endedSeconds) // The newest entry is the name in use, so it was last used right now. Older ones show the day they were replaced.

		nameEntry.append(entryName, entryDate)
		nameHistory.append(nameEntry)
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

let renderProfileCard = (connection) => {
	cardName.textContent = connection.name // textContent (never innerHTML) so a name can never run as code.
	cardName.classList.toggle(`admin`, connection.isAdmin)
	cardRole.textContent = connection.isAdmin ? `Administrator` : `Client`

	let details = [
		{
			label: `Client number`,
			value: `#${connection.number}`
		},
		{
			label: `First connected`,
			value: formatDate(connection.firstSeenSeconds)
		},
		{
			label: `Last seen`,
			value: connection.isOnline ? `now` : formatIdleTime(connection.idleSeconds)
		},
		{
			label: `Name changes`,
			value: `${connection.nameChanges}`
		}
	]

	cardDetails.replaceChildren()

	for (let detail of details) {
		let detailRow = document.createElement(`div`)
		detailRow.className = `detail`

		let detailLabel = document.createElement(`small`)
		detailLabel.textContent = detail.label

		let detailValue = document.createElement(`span`)
		detailValue.textContent = detail.value

		detailRow.append(detailLabel, detailValue)
		cardDetails.append(detailRow)
	}

	appointButton.hidden = !isAdmin || connection.isAdmin // Only an admin sees the button, and only for someone who is not an admin yet.
}

let showProfileCard = (event, connection) => {
	event.stopPropagation() // Stops the page-wide click handler from closing the window in the same click that opened it.

	openCardNumber = connection.number
	renderProfileCard(connection)

	profileCard.classList.add(`open`) // Shown before measuring, because a hidden element has no size.

	let gap = 12 // Space between the cursor and the window.
	let margin = 8 // Space kept free at every screen edge.
	let cardWidth = profileCard.offsetWidth
	let cardHeight = profileCard.offsetHeight

	let leftEdge = event.clientX + gap // Prefer the right side of the cursor, and flip to the left when there is no room, which is usual because the connections list sits on the right.
	if (leftEdge + cardWidth > window.innerWidth - margin) leftEdge = event.clientX - gap - cardWidth

	profileCard.style.left = `${Math.max(margin, Math.min(leftEdge, window.innerWidth - cardWidth - margin))}px` // The last clamp keeps the whole window on screen whatever happens above.
	profileCard.style.top = `${Math.max(margin, Math.min(event.clientY - gap, window.innerHeight - cardHeight - margin))}px`
}

let closeProfileCard = () => {
	openCardNumber = 0
	profileCard.classList.remove(`open`)
}

let appointAdmin = async () => {
	await fetch(`/appoint`, {
		method: `POST`,
		body: `${clientId}\n${openCardNumber}` // The server checks that the sender is an admin, then promotes the client with this number.
	})

	refreshConnections() // The open window redraws itself from the fresh list, so the button disappears once the appointment has worked.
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

		let [connectionName, isOnlineFlag, isYouFlag, lastSeenSeconds, changesLeft, role, clientNumber, firstSeenSeconds, idleSeconds, nameChanges] = line.split(`\t`)

		connections.push({
			name: connectionName,
			isOnline: isOnlineFlag === `1`,
			isYou: isYouFlag === `1`,
			lastSeenSeconds: Number(lastSeenSeconds),
			changesLeft: Number(changesLeft),
			isAdmin: role === `1`,
			number: Number(clientNumber),
			firstSeenSeconds: Number(firstSeenSeconds),
			idleSeconds: Number(idleSeconds),
			nameChanges: Number(nameChanges)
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

		connectionRow.addEventListener(`click`, (event) => showProfileCard(event, connection)) // Every row opens that person's profile window.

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

	if (openCardNumber !== 0) { // A profile window is open, so bring it up to date instead of leaving 'now' and 'ago' frozen.
		let openConnection = connections.find((connection) => connection.number === openCardNumber)

		if (openConnection) renderProfileCard(openConnection)
		else closeProfileCard() // That client has been forgotten.
	}
}

profileName.addEventListener(`click`, openProfile)

appointButton.addEventListener(`click`, appointAdmin)

profileCard.addEventListener(`click`, (event) => {
	event.stopPropagation() // Clicks inside the window must not reach the page-wide handler that closes it.
})

window.addEventListener(`resize`, closeProfileCard) // The window was placed for the old screen size, so it is simply closed.

nameInput.addEventListener(`input`, checkNameLength)

nameInput.addEventListener(`keydown`, (event) => {
	if (event.key === `Enter`) changeName() // Enter asks to change the name, and the confirmation prompt has the final say.
})

modalBackdrop.addEventListener(`click`, (event) => {
	if (event.target === modalBackdrop) closeProfile() // Only a click on the dark area closes the window, not clicks inside it.
})

document.addEventListener(`click`, () => {
	closeProfileCard() // Any click elsewhere closes the profile window.
})

document.addEventListener(`keydown`, (event) => {
	if (event.key !== `Escape`) return

	closeProfile()
	closeProfileCard()
})

let contentContainer = document.getElementById(`content`)
let touchStartX = 0
let touchCurrentX = 0

window.addEventListener(`touchstart`, (event) => {
	if (window.innerWidth > 768) return
	touchStartX = event.touches[0].clientX
	touchCurrentX = touchStartX
}, { passive: true })

window.addEventListener(`touchmove`, (event) => {
	if (window.innerWidth > 768) return
	touchCurrentX = event.touches[0].clientX
}, { passive: true })

window.addEventListener(`touchend`, () => {
	if (window.innerWidth > 768) return
	let diff = touchCurrentX - touchStartX
	let threshold = 60

	if (Math.abs(diff) < threshold) return

	if (touchStartX < 30 && diff > 0) {
		contentContainer.classList.remove(`show-right`)
		contentContainer.classList.add(`show-left`)
	} else if (touchStartX > window.innerWidth - 30 && diff < 0) {
		contentContainer.classList.remove(`show-left`)
		contentContainer.classList.add(`show-right`)
	} else {
		if (diff > threshold && contentContainer.classList.contains(`show-right`)) {
			contentContainer.classList.remove(`show-right`)
			contentContainer.classList.add(`show-left`)
		} else if (diff < -threshold && contentContainer.classList.contains(`show-left`)) {
			contentContainer.classList.remove(`show-left`)
			contentContainer.classList.add(`show-right`)
		}
	}
})

loadMessages()
refreshConnections() // Register as connected straight away instead of waiting for the first interval.
setInterval(loadMessages, 3000) // Re-fetch the history every 3 seconds so other people's messages appear.
setInterval(refreshConnections, 3000) // Send a heartbeat and refresh the connections list every 3 seconds. The server shows anyone silent for 10 seconds as offline.