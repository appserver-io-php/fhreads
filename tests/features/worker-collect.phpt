--TEST--
collect() with the default and a user collector
--FILE--
<?php
class Task extends Threaded {
    public function run() {}
}
class Kept extends Collectable {
    public function run() {
        $this->setGarbage();
    }
}
class W extends Worker {
    public $collected = 0;
    public function collector(Threaded $task): bool {
        $garbage = parent::collector($task);
        if ($garbage) {
            $this->collected++;
        }
        return $garbage;
    }
}

$w = new Worker;
$w->start();
for ($i = 0; $i < 5; $i++) $w->stack(new Task);
while ($w->collect()) usleep(100);
var_dump($w->collect());

$calls = 0;
for ($i = 0; $i < 5; $i++) $w->stack(new Task);
while ($w->collect(function (Threaded $task) use (&$calls) {
    $calls++;
    return true;
})) usleep(100);
var_dump($calls);
$w->shutdown();

$w = new W;
$w->start();
for ($i = 0; $i < 5; $i++) $w->stack(new Kept);
while ($w->collect()) usleep(100);
var_dump($w->collected);
$w->shutdown();

var_dump((new Kept)->isGarbage());
?>
--EXPECT--
int(0)
int(5)
int(5)
bool(false)
