--TEST--
A fatal error in a destructor blocks neither the collector nor later releases
--FILE--
<?php
error_reporting(0);
class N extends Threaded { public $o; }
class D extends Threaded {
    public $o, $id, $boom = false;
    public function __destruct() { if ($this->boom) trigger_error('boom', E_USER_ERROR); echo "destruct {$this->id}\n"; }
}
function cycles() { for ($i = 0; $i < 20; $i++) { $a = new N; $a->o = $a; unset($a); } return gc_collect_cycles(); }
class Collect extends Threaded {
    public function run() { $d = new D; $d->boom = true; $d->o = $d; unset($d); gc_collect_cycles(); echo "not reached\n"; }
}
class Fail extends Threaded {
    public function run() { $c = new Threaded; $d = new D; $d->boom = true; $c->d = $d; unset($d); unset($c); echo "not reached\n"; }
}
class Good extends Threaded {
    public function run() { $c = new Threaded; $d = new D; $d->id = 'normal'; $c->d = $d; unset($d); unset($c); echo "end of task\n"; }
}
var_dump(cycles());
$w = new Worker;
$w->start();
foreach ([new Collect, new Fail, new Good] as $task) { $tasks[] = $task; $w->stack($task); }
$w->shutdown();
var_dump(cycles() >= 20);
?>
--EXPECT--
int(20)
destruct normal
end of task
bool(true)
