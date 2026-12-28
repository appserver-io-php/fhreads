--TEST--
kill() interrupts put() and take() of Fhreads\Queue, which stays usable
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

class Sleeper extends Thread {
    public $result;
    public function __construct(public $queue, public $control, public $put) {}
    public function run() {
        sync_inc($this->control, 'started');
        $this->result = $this->put ? $this->queue->put('late') : $this->queue->take();
    }
}
foreach ([false, true] as $put) {
    $q = new Fhreads\Queue(1);
    if ($put) $q->put('first');
    foreach ([0, 20000] as $pause) {
        $control = new Threaded;
        $threads = [];
        for ($i = 0; $i < 3; $i++) ($threads[] = new Sleeper($q, $control, $put))->start();
        sync_until($control, 'started', 3);
        usleep($pause);
        $threads[0]->kill();
        $threads[1]->kill();
        $threads[0]->join();
        $threads[1]->join();
        /* the wake-up must reach the third */
        if ($put) var_dump($q->take()); else $q->put('for the third');
        $threads[2]->join();
        var_dump($threads[0]->isTerminated(), $threads[0]->result, $threads[1]->result, $threads[2]->result, count($q));
    }
}
?>
--EXPECT--
bool(true)
NULL
NULL
string(13) "for the third"
int(0)
bool(true)
NULL
NULL
string(13) "for the third"
int(0)
string(5) "first"
bool(true)
NULL
NULL
bool(true)
int(1)
string(4) "late"
bool(true)
NULL
NULL
bool(true)
int(1)
