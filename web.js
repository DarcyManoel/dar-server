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
let chatField = document.getElementById(`chat-field`)
let statusLine = document.getElementById(`status`)

nameInput.value = localStorage.getItem(`chat-name`) || `` // Pre-fill the saved display name so you don't retype it next time.

let loadMessages = async () => {
	let response = await fetch(`/messages`)
	let historyText = await response.text()

	let wasAtBottom = chatLog.scrollTop + chatLog.clientHeight >= chatLog.scrollHeight - 20 // Only jump to the newest message if the reader was already at the bottom, so polling never pulls them away from older messages.

	chatLog.replaceChildren() // Clear the old rows before redrawing the whole history.

	for (let line of historyText.split(/\r?\n/)) {
		if (line === ``) continue

		let [messageId, timestampSeconds, authorName, ...textParts] = line.split(`\t`)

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

		let textLabel = document.createElement(`span`)
		textLabel.textContent = textParts.join(`\t`)

		let buttons = document.createElement(`div`)
		buttons.className = `buttons-wrapper`

		if (tokenInput.value !== ``) { // Only show delete buttons when a token is typed in. The server still checks the token, this just hides buttons that could not work.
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
	let nameText = nameInput.value.trim()
	let messageText = chatField.value.trim()

	if (messageText === ``) return

	localStorage.setItem(`chat-name`, nameText)

	let response = await fetch(`/send`, {
		method: `POST`,
		body: `${nameText}\n${messageText}` // The server splits this at the first line break into name and message.
	})

	if (response.ok) {
		chatField.value = ``
		loadMessages() // Show the new message straight away instead of waiting for the next poll.
	}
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

loadMessages()
setInterval(loadMessages, 3000) // Re-fetch the history every 3 seconds so other people's messages appear.