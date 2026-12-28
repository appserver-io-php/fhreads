--TEST--
Only one thread is inside synchronized()
--FILE--
<?php
class T extends Thread {
    public $shared;
    public $violations = 0;

    public function __construct($shared) {
        $this->shared = $shared;
    }
    public function run() {
        $violations = 0;
        for ($i = 0; $i < 500; $i++) {
            $this->shared->synchronized(function () use (&$violations) {
                if ($this->shared->inside) {
                    $violations++;
                }
                $this->shared->inside = true;
                for ($j = 0; $j < 50; $j++);
                $this->shared->inside = false;
            });
        }
        $this->violations = $violations;
    }
}
$shared = new Threaded;
$shared->inside = false;
$threads = [];
for ($i = 0; $i < 8; $i++) {
    $threads[$i] = new T($shared);
    $threads[$i]->start();
}
$violations = 0;
foreach ($threads as $thread) {
    $thread->join();
    $violations += $thread->violations;
}
var_dump($violations);
?>
--EXPECT--
int(0)
