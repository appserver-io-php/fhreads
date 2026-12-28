# fhreads – Fast Threads für PHP

Echte Betriebssystem-Threads für PHP, mit der API von krakjoes pthreads (v2, ergänzt um v3).
Reine Extension, kein Engine-Patch. ([English](README.md), mit einer README, die man ausführen kann)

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

## Voraussetzungen und Installation

PHP 8.6 mit Thread-Safety (`--enable-zts`), 64 Bit, macOS oder Linux.

```sh
phpize && ./configure --enable-fhreads && make && make install
echo 'extension=fhreads' >> php.ini
```

## Was wird geteilt?

**Geteilt werden Objekte, die `Threaded` erweitern** (auch `Thread`, `Worker`, `Volatile`). Alle Threads arbeiten auf demselben
Objekt. **Alles andere wird kopiert**, sobald es in einem solchen Objekt gespeichert oder an einen Thread übergeben wird:

| Wert | Verhalten |
|---|---|
| null, bool, int, float | Kopie |
| string, array | Kopie, beim Lesen lokal gecacht |
| `Threaded` und Ableitungen | dasselbe Objekt |
| normales Objekt | tiefe Kopie bei jedem Lesen; darin enthaltene `Threaded` bleiben geteilt. Kennt der lesende Thread die Klasse nicht, fragt er wie `unserialize()` zuerst seinen Autoloader und übernimmt sie sonst vom Erzeuger. |
| Closure | Code wird übertragen; ein normales `$this` als Kopie, falls die Closure es benutzt |
| Enum | derselbe Fall |
| Stream, `Socket` | duplizierter Deskriptor |
| nicht kopierbar (PDO, Generator …) | `RuntimeException` |

Globale Variablen erhält ein Thread nur auf Wunsch, als Kopie: `$thread->start(PTHREADS_INHERIT_ALL | PTHREADS_ALLOW_GLOBALS)`.
Liegt darin ein `Threaded`-Objekt, ist es in allen Threads dasselbe.

Folgen, die man kennen muss:

- `$this->list[] = 1` auf einem `array`-Member ändert nur eine Kopie, PHP meldet eine Notice. Entweder das Array lesen, ändern und
  zurückschreiben, oder ein `Threaded` als Liste benutzen.
- Einzelne Lese- und Schreibzugriffe sind atomar, `$this->n++` ist es nicht. Dafür gibt es `synchronized()`.
- Auf Bedingungen immer in einer Schleife innerhalb von `synchronized()` warten:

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

## Composer in Threads

Composer registriert seinen Autoloader nur einmal und merkt sich das in einer statischen Variablen. Die erhält der Thread mit,
die Registrierung aber nicht. Deshalb in `run()`:

```php
(require 'vendor/autoload.php')->register();
```

In pthreads v2 genügte `require`, weil Objekte in statischen Variablen dort im Thread `null` waren.

## Klassen

`Threaded` (Alias `Stackable`), `Volatile`, `Collectable`, `Thread`, `Worker`, `Pool`, `Mutex`, `Cond`
sowie die Konstanten `PTHREADS_*`.

## Schneller als mit `synchronized()`: `Fhreads\Queue` und `Fhreads\Atomic`

Zwei Klassen, die es in pthreads nicht gibt. Für ihren Zweck sind sie einfacher und mehrfach schneller als ein `Threaded` mit
`synchronized()`, `wait()` und `notify()`. Beide sind `final`, erweitern `Threaded` und werden deshalb wie jedes andere Objekt geteilt.

```php
class Consumer extends Thread {
    public function __construct(public Fhreads\Queue $queue, public Fhreads\Atomic $sum) {}
    public function run() {
        while (($job = $this->queue->take()) !== null) { // wartet; null: geschlossen und leer
            $this->sum->add($job['n']);
        }
    }
}
$queue = new Fhreads\Queue(100); // höchstens 100 Elemente, 0 = unbegrenzt
$sum = new Fhreads\Atomic;
$consumers = [];
for ($i = 0; $i < 4; $i++) {
    $consumers[$i] = new Consumer($queue, $sum);
    $consumers[$i]->start();
}
for ($n = 1; $n <= 1000; $n++) {
    $queue->put(['n' => $n]); // wartet, solange die Queue voll ist
}
$queue->close(); // was noch darin ist, wird abgearbeitet
foreach ($consumers as $consumer) {
    $consumer->join();
}
echo $sum->get(), "\n"; // 500500
```

| `Fhreads\Queue` | |
|---|---|
| `__construct(int $capacity = 0)` | 0 = unbegrenzt |
| `put(mixed $value, ?int $timeout = null): bool` | Hängt an und wartet, solange kein Platz ist. `false` nach Ablauf der Zeit, `RuntimeException`, wenn die Queue geschlossen ist oder währenddessen wird. `null` ist nicht erlaubt. |
| `take(?int $timeout = null): mixed` | Nimmt das erste Element und wartet, solange keines da ist. `null` nach Ablauf der Zeit oder wenn die Queue geschlossen und leer ist. |
| `close(): void` | Weckt alle Wartenden. |

Zeiten sind Mikrosekunden wie bei `wait()`, `null` = ohne Grenze, 0 = nicht warten.

```php
$id = new Fhreads\Atomic(41);
echo $id->add(), "\n"; // 42, der neue Wert
if ($id->compareAndSet(42, 100)) {
    echo $id->get(), "\n"; // 100
}
```

`Fhreads\Atomic` hat `get()`, `set(int)`, `add(int $by = 1)` und `compareAndSet(int $expected, int $new)`. Ein Überlauf beginnt von
vorn, statt ein `float` zu werden.

Zusammen mit den geerbten Methoden:

- Lesen geht wie immer: `count()`, `foreach`, `$queue[$key]`, `clone`, `var_dump()`. Die Schlüssel haben keine Bedeutung.
  Eine Kopie hat dieselben Elemente, dieselbe Grenze und ist geschlossen, wenn das Original es ist.
- Was den Inhalt sonst ändern oder sperren würde, wirft einen `Error`: Schreiben von Membern und Elementen, `unset()`, `shift()`,
  `pop()`, `chunk()`, `merge()`, `lock()`. Nur `$queue[0]++` und `$queue[0][] = 1` ändern wie bei jedem `ArrayAccess` lediglich
  eine Kopie, PHP meldet dazu eine Notice.
- `synchronized()`, `wait()` und `notify()` funktionieren, haben aber nichts mit `put()` und `take()` zu tun: Diese brauchen den
  Monitor nicht und wecken niemanden, der in `wait()` wartet.
- `kill()` unterbricht `put()` und `take()`. Hatte der Thread gerade ein Element genommen, ist es mit ihm verloren.

## Leistung

Apple Silicon mit 16 Kernen, OPcache ohne JIT, Median aus drei Läufen vom 28.12.2026. fhreads und parallel 1.2.16 unter PHP 8.6,
pmmpthread und Swoole 6.3.3 unter PHP 8.5, weil sie 8.6 noch nicht unterstützen.

| | fhreads | mit `Queue`/`Atomic` | pmmpthread | parallel | Swoole |
|---|---:|---:|---:|---:|---:|
| Member lesen | 9,7 ns | | 34 ns | 28 ns | 19 ns |
| Array mit 100 Elementen lesen, 8 Threads | 549 M/s | | 6,5 M/s | – | 2,7 M/s |
| Thread starten und beenden | 6,8 µs | | 121 µs | 139 µs | 159 µs |
| Element von Thread zu Thread | 307 ns | 41 ns | 672 ns | 171 ns | 190 ns |
| Aufträge, 4 Erzeuger und 4 Verbraucher | 1,3 M/s | 2,6 M/s | 0,27 M/s | 0,41 M/s | 0,54 M/s |
| Anfrage und Antwort zwischen zwei Threads | 0,64 µs | 0,39 µs | 6,2 µs | 4,8 µs | 5,8 µs |
| gemeinsamer Zähler, 1 Thread | 14,7 M/s | 40 M/s | 5,9 M/s | 6,6 M/s | 48 M/s |
| Aufgaben an einen Worker | 1,6 M/s | | 0,14 M/s | 2,3 M/s | 2,9 M/s |

Alle Messungen: `bench/run.sh`.

## Abweichungen von pthreads

| Thema | fhreads |
|---|---|
| `Threaded::extend()` | Wirft eine `RuntimeException`, wenn die Klasse nicht ohnehin schon passt. Klassen sind heute unveränderlich. Stattdessen `extends Threaded` deklarieren. |
| `private` / `protected` | Haben die normale PHP-Bedeutung. In v2 steuerten sie Sperren. |
| `foreach` | Läuft über den Stand beim Start der Schleife. |
| Lebensdauer | Ein geteiltes Objekt lebt, solange es irgendwo gespeichert ist, auch nach dem Ende des Threads, der es erzeugt hat. |
| `__destruct` | Läuft genau einmal, wenn die letzte Referenz im Prozess verschwindet. |
| `kill()` | Kooperativ: Der Thread endet am nächsten sicheren Punkt. `wait()`, `join()`, `Cond::wait()`, `sleep()` und `stream_select()` werden unterbrochen, `Mutex::lock()`, das Warten auf `Threaded::lock()` und blockierendes Lesen von Sockets nicht. |
| `Mutex` / `Cond` | Ungültige Handles werfen eine Exception, ebenso `Cond::destroy()`, solange jemand wartet. |
| `Socket` aus v3 | Nicht enthalten. Streams und ext/sockets benutzen. |

## Bekannte Grenzen

- Statische Klassenvariablen erhält ein Thread als Kopie, mit dem Stand, den sie beim ersten Übertragen der Klasse hatten.
- `get_object_vars()` liefert für `Threaded`-Objekte auch von außen `private` und `protected` Member.
- `ssl://`-Streams mit aktiver Verschlüsselung lassen sich nicht an einen anderen Thread übergeben. Ein lauschender `ssl://`-Socket schon: Jeder Thread, der ihn erhält, nimmt verschlüsselte Verbindungen an.
- `pcntl_fork()`: Im Kind existiert nur der aufrufende Thread. Was ein anderer Thread im Moment des `fork()` gesperrt hatte
  (ein `Threaded`-Objekt, eine interne Sperre von OPcache oder JIT), bleibt dort gesperrt. Am besten vor dem Start der Threads forken.
- `set_time_limit()` benutzt unter macOS einen Timer für den ganzen Prozess. In einem Thread aufgerufen beendet es das
  Hauptskript, und schon das Starten eines Threads hebt die Grenze des Hauptskripts und einen `pcntl_alarm()` auf.
- `start()` ohne `PTHREADS_INHERIT_FUNCTIONS` (auch `PTHREADS_INHERIT_CLASSES` allein) überträgt keine Funktionen. Ruft `run()`
  dann eine eigene Funktion auf, die beim Übersetzen schon bekannt war, stürzt PHP ab, statt einen Fehler zu melden.
- `putenv()` ist in PHP selbst nicht threadsicher.
- PHP 8.6.1 mit Tracing-JIT verliert Speicher, wenn ein Member zwischen Zahl und Objekt wechselt. Das betrifft auch `__get()`
  normaler Klassen. Für Strings und Arrays ohne Objekte umgeht fhreads den Fehler.
- PHP 8.6.1 mit Tracing-JIT vergisst manchmal den Wert einer lokalen Variablen, die eine Schleife ändert, wenn eine interne Methode
  in der Schleife eine Exception wirft und dieselbe Funktion sie fängt. Das betrifft `put()` ebenso wie `SplQueue::dequeue()`.
- Zyklen zwischen `Threaded`-Objekten räumt `gc_collect_cycles()` auf, bei vielen Kandidaten auch von selbst. Zyklen über Klone,
  die sich ein Array mit `Threaded`-Objekten teilen, können liegen bleiben.
- Wer auf ein kurz belegtes Lock, einen Thread oder eine leere Queue trifft, prüft erst einige Mikrosekunden lang weiter, bevor er
  schläft. Das ist viel schneller, kostet bei ständigem Streit aber CPU-Zeit.
- Jeder Thread merkt sich von bis zu 16 größeren, mehrfach gelesenen Strings und Arrays die lokale Kopie, zusammen höchstens
  16 MB oder ein einzelnes größeres Array. Das zählt zum `memory_limit`.
- Hält beim `stack($task)` noch eine Variable die Aufgabe, hebt der Worker sie erst dann sicher für `Worker::collect()` auf, wenn
  `collect()` schon einmal aufgerufen wurde. Bei `stack(new Task)` geschieht das immer. So sammelt ein Programm nach Art von v2,
  das `collect()` nicht kennt, keine erledigten Aufgaben an.

## Einstellungen

| ini | Standard | Bedeutung |
|---|---|---|
| `fhreads.thread_cache` | 32 | So viele beendete OS-Threads werden zur Wiederverwendung geparkt. |

## Entwicklung

```sh
tools/dev.sh debug --all        # bauen und testen: normal, OPcache, JIT
tools/linux/test.sh             # Address- und ThreadSanitizer in Docker
bench/rivals.sh                 # parallel und Swoole für den Vergleich bauen
bench/run.sh                    # Benchmarks, nur auf einem ruhigen Rechner aussagekräftig
```

Herkunft der Tests: `tests/README.md`.
