--TEST--
Fhreads\Queue and Fhreads\Atomic given to a worker as a task: nothing but put() adds elements
--FILE--
<?php
/* Whether stack() accepts or refuses them does not matter here. */
function stack(Threaded $task): void {
    $w = new Worker;
    $w->start();
    try {
        $w->stack($task);
    } catch (Throwable $e) {
    }
    $w->shutdown();
}
$q = new Fhreads\Queue(2);
$q->put('a');
$q->put('b');
stack($q);
var_dump(count($q));
while (($x = $q->take(0)) !== null) echo get_debug_type($x), "\n";

$q = new Fhreads\Queue;
stack($q);
var_dump($q->take(0) === null);

$a = new Fhreads\Atomic(3);
stack($a);
var_dump(count($a), json_encode($a));
?>
--EXPECT--
int(2)
string
string
bool(true)
int(0)
string(11) "{"value":3}"
