<?php ob_start(); ?>

![fhreads: real threads for PHP, without a patch of the engine](docs/images/banner.svg)

![PHP 8.6 ZTS](https://img.shields.io/badge/PHP-8.6_ZTS-777BB4?logo=php&logoColor=white)
![Engine patches: none](https://img.shields.io/badge/engine_patches-none-1f883d)
![API: pthreads](https://img.shields.io/badge/API-pthreads-6a4ce2)
![Linux and macOS](https://img.shields.io/badge/runs_on-Linux_and_macOS-444)
[![PHP License](https://img.shields.io/badge/license-PHP_3.01-257de0)](LICENSE)

**fhreads** are **f**ast t**hreads**: real threads of the operating system, that run PHP code at the same time and work with the same objects.
A plain extension, with the API of krakjoe's pthreads and two shortcuts that pthreads never had.

[Try it](#try-it) · [This README paints a picture](#this-readme-paints-a-picture) · [Share objects](#share-objects) ·
[Queue and Atomic](#queue-and-atomic) · [Performance](#performance) · [Installation](#installation) · [Documentation](#documentation) ·
[Deutsch](README.de.md)

## Try it

```sh
docker build -t fhreads https://github.com/appserver-io-php/fhreads.git
docker run --rm -t fhreads
```

This runs the file you are reading. It paints the picture below twice, first with one thread and then with eight, and tells you what the
other seven were good for.

## This README paints a picture

![A terminal, in which eight threads paint the lines of a Mandelbrot set](docs/images/picture.svg)

With fhreads installed, `php README.md` does the same. All of the code is here:

```php
<?php
ob_end_clean(); // the text above

class Painter extends Thread
{
    public function __construct(private Fhreads\Queue $lines, private Threaded $picture) {}

    public function run(): void
    {
        while (($line = $this->lines->take()) !== null) {
            $text = '';
            for ($x = 0; $x < 100; $x++) {
                [$top, $bottom] = [$this->color($x, 2 * $line), $this->color($x, 2 * $line + 1)];
                $text .= "\e[38;5;$top;48;5;{$bottom}m▀";
            }
            $this->picture[$line] = "$text\e[0m\n";
        }
    }

    private function color(int $x, int $y): int
    {
        $a = $b = 0.0;
        for ($n = 0; $n < 10000; $n++) {
            [$a, $b] = [$a * $a - $b * $b + $x / 36 - 2.1, 2 * $a * $b + $y / 36 - 1];
            if ($a * $a + $b * $b > 4) {
                return [17, 18, 19, 20, 26, 32, 38, 44, 50, 86,
                    122, 158, 194, 230, 228, 222, 216, 210, 204, 198][$n % 20];
            }
        }
        return 16;
    }
}

foreach ([1, $argv[1] ?? 8] as $threads) {
    $start = hrtime(true);
    $lines = new Fhreads\Queue;
    $picture = new Threaded;
    $painters = [];
    for ($i = 0; $i < $threads; $i++) {
        $painters[$i] = new Painter($lines, $picture);
        $painters[$i]->start();
    }
    for ($line = 0; $line < 36; $line++) {
        $lines->put($line);
    }
    $lines->close(); // the painters finish what is left, and end
    foreach ($painters as $painter) {
        $painter->join();
    }
    $seconds[] = (hrtime(true) - $start) / 1e9;
    for ($line = 0; $line < 36; $line++) {
        echo $picture[$line];
    }
    printf("%d thread(s): %.2f seconds\n\n", $threads, end($seconds));
}
printf("%.1f times as fast\n", $seconds[0] / $seconds[1]);
exit;
?>
```

Nobody has divided the work. Whoever has finished a line takes the next one from the queue, so nobody waits for a slow neighbour.
A test runs this file, so it stays true: [`tests/features/readme.phpt`](tests/features/readme.phpt).

## Share objects

Extend `Threaded`, and all threads work with **the same object**. Everything else is copied, so nothing can change behind your back.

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

```mermaid
flowchart LR
    T1["thread 1"] --> O[("Threaded object<br/>exists once")]
    T2["thread 2"] --> O
    T3["thread n"] --> O
    O --> V["strings, arrays, numbers,<br/>ordinary objects: copies"]
```

Closures, enums and streams travel between threads too. The [guide](docs/guide.md#what-is-shared) says what happens to each kind of value.

## Queue and Atomic

pthreads has `synchronized()`, `wait()` and `notify()`. They are here, and they work. But most of the time you want one of these:

| | `Fhreads\Queue` | `Fhreads\Atomic` |
|---|---|---|
| What it is | hands values from thread to thread | a number that all threads can change |
| Methods | `put()`, `take()`, `close()` | `get()`, `set()`, `add()`, `compareAndSet()` |
| Instead of | a `Threaded` with `wait()` and `notify()` | `synchronized()` around `$n++` |
| How much faster | twice to seven times | about three times |

The counter from above needs no lock then:

```php
$counter = new Fhreads\Atomic;
$counter->add(); // from any thread
```

## Performance

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/images/start-dark.svg">
  <img alt="Start and join a thread, microseconds: fhreads 6.8, pmmpthread 121, parallel 139, Swoole 159" src="docs/images/start-light.svg">
</picture>

| | fhreads | with `Queue`/`Atomic` | pmmpthread | parallel | Swoole |
|---|---:|---:|---:|---:|---:|
| read a member | **9.7 ns** | | 34 ns | 28 ns | 19 ns |
| read an array of 100 elements, 8 threads | **549 M/s** | | 6.5 M/s | – | 2.7 M/s |
| start and join a thread | **6.8 µs** | | 121 µs | 139 µs | 159 µs |
| element from thread to thread | 307 ns | **41 ns** | 672 ns | 171 ns | 190 ns |
| jobs, 4 producers and 4 consumers | 1.3 M/s | **2.6 M/s** | 0.27 M/s | 0.41 M/s | 0.54 M/s |
| request and response between two threads | 0.64 µs | **0.39 µs** | 6.2 µs | 4.8 µs | 5.8 µs |
| shared counter, 1 thread | 14.7 M/s | 40 M/s | 5.9 M/s | 6.6 M/s | **48 M/s** |
| tasks for one worker | 1.6 M/s | | 0.14 M/s | 2.3 M/s | **2.9 M/s** |

Apple Silicon with 16 cores, OPcache without JIT, median of three runs. fhreads and parallel ran with PHP 8.6, pmmpthread and Swoole with
PHP 8.5, because they do not support 8.6 yet. In the last two rows others are faster, and that is in the table too.
[docs/performance.md](docs/performance.md) says how to measure it yourself.

## Installation

PHP 8.6 with thread safety (`--enable-zts`, or the Docker images `php:8.6-zts`), 64 bit, Linux or macOS.

```sh
git clone https://github.com/appserver-io-php/fhreads.git
cd fhreads
phpize
./configure --enable-fhreads
make
make install          # then add extension=fhreads to php.ini
```

If you use Composer, write `(require 'vendor/autoload.php')->register();` in `run()`. [Here is why](docs/guide.md#composer-in-threads).

## Good to know

- **Coming from pthreads?** `Threaded`, `Thread`, `Worker`, `Pool`, `Mutex`, `Cond`, `Volatile` and the constants `PTHREADS_*` are there.
  [Some details differ](docs/compatibility.md#differences-to-pthreads).
- **Coming from fhreads 0.2?** This is a new implementation. The functions `fhread_*` and the patches of PHP are gone.
- **`$object->n++` is not atomic.** Use `Atomic` or `synchronized()`.
- **`$object->list[] = 1` changes a copy** if `list` is an array, and PHP tells you with a notice.
- **Made for programs that keep running** on the command line: servers, workers, long computations. PHP-FPM is not tested.
- **[Known limits](docs/compatibility.md#known-limits)** are written down, including bugs of PHP 8.6.1 that we have met.

## Documentation

| | |
|---|---|
| [docs/guide.md](docs/guide.md) | What is shared, Composer, all methods of `Queue` and `Atomic`, settings |
| [docs/compatibility.md](docs/compatibility.md) | Differences to pthreads, known limits |
| [docs/performance.md](docs/performance.md) | Measurements |
| [README.de.md](README.de.md) | All of it in German |
| [tests/README.md](tests/README.md) | Where the tests come from |
| [CHANGELOG.md](CHANGELOG.md) | What is new |

<details>
<summary>For those who want to change fhreads</summary>

```sh
tools/dev.sh debug --all        # build and test: plain, OPcache, JIT
tools/linux/test.sh             # address and thread sanitizer in Docker
bench/rivals.sh                 # build parallel and Swoole to compare with
bench/run.sh                    # benchmarks, only meaningful on a quiet machine
```

The first line of this file hides everything above the picture from the terminal. GitHub does not show it.

</details>

## License

PHP License 3.01, see [LICENSE](LICENSE).
