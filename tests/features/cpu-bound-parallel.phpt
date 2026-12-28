--TEST--
Threads really run at the same time
--FILE--
<?php
/* Every thread waits in a busy loop until all of them have arrived. */
class T extends Thread {
    public $shared;
    public $n;
    public function __construct($shared, $n) {
        $this->shared = $shared;
        $this->n = $n;
    }
    public function run() {
        $this->shared[$this->n] = true;
        while (count($this->shared) < 4);
    }
}
$shared = new Threaded;
$threads = [];
for ($i = 0; $i < 4; $i++) {
    $threads[$i] = new T($shared, $i);
    $threads[$i]->start();
}
foreach ($threads as $thread) $thread->join();
var_dump(count($shared));
?>
--EXPECT--
int(4)
