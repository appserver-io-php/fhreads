--TEST--
A detached thread finishes on its own
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

class T extends Thread {
    public $control;
    public function __construct($control) { $this->control = $control; }
    public function run() {
        sync_wait($this->control, 'go');
        sync_inc($this->control, 'done');
    }
}
$control = new Threaded;
for ($i = 0; $i < 5; $i++) {
    $t = new T($control);
    $t->start();
    var_dump($t->detach());
    /* the object of a running detached thread may be dropped */
    unset($t);
}
sync_set($control, 'go');
sync_until($control, 'done', 5);
var_dump($control['done']);
?>
--EXPECT--
bool(true)
bool(true)
bool(true)
bool(true)
bool(true)
int(5)
