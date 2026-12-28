# fhreads – Fast Threads for PHP

Real threads of the operating system for PHP, with the API of krakjoe's pthreads (v2, with additions of v3).
A plain extension, no patch of the engine. ([Deutsch](README.de.md))

```php
class Counter extends Threaded {
    public int $n = 0;
}
class Job extends Thread {
    public function __construct(public Counter $counter) {}
    public function run() {
        for ($i = 0; $i < 1000; $i++) {
            $this->counter->synchronized(function () { $this->counter->n++; });
        }
    }
}
$counter = new Counter;
$jobs = [];
for ($i = 0; $i < 8; $i++) {
    $jobs[$i] = new Job($counter);
    $jobs[$i]->start();
}
foreach ($jobs as $job) {
    $job->join();
}
echo $counter->n, "\n"; // 8000
```

## Requirements and installation

PHP 8.6 with thread safety (`--enable-zts`), 64 bit, macOS or Linux.

```sh
phpize && ./configure --enable-fhreads && make && make install
echo 'extension=fhreads' >> php.ini
```

## What is shared?

**Objects that extend `Threaded` are shared** (also `Thread`, `Worker`, `Volatile`). All threads work with the same object.
**Everything else is copied** as soon as it is stored in such an object or passed to a thread:

| Value | Behaviour |
|---|---|
| null, bool, int, float | copy |
| string, array | copy, cached locally when read |
| `Threaded` and derived classes | the same object |
| ordinary object | deep copy with every read; `Threaded` objects in it stay shared. If the reading thread does not know the class, it asks its autoloader first, as `unserialize()` does, and takes the class of the creating thread otherwise. |
| Closure | the code is transferred; an ordinary `$this` as a copy, if the closure uses it |
| Enum | the same case |
| stream, `Socket` | duplicated descriptor |
| what cannot be copied (PDO, generators …) | `RuntimeException` |

A thread gets global variables only on request, as copies: `$thread->start(PTHREADS_INHERIT_ALL | PTHREADS_ALLOW_GLOBALS)`.
A `Threaded` object in one of them is the same in all threads.

What you have to know:

- `$this->list[] = 1` with a member of type `array` changes a copy only, PHP emits a notice. Read the array, change it and write it
  back, or use a `Threaded` as list.
- Single reads and writes are atomic, `$this->n++` is not. Use `synchronized()` for that.
- Always wait for a condition in a loop inside of `synchronized()`:

```php
class Mailbox extends Threaded {
    public $message;
}
$box = new Mailbox;
$sender = new class($box) extends Thread {
    public function __construct(public Mailbox $box) {}
    public function run() {
        $this->box->synchronized(function () {
            $this->box->message = 'hello';
            $this->box->notify();
        });
    }
};
$sender->start();
$box->synchronized(function () use ($box) {
    while ($box->message === null) {
        $box->wait();
    }
});
echo $box->message, "\n"; // hello
$sender->join();
```

## Composer in threads

Composer registers its autoloader only once and remembers that in a static variable. A thread inherits the variable, but not the
registration. So do this in `run()`:

```php
(require 'vendor/autoload.php')->register();
```

With pthreads v2 `require` was enough, because objects in static variables were `null` in a thread.

## Classes

`Threaded` (alias `Stackable`), `Volatile`, `Collectable`, `Thread`, `Worker`, `Pool`, `Mutex`, `Cond`
and the constants `PTHREADS_*`.

## Faster than `synchronized()`: `Fhreads\Queue` and `Fhreads\Atomic`

Two classes that pthreads does not have. For their purpose they are simpler and several times faster than a `Threaded` with
`synchronized()`, `wait()` and `notify()`. Both are `final`, extend `Threaded` and are therefore shared like any other object.

```php
class Consumer extends Thread {
    public function __construct(public Fhreads\Queue $queue, public Fhreads\Atomic $sum) {}
    public function run() {
        while (($job = $this->queue->take()) !== null) { // waits; null: closed and empty
            $this->sum->add($job['n']);
        }
    }
}
$queue = new Fhreads\Queue(100); // at most 100 elements, 0 = unlimited
$sum = new Fhreads\Atomic;
$consumers = [];
for ($i = 0; $i < 4; $i++) {
    $consumers[$i] = new Consumer($queue, $sum);
    $consumers[$i]->start();
}
for ($n = 1; $n <= 1000; $n++) {
    $queue->put(['n' => $n]); // waits as long as the queue is full
}
$queue->close(); // what is still in it gets processed
foreach ($consumers as $consumer) {
    $consumer->join();
}
echo $sum->get(), "\n"; // 500500
```

| `Fhreads\Queue` | |
|---|---|
| `__construct(int $capacity = 0)` | 0 = unlimited |
| `put(mixed $value, ?int $timeout = null): bool` | Appends and waits as long as there is no room. `false` after the timeout, `RuntimeException` if the queue is closed, also while waiting. `null` is not allowed. |
| `take(?int $timeout = null): mixed` | Takes the first element and waits as long as there is none. `null` after the timeout, or if the queue is closed and empty. |
| `close(): void` | Wakes everybody who waits. |

Times are microseconds as with `wait()`, `null` = no limit, 0 = do not wait.

```php
$id = new Fhreads\Atomic(41);
echo $id->add(), "\n"; // 42, the new value
if ($id->compareAndSet(42, 100)) {
    echo $id->get(), "\n"; // 100
}
```

`Fhreads\Atomic` has `get()`, `set(int)`, `add(int $by = 1)` and `compareAndSet(int $expected, int $new)`. An overflow wraps around
instead of becoming a `float`.

Together with the inherited methods:

- Reading works as always: `count()`, `foreach`, `$queue[$key]`, `clone`, `var_dump()`. The keys have no meaning.
  A copy has the same elements and the same limit, and is closed if the original is.
- What would change the content in another way, or lock it, throws an `Error`: writing members and elements, `unset()`, `shift()`,
  `pop()`, `chunk()`, `merge()`, `lock()`. Only `$queue[0]++` and `$queue[0][] = 1` change a mere copy, as with every
  `ArrayAccess`, and PHP emits a notice.
- `synchronized()`, `wait()` and `notify()` work, but have nothing to do with `put()` and `take()`: these do not need the monitor
  and wake nobody who waits in `wait()`.
- `kill()` interrupts `put()` and `take()`. An element the thread had just taken is lost with it.

## Performance

Apple Silicon with 16 cores, OPcache without JIT, median of three runs on 2026-12-28. fhreads and parallel 1.2.16 with PHP 8.6,
pmmpthread and Swoole 6.3.3 with PHP 8.5, because they do not support 8.6 yet.

| | fhreads | with `Queue`/`Atomic` | pmmpthread | parallel | Swoole |
|---|---:|---:|---:|---:|---:|
| read a member | 9.7 ns | | 34 ns | 28 ns | 19 ns |
| read an array of 100 elements, 8 threads | 549 M/s | | 6.5 M/s | – | 2.7 M/s |
| start and join a thread | 6.8 µs | | 121 µs | 139 µs | 159 µs |
| element from thread to thread | 307 ns | 41 ns | 672 ns | 171 ns | 190 ns |
| jobs, 4 producers and 4 consumers | 1.3 M/s | 2.6 M/s | 0.27 M/s | 0.41 M/s | 0.54 M/s |
| request and response between two threads | 0.64 µs | 0.39 µs | 6.2 µs | 4.8 µs | 5.8 µs |
| shared counter, 1 thread | 14.7 M/s | 40 M/s | 5.9 M/s | 6.6 M/s | 48 M/s |
| tasks for one worker | 1.6 M/s | | 0.14 M/s | 2.3 M/s | 2.9 M/s |

All measurements: `bench/run.sh`.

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

## Settings

| ini | Default | Meaning |
|---|---|---|
| `fhreads.thread_cache` | 32 | This many finished threads of the operating system are parked to be used again. |

## Development

```sh
tools/dev.sh debug --all        # build and test: plain, OPcache, JIT
tools/linux/test.sh             # address and thread sanitizer in Docker
bench/rivals.sh                 # build parallel and Swoole to compare with
bench/run.sh                    # benchmarks, only meaningful on a quiet machine
```

Origin of the tests: `tests/README.md`.
