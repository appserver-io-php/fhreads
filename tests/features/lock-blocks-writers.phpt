--TEST--
lock() keeps other threads from writing until unlock()
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

class Writer extends Thread {
    public $data;
    public $control;

    public function __construct($data, $control) {
        $this->data = $data;
        $this->control = $control;
    }
    public function run() {
        sync_set($this->control, 'started');
        $this->data->v = 2;
        sync_set($this->control, 'written');
    }
}

$data = new Threaded;
$data->v = 1;
$control = new Threaded;
$writer = new Writer($data, $control);

var_dump($data->lock());
$writer->start();
sync_wait($control, 'started');
$changed = false;
for ($i = 0; $i < 100; $i++) {
    usleep(500);
    $changed = $changed || $data->v !== 1 || isset($control['written']);
}
var_dump($changed);
$data->v = 'mine';
var_dump($data->v);
var_dump($data->unlock());
$writer->join();
var_dump($data->v);
?>
--EXPECT--
bool(true)
bool(false)
string(4) "mine"
bool(true)
int(2)
