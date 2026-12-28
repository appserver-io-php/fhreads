--TEST--
Stress: notifyOne() never loses a token
--FILE--
<?php
class Semaphore extends Threaded {
    public $tokens = 0;
    public function release() {
        $this->synchronized(function () {
            $this->tokens++;
            $this->notifyOne();
        });
    }
    public function acquire() {
        $this->synchronized(function () {
            while ($this->tokens === 0) $this->wait();
            $this->tokens--;
        });
    }
}
class T extends Thread {
    public $in;
    public $out;
    public function __construct($in, $out) {
        $this->in = $in;
        $this->out = $out;
    }
    public function run() {
        for ($i = 0; $i < 2000; $i++) {
            $this->in->acquire();
            $this->out->release();
        }
    }
}
/* a ring of threads that pass on 5 tokens */
$semaphores = [];
for ($i = 0; $i < 8; $i++) $semaphores[$i] = new Semaphore;
$threads = [];
for ($i = 0; $i < 8; $i++) {
    $threads[$i] = new T($semaphores[$i], $semaphores[($i + 1) % 8]);
    $threads[$i]->start();
}
for ($i = 0; $i < 5; $i++) $semaphores[0]->release();
foreach ($threads as $thread) $thread->join();
$tokens = 0;
foreach ($semaphores as $semaphore) $tokens += $semaphore->tokens;
var_dump($tokens);
?>
--EXPECT--
int(5)
