# Compatibility and limits

## Differences to pthreads

| Topic | fhreads |
|---|---|
| `Threaded::extend()` | Throws a `RuntimeException` unless the class already fits. Classes are immutable today. Declare `extends Threaded` instead. |
| `private` / `protected` | Have their normal meaning. In v2 they controlled locks. |
| `foreach` | Iterates over the state at the start of the loop. |
| Lifetime | A shared object lives as long as it is stored anywhere, also after the end of the thread that created it. |
| `__destruct` | Runs exactly once, when the last reference in the process disappears. |
| `kill()` | Cooperative: the thread ends at the next safe point. `wait()`, `join()`, `Cond::wait()`, `sleep()` and `stream_select()` are interrupted; `Mutex::lock()`, waiting for `Threaded::lock()` and blocking reads from sockets are not. |
| `Mutex` / `Cond` | Invalid handles throw an exception, so does `Cond::destroy()` while somebody waits. |
| `Socket` of v3 | Not included. Use streams and ext/sockets. |

## Known limits

- A thread gets static class variables as copies, in the state they had when the class was transferred for the first time.
- `get_object_vars()` returns `private` and `protected` members of `Threaded` objects from outside, too.
- `ssl://` streams with active encryption cannot be passed to another thread. A listening `ssl://` socket can: every thread that
  gets it accepts encrypted connections.
- `pcntl_fork()`: only the calling thread exists in the child. What another thread had locked at the moment of the `fork()`
  (a `Threaded` object, an internal lock of OPcache or the JIT) stays locked there. It is best to fork before threads are started.
- On macOS `set_time_limit()` uses a timer for the whole process. Called in a thread it ends the main script, and already the start
  of a thread cancels the limit of the main script and a `pcntl_alarm()`.
- `start()` without `PTHREADS_INHERIT_FUNCTIONS` (also `PTHREADS_INHERIT_CLASSES` alone) transfers no functions. If `run()` then
  calls a function of the script that was already known at compile time, PHP crashes instead of reporting an error.
- `putenv()` is not thread-safe in PHP itself.
- PHP 8.6.1 with the tracing JIT leaks memory when a member changes between number and object. This also affects `__get()` of
  ordinary classes. For strings and arrays without objects fhreads works around the bug.
- PHP 8.6.1 with the tracing JIT sometimes forgets the value of a local variable that a loop changes, if an internal method throws
  an exception in the loop and the same function catches it. This affects `put()` as well as `SplQueue::dequeue()`.
- `gc_collect_cycles()` cleans up cycles between `Threaded` objects, with many candidates it happens on its own. Cycles through
  clones that share an array with `Threaded` objects can remain.
- Whoever meets a lock held for a short time, a thread or an empty queue, keeps checking for some microseconds before sleeping.
  That is much faster, but costs CPU time under constant contention.
- Every thread keeps the local copies of up to 16 larger strings and arrays that are read repeatedly, at most 16 MB together or one
  single larger array. This counts towards the `memory_limit`.
- If a variable still holds the task when `stack($task)` is called, the worker reliably keeps it for `Worker::collect()` only after
  `collect()` has been called once. With `stack(new Task)` it always does. That way a program written for v2, which does not know
  `collect()`, does not pile up finished tasks.
