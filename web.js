document.getElementById('sendBtn').addEventListener('click', async () => {
    const input = document.getElementById('msgInput');
    const status = document.getElementById('status');
    
    status.textContent = 'Sending...';
    const response = await fetch('/', {
        method: 'POST',
        body: input.value
    });
    
    const reply = await response.text();
    status.textContent = reply;
    input.value = '';
});
