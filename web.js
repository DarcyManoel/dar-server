const tokenInput = document.getElementById('tokenInput');
tokenInput.value = localStorage.getItem('adminToken') || ''; // Pre-fill saved token if entered previously.

document.getElementById('sendBtn').addEventListener('click', async () => {
	const input = document.getElementById('msgInput');
	const status = document.getElementById('status');
	localStorage.setItem('adminToken', tokenInput.value); // Save token in browser so you don't retype it next time.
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
