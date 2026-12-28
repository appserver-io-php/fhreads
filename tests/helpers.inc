<?php
/* Shared by the tests. Both functions work on any Threaded object. */

/** Sets a member and wakes up everybody waiting for the object. */
function sync_set(Threaded $o, $key, $value = true): void
{
    $o->synchronized(function () use ($o, $key, $value) {
        $o[$key] = $value;
        $o->notify();
    });
}

/** Waits until the member is set (not null) and returns it. */
function sync_wait(Threaded $o, $key): mixed
{
    return $o->synchronized(function () use ($o, $key) {
        while (!isset($o[$key])) {
            $o->wait();
        }
        return $o[$key];
    });
}

/** Increments a member under the monitor and wakes up everybody waiting. */
function sync_inc(Threaded $o, $key): int
{
    return $o->synchronized(function () use ($o, $key) {
        $value = ($o[$key] ?? 0) + 1;
        $o[$key] = $value;
        $o->notify();
        return $value;
    });
}

/** Waits until a counter has reached at least $value. */
function sync_until(Threaded $o, $key, int $value): void
{
    $o->synchronized(function () use ($o, $key, $value) {
        while (($o[$key] ?? 0) < $value) {
            $o->wait();
        }
    });
}

/** Runs $f and reports the class of what it throws. */
function thrown(callable $f): string
{
    try {
        $f();
    } catch (Throwable $e) {
        return get_class($e);
    }
    return 'nothing';
}
