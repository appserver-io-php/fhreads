--TEST--
Default collector uses isGarbage() of the task
--FILE--
<?php
$worker = new Worker();
$worker->start();

for ($i = 0; $i < 10; $i++) {
    $worker->stack(new class extends Threaded {
        public $g = false;

        public function run() {
            $this->g = true;
        }

        public function isGarbage(): bool {
            return $this->g;
        }
    });
}

while ($worker->collect()) {
    usleep(100);
}
var_dump($worker->getStacked());
$worker->shutdown();
?>
--EXPECT--
int(0)
