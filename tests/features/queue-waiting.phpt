--TEST--
Fhreads\Queue: take() waits for an element, put() for room, close() wakes up both sides
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

class Taker extends Thread {
    public $result;
    public $time;
    public function __construct(public $queue, public $control, public $timeout = null) {}
    public function run() {
        sync_inc($this->control, 'started');
        $t = hrtime(true);
        $this->result = json_encode($this->queue->take($this->timeout));
        $this->time = hrtime(true) - $t;
    }
}
class Putter extends Taker {
    public function run() {
        sync_inc($this->control, 'started');
        try {
            $this->result = json_encode($this->queue->put('late', $this->timeout));
        } catch (RuntimeException $e) {
            $this->result = $e->getMessage();
        }
    }
}
function start(string $class, int $n, $queue, $timeout = null): array {
    $control = new Threaded;
    for ($i = 0; $i < $n; $i++) ($threads[] = new $class($queue, $control, $timeout))->start();
    sync_until($control, 'started', $n);
    usleep(20000); /* they are asleep now, most likely */
    return $threads;
}
function results(array $threads): string {
    foreach ($threads as $t) { $t->join(); $r[] = $t->result; }
    sort($r);
    return implode(' ', $r);
}

$q = new Fhreads\Queue(2);
$t = start('Taker', 1, $q);
$q->put(['x' => 1]);
echo 'element: ', results($t), "\n";

$t = start('Taker', 3, $q);
for ($i = 0; $i < 3; $i++) $q->put($i);
echo 'one each: ', results($t), "\n";

$t = start('Taker', 2, $q, 10_000_000);
$q->put(1); $q->put(2);
echo 'in time: ', results($t), ' ', $t[0]->time < 5e9 && $t[1]->time < 5e9 ? 'at once' : 'too late', "\n";

$t = start('Taker', 2, $q, 30_000);
echo 'too late: ', results($t), ' ', $t[0]->time >= 30e6 ? 'waited' : 'too early', "\n";

$t = start('Taker', 3, $q);
$q->put('one');
usleep(1000);
$q->close();
echo 'closed: ', results($t), "\n";

$q = new Fhreads\Queue(1);
$q->put('first');
$t = start('Putter', 2, $q);
var_dump($q->take(), $q->take(), $q->take());
echo 'room: ', results($t), "\n";

$q->put('first');
$t = start('Putter', 1, $q, 10_000);
echo 'no room: ', results($t), "\n";

$t = start('Putter', 3, $q);
$q->close();
echo 'closed: ', results($t), "\n";
var_dump($q->take(), $q->take());

/* a new limit applies at once */
$q = new Fhreads\Queue(1);
$q->put('first');
$t = start('Putter', 3, $q);
$q->__construct(3);
usleep(20000);
var_dump(count($q), $q->take());
echo 'limit: ', results($t), "\n";
?>
--EXPECT--
element: {"x":1}
one each: 0 1 2
in time: 1 2 at once
too late: null null waited
closed: "one" null null
string(5) "first"
string(4) "late"
string(4) "late"
room: true true
no room: false
closed: The queue is closed The queue is closed The queue is closed
string(5) "first"
NULL
int(3)
string(5) "first"
limit: true true true
