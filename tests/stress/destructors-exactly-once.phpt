--TEST--
Stress: every destructor runs exactly once although handles exist in many threads
--FILE--
<?php
class D extends Threaded {
    public $log;
    public $id;
    public function __construct($log, $id) {
        $this->log = $log;
        $this->id = $id;
    }
    public function __destruct() {
        $this->log[] = $this->id;
    }
}
class T extends Thread {
    public $slots;
    public $log;
    public $id;
    public function __construct($slots, $log, $id) {
        $this->slots = $slots;
        $this->log = $log;
        $this->id = $id;
    }
    public function run() {
        for ($i = 0; $i < 1000; $i++) {
            $slot = ($i * 7 + $this->id) % 10;
            $held = $this->slots[$slot] ?? null;
            $this->slots[$slot] = new D($this->log, $this->id * 1000 + $i);
        }
    }
}
$slots = new Threaded;
$log = new Threaded;
$threads = [];
for ($i = 0; $i < 12; $i++) {
    $threads[$i] = new T($slots, $log, $i);
    $threads[$i]->start();
}
foreach ($threads as $thread) $thread->join();
var_dump(count($log) + count($slots));
unset($slots, $threads, $thread);
$ids = iterator_to_array($log);
var_dump(count($ids), count(array_unique($ids)));
?>
--EXPECT--
int(12000)
int(12000)
int(12000)
