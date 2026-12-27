let chatLog = document.getElementById(`feed`)
let nameInput = document.getElementById(`name-input`)
let profileName = document.getElementById(`profile-name`) // The big name in the toolbar. It is also the button that opens the rename window.
let profileRole = document.getElementById(`profile-role`)
let modalBackdrop = document.getElementById(`modal-backdrop`)
let profileModal = document.getElementById(`profile-modal`)
let nameHistory = document.getElementById(`name-history`)
let profileCard = document.getElementById(`profile-card`)
let cardName = document.getElementById(`card-name`)
let cardNumber = document.getElementById(`card-number`)
let cardRole = document.getElementById(`card-role`)
let cardDetails = document.getElementById(`card-details`)
let appointButton = document.getElementById(`appoint-button`)
let chatField = document.getElementById(`chat-field`)
let sendButton = document.getElementById(`send-button`)
let attachButton = document.getElementById(`attach-button`)
let fileInput = document.getElementById(`file-input`)
let pendingFileButton = document.getElementById(`pending-file`)
let roomList = document.getElementById(`room-list`)
let addRoomButton = document.getElementById(`add-room-button`)

let currentRoomId = localStorage.getItem(`current-room`) || `1`
let openRoomMenuId = `` // The room whose admin buttons are showing.
let lastRoomListKey = ``
let myClientNumber = 0 // So your own messages never mark a room as unread.

let maximumUploadBytes = 10 * 1024 * 1024 // The server enforces the same limit.
let pendingFile = null // The file waiting to be sent with the next message.
let isUploading = false
let lastDrawnKey = `` // What the chat was last drawn from, so it is only redrawn when something changes.
let mediaElements = new Map() // Kept between redraws so pictures and videos do not reload or flicker.

let clientId = localStorage.getItem(`client-id`) || `` // Identifies this browser to the server so it is listed once, however many tabs are open.
if (clientId === ``) {
	clientId = Array.from(crypto.getRandomValues(new Uint8Array(16)), (byteValue) => byteValue.toString(16).padStart(2, `0`)).join(``) // 32 hex characters from the browser's secure random source, because the id is now the only proof that you are an admin. Not crypto.randomUUID, because that only exists on https or localhost pages and this page may be opened over plain http.
	localStorage.setItem(`client-id`, clientId)
}

let nameChangesLeft = 0 // Filled in by every heartbeat reply. The server is the authority, this copy only drives the buttons.
let currentView = `chat` // The page always starts on the chat.
let isAdmin = false // Filled in by every heartbeat reply. It only decides whether delete buttons are drawn, the server still checks the role on every delete.
let currentName = `` // Filled in by every heartbeat reply, so renaming to the name you already have can be skipped without asking.
let openCardNumber = 0 // The client number of whoever the profile window is showing, or 0 while it is closed.
let cardLastSeenText = `` // What the open profile window says under 'Last seen', so the name list can say the same about the name in use.
let connectionsByNumber = new Map() // Everyone from the latest heartbeat, looked up by client number when a sender's name in the chat is clicked.

let loadMessages = async () => {
	let response = await fetch(`/messages`)
	let historyText = await response.text()

	let roomResponse = await fetch(`/rooms`)
	let roomRecords = (await roomResponse.text()).split(`\n`).filter((line) => line !== ``).map((line) => {
		let [id, name] = line.split(`\t`)
		return {
			id: id,
			name: name
		}
	})
	if (roomRecords.length === 0) return

	if (!roomRecords.some((room) => room.id === currentRoomId)) currentRoomId = roomRecords[0].id // The room was deleted.

	let messageLines = historyText.split(/\r?\n/).filter((line) => line !== ``)
	drawRooms(roomRecords, findUnreadRooms(messageLines))

	let wasAtBottom = chatLog.scrollTop + chatLog.clientHeight >= chatLog.scrollHeight - 20 // Only jump to the newest message if the reader was already at the bottom, so polling never pulls them away from older messages.

	let drawnKey = JSON.stringify([
		historyText,
		currentRoomId,
		isAdmin,
		new Date().toDateString(),
		Array.from(connectionsByNumber.values(), (connection) => [connection.number, connection.name])
	])
	if (drawnKey === lastDrawnKey) return
	lastDrawnKey = drawnKey

	let previousRows = new Map(Array.from(chatLog.children, (row) => [row.dataset.key, row])) // Unchanged rows are left in place, because moving a video would pause it.
	let nextRows = []

	let previousHeading = `` // Who the message above was from, to decide whether this one can sit under the same name.
	let previousSeconds = 0

	for (let line of messageLines) {
		if (readRoomId(line) !== currentRoomId) continue

		let [messageId, timestampSeconds, authorName, messageText, authorRole = `0`, authorNumber = `0`, storedFileName = ``, originalFileName = ``] = line.split(`\t`) // Older messages have no role or number field, so they default to a normal user and an unknown author. The text never contains a tab because the server swaps those for spaces.

		let messageRow = document.createElement(`div`)
		messageRow.className = `chat-message`

		let timestampLabel = document.createElement(`small`)
		let sentDate = new Date(Number(timestampSeconds) * 1000)

		let yesterdayDate = new Date()
		yesterdayDate.setDate(yesterdayDate.getDate() - 1) // Stepping back a calendar day, not 24 hours, stays right across daylight saving changes.

		if (sentDate.toDateString() === new Date().toDateString()) {
			timestampLabel.textContent = sentDate.toLocaleTimeString(undefined, {
				hour: `numeric`,
				minute: `2-digit`,
				hour12: true
			})
		} else if (sentDate.toDateString() === yesterdayDate.toDateString()) {
			timestampLabel.textContent = `Yesterday at ${sentDate.toLocaleTimeString(undefined, {
				hour: `numeric`,
				minute: `2-digit`,
				hour12: true
			})}`
		} else {
			timestampLabel.textContent = sentDate.toLocaleString(undefined, {
				year: `numeric`,
				month: `numeric`,
				day: `numeric`,
				hour: `numeric`,
				minute: `2-digit`,
				hour12: true
			})
		}

		let nameLabel = document.createElement(`strong`)
		nameLabel.textContent = connectionsByNumber.get(Number(authorNumber))?.name ?? authorName // The author's current name, or the saved one if the server no longer knows them. textContent (never innerHTML) so it can never run as code.
		if (authorRole === `1`) nameLabel.classList.add(`admin`) // The role the author had when they sent this message.

		if (connectionsByNumber.has(Number(authorNumber))) { // Only authors the server still knows have a profile to open.
			nameLabel.classList.add(`clickable`)
			nameLabel.addEventListener(`click`, (event) => showProfileCard(event, connectionsByNumber.get(Number(authorNumber)))) // Looked up at click time, so the window starts with the newest details.
		}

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

		let heading = `${authorNumber}\t${authorRole}` // A new author or role starts a new group. A name change does not, because every message shows the current name.
		let isGrouped = authorNumber !== `0` && heading === previousHeading && Number(timestampSeconds) - previousSeconds <= 7 * 60 // Unknown authors are never grouped, because two people can share a name.

		previousHeading = heading
		previousSeconds = Number(timestampSeconds)

		if (isGrouped) {
			messageRow.classList.add(`grouped`)

			let hoverTimeLabel = document.createElement(`small`)
			hoverTimeLabel.className = `hover-time`
			hoverTimeLabel.textContent = new Date(Number(timestampSeconds) * 1000).toLocaleTimeString(undefined, {
				hour: `numeric`,
				minute: `2-digit`,
				hour12: true
			})

			messageRow.append(hoverTimeLabel, textLabel, buttons)
		} else {
			let avatar = document.createElement(`div`)
			avatar.className = `avatar`
			avatar.textContent = (Array.from(nameLabel.textContent)[0] ?? ``).toUpperCase() // Array.from keeps an emoji whole.
			if (authorNumber !== `0`) avatar.style.backgroundColor = `hsl(${Number(authorNumber) * 137 % 360} 45% 40%)` // Stepping 137 degrees round the colour wheel keeps neighbouring numbers far apart. Unknown authors stay grey.

			if (connectionsByNumber.has(Number(authorNumber))) {
				avatar.classList.add(`clickable`)
				avatar.addEventListener(`click`, (event) => showProfileCard(event, connectionsByNumber.get(Number(authorNumber))))
			}

			messageRow.append(avatar, nameLabel, timestampLabel, document.createElement(`br`), textLabel, buttons)
		}

		messageRow.dataset.key = JSON.stringify([
			line,
			isGrouped,
			isAdmin,
			timestampLabel.textContent,
			nameLabel.textContent,
			nameLabel.className
		])

		let previousRow = previousRows.get(messageRow.dataset.key)
		if (previousRow !== undefined) {
			nextRows.push(previousRow)
			continue
		}

		if (storedFileName !== ``) messageRow.append(createAttachment(storedFileName, originalFileName))

		nextRows.push(messageRow)
	}

	let keptRows = new Set(nextRows)
	for (let row of Array.from(chatLog.children)) {
		if (!keptRows.has(row)) row.remove()
	}
	nextRows.forEach((row, index) => {
		if (chatLog.children[index] !== row) chatLog.insertBefore(row, chatLog.children[index] ?? null)
	})

	if (wasAtBottom) chatLog.scrollTop = chatLog.scrollHeight
}

let readRoomId = (line) => line.split(`\t`)[8] || `1` // Messages from before rooms belong to the first one.

let findUnreadRooms = (messageLines) => {
	let storedText = localStorage.getItem(`room-read`)
	let lastReadIds = JSON.parse(storedText || `{}`)
	let unreadRoomIds = new Set()

	for (let line of messageLines) {
		let fields = line.split(`\t`)
		let messageId = Number(fields[0])
		let roomId = readRoomId(line)

		let isSeen = storedText === null || (roomId === currentRoomId && currentView === `chat` && document.visibilityState !== `hidden`) // On the first visit, existing history counts as read.
		if (isSeen) {
			lastReadIds[roomId] = Math.max(lastReadIds[roomId] || 0, messageId)
		} else if (messageId > (lastReadIds[roomId] || 0) && Number(fields[5]) !== myClientNumber) {
			unreadRoomIds.add(roomId)
		}
	}

	localStorage.setItem(`room-read`, JSON.stringify(lastReadIds))
	return unreadRoomIds
}

let selectRoom = (roomId) => {
	currentRoomId = roomId
	openRoomMenuId = ``
	localStorage.setItem(`current-room`, roomId)
	document.getElementById(`feed-scroll`).scrollTop = 0 // The list is bottom-anchored, so 0 is the newest message.
	showPanel(`center`) // On a phone, choosing a room closes the list.
	loadMessages()
}

let changeRooms = async (action, roomId, roomName) => {
	let response = await fetch(`/rooms`, {
		method: `POST`,
		body: `${clientId}\n${action}\n${roomId}\n${roomName}`
	})

	if (!response.ok) {
		alert(await response.text())
	} else if (action === `create`) {
		selectRoom(await response.text())
		return
	}

	loadMessages()
}

let createRoomAction = (label, runAction) => {
	let actionButton = document.createElement(`button`)
	actionButton.textContent = label
	actionButton.addEventListener(`click`, runAction)
	return actionButton
}

let drawRooms = (roomRecords, unreadRoomIds) => {
	let currentRoom = roomRecords.find((room) => room.id === currentRoomId)
	chatField.placeholder = `Message #${currentRoom.name}`
	addRoomButton.hidden = !isAdmin

	let roomListKey = JSON.stringify([
		roomRecords,
		Array.from(unreadRoomIds),
		currentRoomId,
		openRoomMenuId,
		isAdmin
	])
	if (roomListKey === lastRoomListKey) return
	lastRoomListKey = roomListKey

	roomList.replaceChildren()

	roomRecords.forEach((room, index) => {
		let roomRow = document.createElement(`div`)
		roomRow.className = `room`
		if (room.id === currentRoomId) roomRow.classList.add(`current`)
		if (unreadRoomIds.has(room.id)) roomRow.classList.add(`unread`)

		let nameButton = createRoomAction(`# ${room.name}`, () => selectRoom(room.id))
		nameButton.className = `room-name`
		roomRow.append(nameButton)
		roomList.append(roomRow)

		if (!isAdmin) return

		let menuButton = createRoomAction(`\u22ef`, () => {
			openRoomMenuId = openRoomMenuId === room.id ? `` : room.id
			loadMessages()
		})
		menuButton.className = `room-menu-button`
		roomRow.append(menuButton)

		if (openRoomMenuId !== room.id) return

		let menu = document.createElement(`div`)
		menu.className = `room-menu`

		menu.append(createRoomAction(`Rename`, () => {
			let newName = prompt(`New room name`, room.name)?.trim()
			if (newName) changeRooms(`rename`, room.id, newName)
		}))
		if (index > 0) menu.append(createRoomAction(`Move up`, () => changeRooms(`up`, room.id, ``)))
		if (index < roomRecords.length - 1) menu.append(createRoomAction(`Move down`, () => changeRooms(`down`, room.id, ``)))
		if (roomRecords.length > 1) {
			menu.append(createRoomAction(`Delete`, () => {
				if (confirm(`Delete #${room.name} and all of its messages and files?`)) changeRooms(`delete`, room.id, ``)
			}))
		}

		roomList.append(menu)
	})
}

addRoomButton.addEventListener(`click`, () => {
	let roomName = prompt(`New room name`)?.trim()
	if (roomName) changeRooms(`create`, 0, roomName)
})

let createVideo = (address) => {
	let video = document.createElement(`video`)
	video.controls = true
	video.playsInline = true // Otherwise an iPhone jumps to full screen on play.
	video.preload = `metadata`
	video.muted = localStorage.getItem(`video-muted`) === `true` // Sound is on unless this browser muted a video before.
	video.src = `${address}#t=0.001` // Asks for the first frame, so the player is not blank before it is played.

	video.addEventListener(`volumechange`, () => {
		localStorage.setItem(`video-muted`, String(video.muted))

		for (let element of mediaElements.values()) {
			if (element.tagName === `VIDEO`) element.muted = video.muted // The other videos follow the newest choice.
		}
	})

	return video
}

let createAttachment = (storedFileName, originalFileName) => {
	let attachment = document.createElement(`div`)
	attachment.className = `attachment`

	let address = `/files/${storedFileName}`
	let isImage = /\.(png|jpe?g|gif|webp|svg)$/.test(storedFileName) // An SVG shown through an image element cannot run scripts.
	let isVideo = /\.(mp4|m4v|webm|mov)$/.test(storedFileName)

	if (isVideo) {
		let video = mediaElements.get(storedFileName) ?? createVideo(address)
		mediaElements.set(storedFileName, video)
		attachment.append(video)
	}

	if (isImage) {
		let imageLink = document.createElement(`a`)
		imageLink.href = address
		imageLink.target = `_blank`

		let image = mediaElements.get(storedFileName)
		if (image === undefined) {
			image = document.createElement(`img`)
			image.src = address
			image.alt = originalFileName
			mediaElements.set(storedFileName, image)
		}

		imageLink.append(image)
		attachment.append(imageLink)
	}

	let downloadLink = document.createElement(`a`)
	downloadLink.className = `download`
	downloadLink.href = address
	downloadLink.download = originalFileName // Saves under the name it was uploaded with.
	downloadLink.textContent = `\u2193 Download ${originalFileName}`
	attachment.append(downloadLink)

	return attachment
}

let showPendingFile = (file) => {
	pendingFile = file
	pendingFileButton.hidden = file === null
	pendingFileButton.textContent = file === null ? `` : `${file.name} \u2715`
	updateSendButton()
}

let chooseFile = (file) => {
	if (!file || isUploading) return

	if (file.size === 0 || file.size > maximumUploadBytes) {
		alert(file.size === 0 ? `That file is empty.` : `Files must be 10 MB or smaller.`)
		return
	}

	showPendingFile(file)
	chatField.focus()
}

let uploadPendingFile = async (messageText) => {
	isUploading = true
	pendingFileButton.textContent = `Uploading\u2026`

	let query = `client=${clientId}&room=${currentRoomId}&name=${encodeURIComponent(pendingFile.name)}&text=${encodeURIComponent(messageText)}`
	let response = null
	try {
		response = await fetch(`/upload?${query}`, {
			method: `POST`,
			body: pendingFile
		})
	} catch (error) {
		response = null // The connection dropped. The file stays attached so it can be sent again.
	}
	isUploading = false

	if (response && response.ok) {
		chatField.value = ``
		showPendingFile(null)
	} else {
		showPendingFile(pendingFile)
		alert(`The file could not be sent.`)
	}
	loadMessages()
}

let sendMessage = async () => {
	let messageText = chatField.value.trim()

	if (isUploading) return
	if (pendingFile !== null) return uploadPendingFile(messageText)
	if (messageText === ``) return

	let response = await fetch(`/send`, {
		method: `POST`,
		body: `${clientId}\n${currentRoomId}\n${messageText}` // The server splits this at the first two line breaks into client id, room and message, then looks up your name itself.
	})

	if (response.ok) chatField.value = ``
	updateSendButton() // The field is empty again, so the button goes away.
	loadMessages()
}

attachButton.addEventListener(`click`, () => fileInput.click())

fileInput.addEventListener(`change`, () => {
	chooseFile(fileInput.files[0])
	fileInput.value = `` // So the same file can be picked again.
})

pendingFileButton.addEventListener(`click`, () => {
	if (!isUploading) showPendingFile(null)
})

window.addEventListener(`dragover`, (event) => event.preventDefault())

window.addEventListener(`drop`, (event) => {
	event.preventDefault() // Otherwise the browser leaves the chat to open the dropped file.
	chooseFile(event.dataTransfer.files[0])
})

chatField.addEventListener(`paste`, (event) => {
	let file = event.clipboardData.files[0]
	if (!file) return
	event.preventDefault()
	chooseFile(file)
})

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

let updateSendButton = () => {
	sendButton.hidden = chatField.value.trim() === `` && pendingFile === null // The button only appears once there is something to send.
}

chatField.addEventListener(`input`, updateSendButton)

sendButton.addEventListener(`mousedown`, (event) => {
	event.preventDefault() // Stops the press from pulling the cursor out of the message field.
})

sendButton.addEventListener(`click`, () => {
	sendMessage()
	chatField.focus() // Done straight away inside the tap, which is the only moment iOS allows it, so the keyboard stays up for the next message.
})

updateSendButton() // A browser may restore text into the field on reload, and then the button has to show.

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

let loadNameHistory = async (targetNumber = 0, currentLabel = `Now`) => {
	let response = await fetch(`/names`, {
		method: `POST`,
		body: targetNumber === 0 ? clientId : `${clientId}\n${targetNumber}` // Your own list needs only your id. Someone else's is asked for by their client number.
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
		entryDate.textContent = position === 0 ? currentLabel : formatDate(entry.endedSeconds) // The newest entry is the name in use, so it was last used right now (or when that person was last seen). Older ones show the day they were replaced.

		nameEntry.append(entryName, entryDate)
		nameHistory.append(nameEntry)
	}
}

let openProfile = () => {
	profileModal.classList.remove(`read-only`) // Your own window has the rename box.
	modalBackdrop.classList.add(`open`)
	nameInput.value = ``
	nameInput.classList.remove(`invalid`)
	nameInput.focus()
	loadNameHistory()
}

let closeProfile = () => {
	modalBackdrop.classList.remove(`open`)
}

let openNameHistory = () => {
	let targetNumber = openCardNumber
	let currentLabel = cardLastSeenText === `now` ? `Now` : cardLastSeenText // An offline person's current name was last used when they were last seen.

	closeProfileCard() // The profile window would otherwise stay on top of the dark backdrop.

	profileModal.classList.add(`read-only`) // The same window as renaming but without the box, because nobody can rename someone else.
	modalBackdrop.classList.add(`open`)
	loadNameHistory(targetNumber, currentLabel)
}

let renderProfileCard = (connection) => {
	cardName.textContent = connection.name // textContent (never innerHTML) so a name can never run as code.
	cardName.classList.toggle(`admin`, connection.isAdmin)
	cardNumber.textContent = `#${connection.number}` // Shown in grey after the name, the way Discord shows a tag.
	cardRole.textContent = connection.isAdmin ? `Administrator` : `Client`

	cardLastSeenText = connection.isOnline ? `now` : formatIdleTime(connection.idleSeconds)

	let details = [
		{
			label: `First connected`,
			value: formatDate(connection.firstSeenSeconds)
		},
		{
			label: `Last seen`,
			value: cardLastSeenText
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

		let [connectionName, isOnlineFlag, isYouFlag, lastSeenSeconds, changesLeft, role, clientNumber, firstSeenSeconds, idleSeconds] = line.split(`\t`)

		connections.push({
			name: connectionName,
			isOnline: isOnlineFlag === `1`,
			isYou: isYouFlag === `1`,
			lastSeenSeconds: Number(lastSeenSeconds),
			changesLeft: Number(changesLeft),
			isAdmin: role === `1`,
			number: Number(clientNumber),
			firstSeenSeconds: Number(firstSeenSeconds),
			idleSeconds: Number(idleSeconds)
		})
	}

	connections.sort((first, second) => first.name.localeCompare(second.name, undefined, {
		numeric: true
	})) // Every group is sorted by name alone, with digits compared as numbers so anon2 comes before anon10, and never by last seen because that would reshuffle the rows on every heartbeat.

	connectionsByNumber = new Map(connections.map((connection) => [connection.number, connection]))
	myClientNumber = connections.find((connection) => connection.isYou)?.number ?? 0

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
				menuButton.hidden = !isAdmin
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

cardName.addEventListener(`click`, openNameHistory) // Clicking the name in a profile window shows that person's names, read only.

let linkCodeLabel = document.getElementById(`link-code`)
let linkInput = document.getElementById(`link-input`)
let signOutButton = document.getElementById(`signout-button`)
let linkStatus = document.getElementById(`link-status`)

let showLinkCode = async () => {
	if (!modalBackdrop.classList.contains(`open`)) return // Only ask while your window is on screen, so a code only exists when you are looking for one.

	let response = await fetch(`/linkcode`, {
		method: `POST`,
		body: clientId
	})

	if (response.ok) linkCodeLabel.textContent = `Link code ${await response.text()} \u00b7 changes every 2 minutes`
}

setInterval(showLinkCode, 5000) // Keeps the code on screen current.

linkInput.addEventListener(`input`, async () => { // Acts on the sixth digit, because the iPhone number pad has no Enter key.
	let code = linkInput.value.trim()

	if (!/^\d{6}$/.test(code)) return

	linkInput.value = ``

	if (!confirm(`Join the account that made this code? This device's current name and history will be given up.`)) return

	let response = await fetch(`/link`, {
		method: `POST`,
		body: `${clientId}\n${code}`
	})

	linkStatus.textContent = await response.text()

	await refreshConnections() // Pick up the joined account's name and role.
	loadNameHistory()
})

signOutButton.addEventListener(`click`, async () => {
	if (!confirm(`Sign out every other device from this account?`)) return

	let response = await fetch(`/signout`, {
		method: `POST`,
		body: clientId
	})

	linkStatus.textContent = await response.text()
})

profileName.addEventListener(`click`, () => { // Each time your window opens, the old code and message are cleared.
	linkInput.value = ``
	linkStatus.textContent = ``
	linkCodeLabel.textContent = ``
	showLinkCode()
})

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

let content = document.getElementById(`content`)
let rooms = document.getElementById(`rooms`)
let connectionsPanel = document.getElementById(`connections`)
let scrim = document.getElementById(`scrim`)

let panelState = `center` // What a phone is showing on top of the chat: `left` (rooms), `right` (connections) or `center` (neither, just the chat).
let dragPointerId = null // The finger (or mouse button) being followed, or null while nothing is being dragged.
let dragMode = `` // Empty until the direction of the drag is known, then `horizontal` (this code moves the panels) or `vertical` (the browser scrolls the chat).
let dragStartX = 0
let dragStartY = 0
let dragLastX = 0
let dragLastTime = 0
let dragVelocity = 0 // Pixels per millisecond at the latest movement, positive when moving right.
let dragPosition = 0 // Where the drag has taken the panels. 0 is both closed, the panel width is the left panel fully open and minus the panel width is the right panel fully open.
let didDrag = false // True once a drag has moved the panels, so the click that follows the release can be thrown away.

let isPhoneLayout = () => window.matchMedia(`(max-width: 768px)`).matches // Must use the same width as the @media rule in the stylesheet.

let getRestingPosition = (state) => {
	if (state === `left`) return rooms.offsetWidth
	if (state === `right`) return -rooms.offsetWidth // Both side panels are the same width.

	return 0
}

let renderPosition = (position) => {
	let panelWidth = rooms.offsetWidth

	rooms.style.transform = `translateX(${-panelWidth + Math.max(position, 0)}px)` // Closed, the left panel sits one panel width off the left edge, and dragging right pulls it in.
	connectionsPanel.style.transform = `translateX(${panelWidth + Math.min(position, 0)}px)` // The right panel is the mirror image of that.
	scrim.style.opacity = `${(Math.abs(position) / panelWidth) * .5}` // The chat darkens as either panel comes in.
}

let showPanel = (state) => {
	panelState = state
	content.classList.toggle(`show-left`, state === `left`)
	content.classList.toggle(`show-right`, state === `right`)
	content.classList.remove(`dragging`) // Switches the animation back on.

	rooms.style.transform = `` // Handing the panels back to the stylesheet is what makes them slide to their resting place.
	connectionsPanel.style.transform = ``
	scrim.style.opacity = ``
}

let startDrag = (event) => {
	if (!isPhoneLayout() || dragPointerId !== null) return // Not a phone, or a second finger.
	if (event.pointerType === `mouse` && event.button !== 0) return
	if (event.target.tagName === `INPUT` || event.target.tagName === `VIDEO`) return // Dragging inside a text box selects text, and on a video it moves through it.

	dragPointerId = event.pointerId
	dragMode = ``
	dragStartX = event.clientX
	dragStartY = event.clientY
	dragLastX = event.clientX
	dragLastTime = event.timeStamp
	dragVelocity = 0
	dragPosition = getRestingPosition(panelState)
	didDrag = false
}

let moveDrag = (event) => {
	if (event.pointerId !== dragPointerId) return

	let deltaX = event.clientX - dragStartX
	let deltaY = event.clientY - dragStartY

	if (dragMode === ``) {
		if (Math.hypot(deltaX, deltaY) < 10) return // Too small to tell which way the finger is going, and small enough to still be a tap.

		dragMode = Math.abs(deltaX) > Math.abs(deltaY) ? `horizontal` : `vertical`

		if (dragMode === `horizontal`) {
			didDrag = true
			content.classList.add(`dragging`) // Switches the animation off so the panels follow the finger exactly.
			content.setPointerCapture(event.pointerId) // Keeps the movements coming even when the finger leaves the element it started on.
		}
	}

	if (dragMode !== `horizontal`) return // A vertical drag is the browser's business, it scrolls the chat or the list.

	let panelWidth = rooms.offsetWidth

	dragPosition = Math.max(-panelWidth, Math.min(panelWidth, getRestingPosition(panelState) + deltaX)) // Never drag further than a side panel fully open, and only one side panel can be open at a time.

	let elapsed = event.timeStamp - dragLastTime
	if (elapsed > 0) dragVelocity = (event.clientX - dragLastX) / elapsed
	dragLastX = event.clientX
	dragLastTime = event.timeStamp

	renderPosition(dragPosition)
}

let endDrag = (event) => {
	if (event.pointerId !== dragPointerId) return

	dragPointerId = null

	if (dragMode !== `horizontal`) return

	let panelWidth = rooms.offsetWidth
	let flickDistance = Math.max(-panelWidth / 2, Math.min(panelWidth / 2, dragVelocity * 150)) // Carries a quick flick a little further than the finger went so a short fast swipe still opens a panel, but never far enough to jump from one side panel to the other.
	let projectedPosition = dragPosition + flickDistance

	let positions = [
		{
			state: `left`,
			position: panelWidth
		},
		{
			state: `center`,
			position: 0
		},
		{
			state: `right`,
			position: -panelWidth
		}
	]

	positions.sort((first, second) => Math.abs(projectedPosition - first.position) - Math.abs(projectedPosition - second.position))

	showPanel(positions[0].state) // Settle on whichever of the three resting positions is nearest.
}

content.addEventListener(`pointerdown`, startDrag)
content.addEventListener(`pointermove`, moveDrag)
content.addEventListener(`pointerup`, endDrag)
content.addEventListener(`pointercancel`, endDrag)

content.addEventListener(`click`, (event) => {
	if (!didDrag) return

	didDrag = false
	event.preventDefault()
	event.stopPropagation() // The release of a drag must not also count as a tap on whatever is underneath.
}, true)

scrim.addEventListener(`click`, () => {
	showPanel(`center`) // A tap on the darkened chat slides the open panel away. The scrim only catches taps while a panel is open.
})

window.addEventListener(`resize`, () => {
	if (!isPhoneLayout()) showPanel(`center`) // On a wide screen both side panels are always visible, so forget which one was open.
})

loadMessages()
refreshConnections() // Register as connected straight away instead of waiting for the first interval.
setInterval(loadMessages, 3000) // Re-fetch the history every 3 seconds so other people's messages appear.
setInterval(refreshConnections, 3000) // Send a heartbeat and refresh the connections list every 3 seconds. The server shows anyone silent for 10 seconds as offline.
let menuButton = document.getElementById(`menu-button`)
let menuView = document.getElementById(`menu-view`)
let storageView = document.getElementById(`storage-view`)
let readTokenField = document.getElementById(`read-token`)
let writeTokenField = document.getElementById(`write-token`)
let trafficGraph = document.getElementById(`traffic-graph`)
let keyList = document.getElementById(`key-list`)
let stateViewer = document.getElementById(`state-viewer`)
let lastKeyListText = ``

let showView = (viewName) => {
	currentView = viewName
	content.hidden = viewName !== `chat`
	menuView.hidden = viewName !== `menu`
	storageView.hidden = viewName !== `storage`
	stateViewer.hidden = true
	if (viewName === `storage`) refreshStorage()
	if (viewName === `chat`) loadMessages()
}

let requestStorage = (action, argument) => fetch(`/storage`, {
	method: `POST`,
	body: `${clientId}\n${action}\n${argument}` // The server checks that this client is an admin every time.
})

let formatBytes = (byteCount) => {
	if (byteCount < 1024) return `${byteCount} B`
	if (byteCount < 1048576) return `${(byteCount / 1024).toFixed(1)} KB`
	return `${(byteCount / 1048576).toFixed(2)} MB`
}

let drawTraffic = (entries) => {
	let recentEntries = entries.slice(-60)
	let largestBytes = Math.max(1, ...recentEntries.map((entry) => entry.bytes))

	trafficGraph.replaceChildren(...recentEntries.map((entry) => {
		let bar = document.createElement(`div`)
		bar.className = entry.status !== 200 ? `failed` : entry.direction === `IN` ? `inbound` : `outbound`
		bar.style.height = `${Math.max(4, entry.bytes / largestBytes * 100)}%`
		bar.title = `${new Date(entry.timeSeconds * 1000).toLocaleTimeString()} ${entry.key} ${entry.direction} ${entry.status} ${formatBytes(entry.bytes)}`
		return bar
	}))
}

let createKeyButton = (label, runAction) => {
	let keyButton = document.createElement(`button`)
	keyButton.textContent = label
	keyButton.addEventListener(`click`, runAction)
	return keyButton
}

let viewState = async (keyName) => {
	let response = await requestStorage(`view`, keyName)
	let text = await response.text()

	try {
		text = JSON.stringify(JSON.parse(text), null, 2)
	} catch (error) {
		// Shown exactly as stored.
	}

	stateViewer.textContent = text.slice(0, 200000)
	stateViewer.hidden = false
}

let deleteState = async (keyName) => {
	if (!confirm(`Delete the stored data for ${keyName}? This cannot be undone.`)) return

	await requestStorage(`delete`, keyName)
	stateViewer.hidden = true
	refreshStorage()
}

let drawKeys = (keyRecords) => {
	let keyListText = JSON.stringify(keyRecords)
	if (keyListText === lastKeyListText) return // Rebuilding every poll would swallow clicks.
	lastKeyListText = keyListText

	keyList.replaceChildren(...keyRecords.map((record) => {
		let keyRow = document.createElement(`div`)
		keyRow.className = `key-row`

		let nameLabel = document.createElement(`strong`)
		nameLabel.textContent = record.key

		let detailLabel = document.createElement(`small`)
		let updatedText = record.modifiedSeconds ? new Date(record.modifiedSeconds * 1000).toLocaleString() : `not stored`
		detailLabel.textContent = `${formatBytes(record.storedBytes)} \u00b7 ${updatedText} \u00b7 ${formatBytes(record.bytesIn)} in, ${formatBytes(record.bytesOut)} out`

		keyRow.append(nameLabel, detailLabel, createKeyButton(`View`, () => viewState(record.key)), createKeyButton(`Delete`, () => deleteState(record.key)))
		return keyRow
	}))

	if (keyRecords.length === 0) keyList.textContent = `Nothing stored yet.`
}

let refreshStorage = async () => {
	let response = await requestStorage(`stats`, ``)
	if (!response.ok) return

	let entries = []
	let keyRecords = []

	for (let line of (await response.text()).split(`\n`)) {
		let fields = line.split(`\t`)

		if (fields[0] === `T`) {
			if (readTokenField.value !== fields[1]) readTokenField.value = fields[1] // Only when changed, so a selection is not lost.
			if (writeTokenField.value !== fields[2]) writeTokenField.value = fields[2]
		} else if (fields[0] === `C`) {
			document.getElementById(`storage-totals`).textContent = `${fields[1]} requests \u00b7 ${formatBytes(Number(fields[2]))} received \u00b7 ${formatBytes(Number(fields[3]))} sent, since the server started`
		} else if (fields[0] === `K`) {
			keyRecords.push({
				key: fields[1],
				storedBytes: Number(fields[2]),
				modifiedSeconds: Number(fields[3]),
				bytesIn: Number(fields[4]),
				bytesOut: Number(fields[5])
			})
		} else if (fields[0] === `L`) {
			entries.push({
				timeSeconds: Number(fields[2]),
				key: fields[3],
				direction: fields[4],
				status: Number(fields[5]),
				bytes: Number(fields[6])
			})
		}
	}

	drawTraffic(entries)
	drawKeys(keyRecords)
}

let cycleToken = async (tokenName) => {
	if (!confirm(`Replace the ${tokenName} token? Websites using the old one stop working until you give them the new one.`)) return

	await requestStorage(`cycle`, tokenName)
	refreshStorage()
}

menuButton.addEventListener(`click`, () => showView(`menu`))
document.getElementById(`open-chat-button`).addEventListener(`click`, () => showView(`chat`))
document.getElementById(`open-storage-button`).addEventListener(`click`, () => showView(`storage`))
document.getElementById(`cycle-read-button`).addEventListener(`click`, () => cycleToken(`read`))
document.getElementById(`cycle-write-button`).addEventListener(`click`, () => cycleToken(`write`))
readTokenField.addEventListener(`focus`, () => readTokenField.select())
writeTokenField.addEventListener(`focus`, () => writeTokenField.select())
document.getElementById(`storage-address`).textContent = `Sync address: ${location.origin}/sync?key=NAME, with the token in the X-Auth-Token header.`

setInterval(() => {
	if (currentView === `storage`) refreshStorage()
}, 2000)
