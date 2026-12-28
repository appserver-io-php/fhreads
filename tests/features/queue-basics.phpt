--TEST--
Fhreads\Queue: order, limit, timeouts and close() in one thread
--FILE--
<?php
require __DIR__ . '/../helpers.inc';
use Fhreads\Queue;

$q = new Queue;
foreach ([1, 'two', 3.5, false, [4, 'k' => [5]], ''] as $v) var_dump($q->put($v));
var_dump(count($q));
foreach ($q as $v) echo json_encode($v), ' ';
echo "\n";
while (($v = $q->take(0)) !== null) echo json_encode($v), ' ';
echo "\n";

/* taken and added in turns, so that elements are in both parts */
$n = $m = 0;
for ($i = 0; $i < 1000; $i++) {
    for ($j = 0; $j < $i % 7; $j++) $q->put($n++);
    for ($j = 0; $j < $i % 5; $j++) if (($v = $q->take(0)) !== null && $v !== $m++) die('wrong order');
    if (count($q) !== $n - $m) die('wrong count');
    if ($i % 100 === 0 && iterator_to_array($q, false) !== ($m < $n ? range($m, $n - 1) : [])) die('wrong content');
}
$q->close();
while (($v = $q->take()) !== null) if ($v !== $m++) die('wrong order at the end');
var_dump($n === $m, count($q));

$q = new Queue(2);
var_dump($q->put(1), $q->put(2, 0), $q->put(3, 0));
$t = hrtime(true);
var_dump($q->put(3, 20000));
var_dump(hrtime(true) - $t >= 20e6);
var_dump($q->take(), $q->put(3), $q->put(4, 0), $q->take(), $q->take());
$t = hrtime(true);
var_dump($q->take(20000));
var_dump(hrtime(true) - $t >= 20e6, $q->take(0));

$q->put('left');
$q->close();
$q->close();
try { $q->put(1); } catch (RuntimeException $e) { echo $e->getMessage(), "\n"; }
var_dump($q->take(), $q->take(), $q->take(1000));

foreach ([
    fn() => new Queue(-1), fn() => $q->put(null), fn() => $q->put(1, -1), fn() => $q->take(-1), fn() => $q->put(),
] as $f) {
    try { $f(); } catch (Error $e) { echo get_class($e), ': ', $e->getMessage(), "\n"; }
}
/* the parent constructor does nothing, so without a call the queue is unbounded */
$q = Queue::from(function () {});
var_dump($q->put(1), $q->take());
?>
--EXPECT--
bool(true)
bool(true)
bool(true)
bool(true)
bool(true)
bool(true)
int(6)
1 "two" 3.5 false {"0":4,"k":[5]} "" 
1 "two" 3.5 false {"0":4,"k":[5]} "" 
bool(true)
int(0)
bool(true)
bool(true)
bool(false)
bool(false)
bool(true)
int(1)
bool(true)
bool(false)
int(2)
int(3)
NULL
bool(true)
NULL
The queue is closed
string(4) "left"
NULL
NULL
ValueError: Fhreads\Queue::__construct(): Argument #1 ($capacity) must be greater than or equal to 0
ValueError: Fhreads\Queue::put(): Argument #1 ($value) must not be null
ValueError: Fhreads\Queue::put(): Argument #2 ($timeout) must be null or greater than or equal to 0
ValueError: Fhreads\Queue::take(): Argument #1 ($timeout) must be null or greater than or equal to 0
ArgumentCountError: Fhreads\Queue::put() expects at least 1 argument, 0 given
bool(true)
int(1)
