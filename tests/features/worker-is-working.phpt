--TEST--
isWorking() while a task runs and while the worker is idle
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

class Task extends Threaded {
    public $control;
    public function __construct($control) { $this->control = $control; }
    public function run() {
        sync_set($this->control, 'started');
        sync_wait($this->control, 'go');
    }
}
$control = new Threaded;
$w = new Worker;
$w->start();
$w->stack(new Task($control));
sync_wait($control, 'started');
var_dump($w->isWorking());
sync_set($control, 'go');
while ($w->isWorking()) usleep(100);
var_dump($w->isWorking(), $w->getStacked() <= 1);
$w->shutdown();
?>
--EXPECT--
bool(true)
bool(false)
bool(true)
