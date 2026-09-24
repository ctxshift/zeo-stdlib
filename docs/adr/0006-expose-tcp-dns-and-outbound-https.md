# Expose TCP, DNS, and outbound HTTPS

The MVP hosted package exposes TCP connections and DNS lookup alongside an
outbound HTTPS client. TLS is an implementation boundary of the HTTPS client
for this release, so callers get verified HTTPS without a prematurely fixed
general TLS API. The network operations use the application-owned reactor and
explicit resource cleanup. Offering only an HTTP helper would leave basic
socket use unavailable; exposing a general TLS framework now would expand the
public contract before its ownership and configuration model is established.
