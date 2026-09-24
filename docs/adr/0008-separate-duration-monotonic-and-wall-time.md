# Separate duration, monotonic, and wall time

The MVP includes checked `Duration` arithmetic, a monotonic `Instant` for
elapsed time and deadlines, a UTC wall-clock timestamp, and timers driven by
the application-owned reactor. Wall time can jump and therefore must not drive
timeouts. Calendar and time-zone rules are deferred because they carry data
and update-policy commitments unrelated to measuring or scheduling elapsed
time. Time conversion failures and overflow must remain explicit.
