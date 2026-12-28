--TEST--
An operator reads a member while the release of outdated local values throws (leaks are reported by debug builds)
--FILE--
<?php
class A extends Threaded { public $m; public $s; }
class X extends Threaded { public function __destruct() { throw new Error('destructor'); } }
$o = new A;
$o->m = new X;
$o->s = str_repeat('s', 5);
$o->m; $o->m; $o->m;
$t = new class($o) extends Thread {
    public function __construct(public $o) {}
    public function run() { $this->o->m = 1; }
};
$t->start();
$t->join(); /* now only the local values of this thread keep the old one alive */
$o->s;
try {
    $o->s .= 'x';
} catch (Error $e) {
    echo $e->getMessage(), "\n";
}
var_dump($o->s);
?>
--EXPECT--
destructor
string(5) "sssss"
