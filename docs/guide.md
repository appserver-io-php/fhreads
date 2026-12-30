# Guide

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

## Settings

| ini | Default | Meaning |
|---|---|---|
| `fhreads.thread_cache` | 32 | This many finished threads of the operating system are parked to be used again. On Linux with glibc, a parked thread that gets no work for a second returns the memory that finished threads have left behind to the system. With 0 nobody does that. |
