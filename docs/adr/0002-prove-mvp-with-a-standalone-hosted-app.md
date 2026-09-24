# Prove the MVP with a standalone hosted application

The MVP release gate is a command-line application built outside the compiler
checkout. It prints lines, reads and writes files, makes a timed outbound HTTPS
request, and uses async timers. The same application must pass on Windows x64
and Linux x64 under WSL. A collection of isolated library unit tests would not
prove that package installation, linking, resource cleanup, and event-loop use
work together for a new developer.
