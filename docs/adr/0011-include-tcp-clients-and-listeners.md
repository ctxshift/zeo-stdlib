# Include TCP clients and listeners

The hosted networking API supports asynchronous outbound connect and
listener bind/accept, with explicitly owned sockets and cleanup. This lets
the MVP serve as the base for both a network client and a simple server.
An HTTP client alone would not satisfy the intended public networking layer;
server-side HTTP remains a separate decision from TCP listening.
