--TEST--
Stress: 2000 short threads
--FILE--
<?php
class T extends Thread {
    public $n;
    public $result;
    public function __construct($n) { $this->n = $n; }
    public function run() {
        $this->result = [$this->n, md5((string) $this->n)];
    }
}
$bad = 0;
for ($batch = 0; $batch < 125; $batch++) {
    $threads = [];
    for ($i = 0; $i < 16; $i++) {
        $threads[$i] = new T($batch * 16 + $i);
        $threads[$i]->start();
    }
    foreach ($threads as $i => $thread) {
        $n = $batch * 16 + $i;
        if (!$thread->join() || $thread->result !== [$n, md5((string) $n)]) $bad++;
    }
}
var_dump($bad);
?>
--EXPECT--
int(0)
