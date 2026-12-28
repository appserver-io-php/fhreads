--TEST--
Worker::unstack() while a task is being executed
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

class Task extends Threaded {
    public $control;

    public function __construct($control) {
        $this->control = $control;
    }

    public function run(): void {
        $number = sync_inc($this->control, 'started');
        echo "task $number\n";
        sync_wait($this->control, 'go');
    }
}

$control = new Threaded;
$w = new Worker();
$w->start();

for ($i = 0; $i < 3; ++$i) {
    $w->stack(new Task($control));
}

sync_wait($control, 'started');
$w->unstack();
sync_set($control, 'go');
$w->shutdown();

var_dump($control['started']);
?>
--EXPECT--
task 1
int(1)
