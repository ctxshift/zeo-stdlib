# Offer an application-owned default reactor

The hosted library provides a recommended wakeable event loop for network I/O
and timers. The application creates and owns it, supplies operation and task
storage, and chooses when to drive it; there is no global scheduler or implicit
task heap allocation. Console and file operations may be synchronous in the
MVP. The default must honor Zeo's stable task frames and completion-before-
release cancellation rule. The platform mechanism and exact wake API remain
open until their buffer and cancellation lifetimes are proved on Windows and
Linux. This gives newcomers a working default without overriding the language
design's application-selected executor policy.
