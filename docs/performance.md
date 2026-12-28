# Performance

Apple M3 Max with 16 cores, PHP 8.6.1 with OPcache and without JIT, median of five runs on 2026-12-28. Other programs were running, so take
the numbers as an order of magnitude. Differences of 10 % mean nothing.

## Computing

The same computation without shared data in several threads, compared with one run without threads:

| Threads | 1 | 2 | 4 | 8 |
|---|---:|---:|---:|---:|
| only arithmetic | 1.0 | 2.0 | 4.0 | 7.9 |
| strings, arrays, objects | 1.0 | 2.0 | 4.0 | 7.9 |

## Sharing

| | `Threaded` | `Queue` or `Atomic` | ordinary object, no threads |
|---|---:|---:|---:|
| read a member | 10 ns |  | 4.4 ns |
| write a member | 12 ns |  | 4.2 ns |
| read an element of an array in a member | 14 ns |  | 8.5 ns |
| shared counter, 1 thread | 10 M/s | 40 M/s |  |
| shared counter, 8 threads together | 4 M/s | 21 M/s |  |
| number from thread to thread | 290 ns | 46 ns |  |
| jobs of 1 KB, 4 producers and 4 consumers | 1.2 M/s | 2.7 M/s |  |
| request to another thread and answer | 0.7 µs | 0.4 µs |  |

- **Reading** hardly gets slower with more threads, because no lock is necessary, and because every thread keeps copies of larger strings and
  arrays that it reads repeatedly.
- **The shared counter** gets slower with more threads. That is not a flaw: all of them want to change the same number, and only one can. Let
  every thread count for itself, and add the results at the end.
- **`Threaded`** means `synchronized()`, `wait()` and `notify()` in the last five rows.
- **Request and answer** are that fast because a thread that waits keeps checking for some microseconds before it sleeps. That costs CPU time.

## Threads

| | |
|---|---:|
| start and join, a finished thread is used again | 7 µs |
| the same, and it inherits 500 classes of the script | 27 µs |
| start and join, a new thread of the operating system | 100 µs |

`fhreads.thread_cache` sets how many finished threads are kept, the default is 32.

## Compared with other extensions

There is no table for that here. pmmpthread, parallel and Swoole share data in other ways: Swoole and parallel have containers and channels
instead of objects, and with both you would start your threads once and feed them, instead of starting one per task. A table with one number
per extension would mostly compare how the benchmark was written. Besides, not all of them run with PHP 8.6 yet.

If you have to choose, measure what your program does. The programs in `bench/` run with all four and are a starting point.

## Measure it yourself

```sh
bench/run.sh -i fhreads,php       # or some topics: bench/run.sh -i fhreads,php start jobs
bench/rivals.sh                   # builds parallel and Swoole, bench/run.sh measures them then, too
```

Do that on a quiet machine. `bench/run.sh -h` lists the topics and settings.
