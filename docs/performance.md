# Performance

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

- fhreads keeps finished threads of the operating system and uses them again (`fhreads.thread_cache`), and the threads share the compiled
  code of the script. That is why starting one is so cheap.
- Several threads read the same array without copying it each time, see "local copies" in the [known limits](compatibility.md#known-limits).

## Measure it yourself

```sh
bench/rivals.sh        # builds parallel and Swoole to compare with
bench/run.sh           # everything, or some topics: bench/run.sh start jobs
```

Do that on a quiet machine. `bench/run.sh -h` lists the topics and settings.
