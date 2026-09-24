# Start timers with one-shot delays and deadlines

The MVP supplies cancellable one-shot sleep-for and sleep-until operations
driven by the application-owned reactor. Deadlines use monotonic time; a
wall-clock adjustment must not change an in-flight timeout. Repeating
intervals are deferred until missed-tick and drift behavior can be specified
without complicating the initial timer contract.
